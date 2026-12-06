// W5-PERF-5: <=one drop/60s; shared work guard before consuming its cursor.
// Crate intents/results use staged durable continuations. Event provenance
// barriers and shutdown remain synchronous.
// Native timing evidence: HCWorkBudget.c (Game.c:914).
// #117, finite authored dead drops. Native evidence: scripts-1.30.164289:
// 3_Game/Global/Game.c:1176 SurfaceY, :1188 SurfaceGetNormal, :1196/1197
// SurfaceIsSea/SurfaceIsPond; surface normal y >= cos(30deg) rejects steep sites; :930 GetObjectsAtPosition3D and :703
// CreateObjectEx via HCEncounterCacheIO; 3_Game/Entities/Object.c:287 GetPosition;
// 1_Core/proto/EnScript.c:380 Count, :394 Find, :407 Insert, :463 Remove,
// :902 map.Set, :917 map.Contains; EntityAI.c:1248 EECargoOut (WoodenCrate bridge);
// EnConvert.c:30 int.ToString; EnDebug.c:96 Print.
// HCEncounterStore uses the inspected HCWorldStore/HCSearchJson file primitives.
// Coordinates are OWN approximate hidden woodland spots, not surveyed geometry
// or acceptance evidence. Terrain height + collision refusal precede creation.
// HC-34 retires abstract remote harvesting. Existing provenance/history stays
// intact, in recoverable ordinary persistent vanilla crates. No refill.
// EXP-L4 persistence and EXP-L5 noise, native compile and two clients PENDING.
class HCDeadDropRow
{
    string Id;
    ref HCEncounterCache Cache = new HCEncounterCache;
    int Deposits;
    int NextDay;
    bool Quarantined;
    ref array<string> SurvivorDeposits = new array<string>;
}

class HCDeadDropState
{
    int Version = 1;
    ref array<ref HCDeadDropRow> Rows = new array<ref HCDeadDropRow>;
}

class HCDeadDrops : HCModule
{
    protected static HCDeadDrops s_Instance;
    protected ref HCEncounterStore<HCDeadDropState> m_Store;
    protected ref HCDeadDropState m_State;
    protected ref array<ref HCEncounterCacheIO> m_Caches = new array<ref HCEncounterCacheIO>;
    protected bool m_Ready;
    protected string m_Refusal;
    protected string m_Fault;
    protected ref HCOperationalStatus m_Operational = new HCOperationalStatus;
    protected bool m_Dirty;
    protected int m_Next;
    protected ref HCWorkBudget m_WorkBudget = new HCWorkBudget;
    protected ref HCUnitBudget m_Units = new HCUnitBudget;
    protected float m_Elapsed;
    protected ref HCDeadDropSaveJob m_SaveJob;
    protected int m_TickPhase;
    // Runtime only: rows whose phase-1 intent this boot made durable. A phase-1 row
    // loaded from disk without a live handle is never recreated (LinkCache marks it lost).
    protected ref map<int, bool> m_HCIntentThisBoot = new map<int, bool>;
    protected int m_TickIndex;
    protected bool m_Retrying;
    protected int m_RetryAttempts;
    protected float m_RetryElapsed;
    protected int m_RetryDelay = 60;
    protected bool m_RetryExhausted;

    protected void HCSaveFailed()
    {
        m_Fault = "dead_drop_save_failed";
        m_Ready = false;
        m_Dirty = true;
        m_Retrying = false;
        m_RetryElapsed = 0;
        m_RetryDelay = 60;
        if (m_RetryAttempts >= 5) { m_RetryDelay = 300; }
        if (m_SaveJob)
        {
            // A retained stale job must never step the replacement writer.
            m_SaveJob.Owner = null;
            m_SaveJob.HCFaulted = true;
            HCSaveScheduler.HCUnregister(m_SaveJob);
        }
        if (m_RetryAttempts >= 30 && !m_RetryExhausted)
        {
            m_RetryExhausted = true;
            Print("[HC Save] job=DeadDrops state=retry_exhausted action=retain_next_boot runtime=PENDING");
        }
    }

    // Never reload the DTO: pending phase intent and cargo revocations are authoritative.
    // Native EnSystem.c:397 FileExist; reviewed whole-image recovery owns file repair.
    protected bool HCPrepareRetry()
    {
        string path = "$profile:HollowCountry/dead-drops.json";
        string tmp = path + ".tmp";
        string bak = path + ".bak";
        if (FileExist(tmp) || (!FileExist(path) && FileExist(bak)))
        {
            HCV2ThreatStore<HCDeadDropState>.HCRecoverInterrupted(path);
            if (FileExist(tmp)) { return false; }
        }
        m_Store = new HCEncounterStore<HCDeadDropState>("dead-drops");
        m_Dirty = true;
        return true;
    }

    protected void HCRetryLine(string reason = "")
    {
        string line = "[HC Save] job=DeadDrops state=retry attempt=" + m_RetryAttempts.ToString();
        line += " next_s=" + m_RetryDelay.ToString();
        if (reason != "") { line += " reason=" + reason; }
        Print(line + " runtime=PENDING");
    }

    protected void HCRetrySave(float deltaTime)
    {
        if (m_Retrying)
        {
            HCSaveScheduler.HCPumpFallback(m_SaveJob);
            return;
        }
        if (!m_SaveJob || !m_State || m_RetryExhausted) { return; }
        m_RetryElapsed += deltaTime;
        if (m_RetryElapsed < m_RetryDelay) { return; }
        HCUnitBudget shared = HCServer.HCTickWork();
        if (shared.HCExhausted()) { return; }
        if (!HCWorkBudget.HCHeavyAdmit("deaddrops_retry", 8)) { return; }
        shared.HCCharge(1);
        m_RetryAttempts++;
        m_RetryElapsed = 0;
        m_RetryDelay = 60;
        if (m_RetryAttempts >= 5) { m_RetryDelay = 300; }
        if (!HCPrepareRetry())
        {
            HCRetryLine("pending_intent");
            HCSaveFailed();
            return;
        }
        HCSaveScheduler.HCUnregister(m_SaveJob);
        m_SaveJob.Owner = null;
        m_SaveJob = new HCDeadDropSaveJob;
        m_SaveJob.Owner = this;
        m_SaveJob.HCDirty = true;
        m_SaveJob.HCUrgent = true;
        HCSaveScheduler.HCRegister(m_SaveJob);
        if (!HCSaveScheduler.HCRegistered(m_SaveJob))
        {
            HCRetryLine("job_limit");
            HCSaveFailed();
            return;
        }
        m_Retrying = true;
        HCRetryLine();
    }

    static HCDeadDrops Get() { if (s_Instance && s_Instance.m_Ready) { return s_Instance; } return null; }
    override string GetName() { return "DeadDrops"; }

    // Wave 16: ready only once the drop state loaded and validated (m_Ready); a refused state reports why.
    override HCOperationalStatus HCGetOperationalStatus()
    {
        if (m_Fault != "")
        {
            m_Operational.HCPublish("degraded", m_Fault);
            return m_Operational;
        }
        HCModuleReadiness.HCDerive(m_Operational, m_Ready, m_Refusal, "", "dead_drop_state_loaded");
        return m_Operational;
    }
    override bool IsEnabled(HCSettings settings) { return settings && settings.EnableEncounters; }
    int Count() { if (!m_State) { return 0; } return m_State.Rows.Count(); }

    bool SaveChanged()
    {
        if (!m_Dirty && !m_Store.SaveInFlight()) return true;
        HCSaveJob.HCDispatchStage = 0;
        HCSaveJob.HCDispatchSettle = false;
        if (!m_Store.Save(m_State))
        {
            Print("[HC Save] job=DeadDrops state=failed reason=store_uncertain runtime=PENDING");
            HCSaveFailed();
            return false;
        }
        m_Dirty = false;
        if (m_SaveJob)
        {
            m_SaveJob.HCDirty = false;
            m_SaveJob.HCInFlight = false;
            m_SaveJob.HCUrgent = false;
            m_SaveJob.HCCommitted(GetGame().GetTickTime());
        }
        return true;
    }

    int HCStepSave()
    {
        if (!m_Ready && !m_Retrying) { return HCSaveJob.STEP_FAILED; }
        if (!m_Dirty && !m_Store.SaveInFlight()) { return HCSaveJob.STEP_DONE; }
        bool starting = !m_Store.SaveInFlight();
        int result = m_Store.SaveStep(m_State);
        // Encoding freezes this snapshot. Callbacks may dirty a newer image.
        if (starting && result == HCSaveJob.STEP_MORE) { m_Dirty = false; }
        if (result == HCSaveJob.STEP_FAILED)
        {
            Print("[HC Save] job=DeadDrops state=failed reason=store_uncertain runtime=PENDING");
            HCSaveFailed();
        }
        if (result == HCSaveJob.STEP_DONE && m_Dirty) { return HCSaveJob.STEP_MORE; }
        if (result == HCSaveJob.STEP_DONE && m_Retrying)
        {
            m_Fault = "";
            m_Retrying = false;
            m_Ready = true;
            Print("[HC Save] job=DeadDrops state=recovered attempt=" + m_RetryAttempts.ToString() + " runtime=PENDING");
        }
        return result;
    }

    protected bool HCWaitSave()
    {
        if (!m_Dirty && !m_Store.SaveInFlight()) { return false; }
        m_SaveJob.HCDirty = true;
        m_SaveJob.HCUrgent = true;
        HCSaveScheduler.HCPumpFallback(m_SaveJob);
        return true;
    }


    static bool MayWithdraw(array<string> recorded, string itemId)
    {
        return recorded && itemId != "" && recorded.Find(itemId) >= 0;
    }

    static bool TheftAllowed(EntityAI container, string itemId)
    {
        HCDeadDrops module = Get();
        // Cannot classify a persisted dead drop while its owner is unavailable.
        if (!module || !container || itemId == "") return false;
        for (int theftIndex = 0; theftIndex < module.Count(); theftIndex++)
        {
            HCDeadDropRow known = module.m_State.Rows[theftIndex];
            if (known.Cache.EntityRef != "" && known.Cache.EntityRef == HCSearchSupplyRegistry.PersistentId(container))
                return MayWithdraw(known.SurvivorDeposits, itemId);
            if (vector.DistanceSq(known.Cache.Position, container.GetPosition()) <= 1) return false;
        }
        return true;
    }

    // Legacy provenance writer, retained for compatibility only. V2Visit now
    // refuses remote hops; never infer a new deposit from abstract progress.
    static bool RecordHouseDeposit(EntityAI destination, string itemId)
    {
        HCDeadDrops module = Get();
        if (!module) return true;
        HCDeadDropRow deposit;
        for (int depositIndex = 0; depositIndex < module.Count(); depositIndex++)
        {
            if (module.Cache(depositIndex) != destination) continue;
            deposit = module.m_State.Rows[depositIndex];
            break;
        }
        if (!deposit) { return true; }
        if (itemId == "" || deposit.SurvivorDeposits.Count() >= 32) return false;
        if (deposit.SurvivorDeposits.Find(itemId) < 0)
        {
            deposit.SurvivorDeposits.Insert(itemId);
            module.m_Dirty = true;
        }
        return module.SaveChanged();
    }

    // Any cargo removal revokes provenance before a player can put it back.
    static void CargoRemoved(EntityAI container, EntityAI item)
    {
        HCDeadDrops module = Get();
        if (!module || !GetGame().IsServer() || !item) return;
        string itemId = HCSearchSupplyRegistry.PersistentId(item);
        for (int removalIndex = 0; removalIndex < module.Count(); removalIndex++)
        {
            HCDeadDropRow removed = module.m_State.Rows[removalIndex];
            if (module.m_Caches[removalIndex].Handle != container && (removed.Cache.EntityRef == "" || removed.Cache.EntityRef != HCSearchSupplyRegistry.PersistentId(container))) continue;
            int recordedIndex = module.m_State.Rows[removalIndex].SurvivorDeposits.Find(itemId);
            if (recordedIndex < 0) return;
            module.m_State.Rows[removalIndex].SurvivorDeposits.Remove(recordedIndex);
            module.m_Dirty = true;
            module.SaveChanged();
            return;
        }
    }

    void Spot(string id, vector position, int day)
    {
        HCDeadDropRow row = new HCDeadDropRow;
        row.Id = id;
        row.Cache.Position = position;
        row.NextDay = day;
        m_State.Rows.Insert(row);
        m_Dirty = true;
    }

    override void OnStart(HCSettings settings)
    {
        Print(HCV2Admission.Line("DeadDrops", true, "EXP-L4", HCV2Gates.Qualified("EXP-L4")));
        m_Refusal = "";
        m_Fault = "";
        m_Store = new HCEncounterStore<HCDeadDropState>("dead-drops");
        m_State = m_Store.Load(new HCDeadDropState, "Rows");
        if (!m_State || m_State.Version != 1 || !m_State.Rows) { HCRefuseState(); return; }
        if (m_State.Rows.Count() == 0)
        {
            int day = HCEscalationClock.Day();
            Spot("hc-drop-balota", "4086 0 3005", day);
            Spot("hc-drop-pavlovo", "2008 0 4230", day);
            Spot("hc-drop-zeleno", "2470 0 5795", day);
            Spot("hc-drop-vybor", "3405 0 9380", day);
            Spot("hc-drop-stary", "5675 0 7990", day);
            Spot("hc-drop-gorka", "9065 0 9115", day);
            Spot("hc-drop-severo", "7450 0 13040", day);
            Spot("hc-drop-berezino", "11710 0 10285", day);
            if (!SaveChanged()) { HCRefuseState(); return; }
        }
        if (Count() < 6 || Count() > 10) { HCRefuseState(); return; }
        map<string, bool> ids = new map<string, bool>;
        foreach (HCDeadDropRow row : m_State.Rows)
        {
            if (!row || !HCWorldLimits.Token(row.Id) || ids.Contains(row.Id) || !HCEncounterCacheIO.Valid(row.Cache) || row.Deposits < 0 || row.Deposits > 4 || row.NextDay < 0 || !row.SurvivorDeposits || row.SurvivorDeposits.Count() > 32) { HCRefuseState(); return; }
            if (!HCWorldLimits.Strings(row.SurvivorDeposits, 32)) { HCRefuseState(); return; }
            ids.Set(row.Id, true);
            m_Caches.Insert(new HCEncounterCacheIO);
        }
        s_Instance = this;
        m_SaveJob = new HCDeadDropSaveJob;
        m_SaveJob.Owner = this;
        HCSaveScheduler.HCRegister(m_SaveJob);
        m_TickPhase = 0;
        m_Ready = true;
        Print("[HC Plan] HC-34 party=dead-drops phase=refused cargo_owner=native-cache state=refused count=0 refusal=ABSTRACT_DEPOSIT_WITHDRAWAL_RETIRED runtime=PENDING");
    }

    protected void HCRefuseState()
    {
        m_Refusal = "dead_drop_state_invalid_or_save_failed";
        Print("[HollowCountry] V2 dead drops refused: invalid dead-drops.json state or save failure; preserve file, .tmp and .bak");
    }

    string CacheId(int index)
    {
        if (index < 0 || index >= Count()) return "";
        return m_State.Rows[index].Id;
    }

    EntityAI Cache(int index)
    {
        if (!m_Ready || index < 0 || index >= Count() || m_State.Rows[index].Cache.Phase != 2) return null;
        EntityAI cache = m_Caches[index].Handle;
        if (!cache || cache.IsRuined() || cache.GetHierarchyParent() || cache.GetHierarchyRootPlayer()) return null;
        return cache;
    }

    // Compatibility refusal for former server-side abstract consumers.
    // Players use ordinary vanilla inventory; no RPC or client-owned state.
    int TakeOne(int index, EntityAI destination, string actorId)
    {
        // HC-34: a cache-to-cache hop has no carrier or observed route. Keep
        // existing caches stealable but refuse this legacy abstract withdrawal.
        return 4;
    }

    override void OnTick(float deltaTime)
    {
        if (m_Fault != "") { HCRetrySave(deltaTime); return; }
        if (!m_Ready || !HCWorldModule.Get()) return;
        m_Elapsed += deltaTime;
        if (m_TickPhase == 0)
        {
            if (m_Elapsed < 60) return;
            m_Elapsed = 0;
            if (m_Next >= Count()) { m_Next = 0; }
            m_TickIndex = m_Next;
            m_Next++;
            m_TickPhase = 1;
        }
        m_Units.HCReset(1);
        m_WorkBudget.HCReset(1);
        if (!m_Units.HCTake(1) || !m_WorkBudget.HCContinue()) { m_WorkBudget.HCDeferred(GetName(), 1); return; }
        // Both the intent and result must be durable before another side effect.
        if (HCWaitSave()) { return; }
        int index = m_TickIndex;
        HCDeadDropRow row = m_State.Rows[index];
        HCReached.Mark("dead_drops.row");
        if (row.Quarantined) { m_TickPhase = 0; return; }
        if (m_TickPhase == 4) { m_TickPhase = 0; return; }
        if (m_TickPhase == 1)
        {
            if (row.Cache.Phase == 0)
            {
                vector anchor = row.Cache.Position;
                if (GetGame().SurfaceIsSea(anchor[0], anchor[2]) || GetGame().SurfaceIsPond(anchor[0], anchor[2])) { m_TickPhase = 0; return; }
                vector normal = GetGame().SurfaceGetNormal(anchor[0], anchor[2]);
                if (normal[1] < 0.8660254) { m_TickPhase = 0; return; }
                vector spot = Vector(anchor[0], GetGame().SurfaceY(anchor[0], anchor[2]) + 0.03, anchor[2]);
                if (!HCObserverTransitionGate.CanTransition(spot, 500)) { m_TickPhase = 0; return; }
                // Validate without changing a row on a refused placement.
                HCEncounterCache placement = new HCEncounterCache;
                placement.Position = spot;
                placement.Orientation = row.Cache.Orientation;
                if (!HCWorldLimits.Position(spot) || !m_Caches[index].Clear(placement, null)) { m_TickPhase = 0; return; }
                row.Cache.Position = spot;
                row.Cache.Phase = 1;
                m_HCIntentThisBoot.Set(index, true);
                m_Dirty = true;
                m_SaveJob.HCDirty = true;
                m_SaveJob.HCUrgent = true;
            }
            // Loaded phase 1 is already durable; phase 0 waits for its save above.
            m_TickPhase = 2;
            return;
        }
        if (m_TickPhase == 2)
        {
            m_TickPhase = 3;
            return;
        }
        if (!HCWorkBudget.HCHeavyAdmit("deaddrops_create", 6)) { return; }
        int priorPhase = row.Cache.Phase;
        string priorRef = row.Cache.EntityRef;
        if (row.Cache.Phase == 1 && !m_Caches[index].Handle && m_HCIntentThisBoot.Contains(index))
        {
            if (!HCObserverTransitionGate.CanTransition(row.Cache.Position, 500)) { return; }
            m_Caches[index].Create(row.Cache);
        }
        else { m_Caches[index].LinkCache(row.Cache); }
        if (Cache(index)) { HCModuleReadiness.HCUse("DeadDrops", "cache_bound"); }
        if (row.Cache.Phase != priorPhase || row.Cache.EntityRef != priorRef)
        {
            m_Dirty = true;
            m_SaveJob.HCDirty = true;
            m_SaveJob.HCUrgent = true;
        }
        m_TickPhase = 4;
        // HC-34: old house -> remote drop deposits bypassed a real survivor.
        // Preserve the finite caches/history; new deposits require the same
        // actual item carried by an admitted party and a native return receipt.
        // No automatic stock harvesting, route progression or refill here.
    }

    override void OnStop()
    {
        // Ready shutdown retains its provenance barrier; faulted shutdown gets one fresh writer.
        if (m_Ready && m_State) SaveChanged();
        else if (m_Fault != "" && m_State)
        {
            HCSaveScheduler.HCUnregister(m_SaveJob);
            if (m_SaveJob) { m_SaveJob.Owner = null; }
            HCSaveJob.HCDispatchStage = 0;
            HCSaveJob.HCDispatchSettle = false;
            HCSaveJob.HCDispatchTickIO = false;
            // A retry may be mid-stage at stop; release its handles before recovery.
            m_Store = null;
            bool finalOk = HCPrepareRetry();
            if (finalOk) { finalOk = m_Store.Save(m_State); }
            string finalResult = "failed";
            if (finalOk) { finalResult = "ok"; }
            Print("[HC Save] job=DeadDrops state=final_attempt result=" + finalResult + " runtime=PENDING");
        }
        HCSaveScheduler.HCUnregister(m_SaveJob);
        if (m_SaveJob) { m_SaveJob.Owner = null; }
        m_Ready = false;
        if (s_Instance == this) s_Instance = null;
    }
}

class HCDeadDropSaveJob : HCSaveJob
{
    HCDeadDrops Owner;
    override string HCName() { return "DeadDrops"; }
    override int HCStep()
    {
        if (!Owner) { return STEP_FAILED; }
        return Owner.HCStepSave();
    }
}

modded class HCModuleRegistry
{
    override void RegisterModules()
    {
        super.RegisterModules();
        Register(new HCDeadDrops);
    }
}
