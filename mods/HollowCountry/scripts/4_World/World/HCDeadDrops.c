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
// Candidates are generated from pinned per-world stock inputs, not surveyed geometry
// or acceptance evidence. Terrain, collision and base refusal precede creation.
// HC-34 retires abstract remote harvesting. Existing provenance/history stays
// intact, in recoverable ordinary persistent vanilla crates. No refill.
// EXP-L4 persistence and EXP-L5 noise, native compile and two clients PENDING.
class HCDeadDropRow
{
    string Id;
    string Candidate;
    int SiteRefusals;
    ref HCEncounterCache Cache = new HCEncounterCache;
    int Deposits;
    int NextDay;
    bool Quarantined;
    ref array<string> SurvivorDeposits = new array<string>;
}

class HCDeadDropState
{
    int Version = 1;
    string WorldName;
    int Seed;
    int DrawCursor;
    int Replacements;
    ref array<ref HCDeadDropRow> Rows = new array<ref HCDeadDropRow>;
}

class HCDeadDropCandidate
{
    string Id;
    string Origin;
    ref array<float> Position;

    vector HCPosition()
    {
        return Vector(Position[0], Position[1], Position[2]);
    }
}

class HCDeadDropCandidates
{
    int SchemaVersion;
    string WorldName;
    string Generator;
    string SourceSha256;
    int WorldSize;
    ref array<ref HCDeadDropCandidate> Candidates;
}

class HCDeadDrops : HCModule
{
    protected static HCDeadDrops s_Instance;
    protected static bool s_PoolLoaded;
    protected static ref HCDeadDropCandidates s_Pool;
    protected static string s_PoolReason;
    protected ref array<int> m_DrawOrder = new array<int>;
    protected float m_Spacing;
    protected bool m_PoolExhaustedLine;

    protected static void HCLoadPool()
    {
        if (s_PoolLoaded) { return; }
        s_PoolLoaded = true;
        s_PoolReason = "world_data_missing";
        string path = HCWorldProfile.MissionData("world/dead-drop-candidates.json");
        if (path == "" || !FileExist(path)) { return; }
        s_PoolReason = "world_data_invalid";
        HCDeadDropCandidates pool;
        if (!HCGroupIO.HCLooksWholeObject(path, 65536)) { return; }
        if (!HCGroupJson<HCDeadDropCandidates>.Load(path, 65536, pool) || !pool) { return; }
        if (pool.SchemaVersion != 1 || !pool.Candidates || pool.Candidates.Count() < 1 || pool.Candidates.Count() > 256) { return; }
        if (pool.WorldName != HCWorldProfile.WorldName()) { s_PoolReason = "world_data_mismatch"; return; }
        map<string, bool> ids = new map<string, bool>;
        foreach (HCDeadDropCandidate candidate : pool.Candidates)
        {
            if (!candidate || !HCWorldLimits.Token(candidate.Id) || ids.Contains(candidate.Id)) { return; }
            if (!candidate.Position || candidate.Position.Count() != 3) { return; }
            vector point = candidate.HCPosition();
            if (!HCWorldProfile.InBounds(point)) { return; }
            ids.Set(candidate.Id, true);
        }
        s_Pool = pool;
        s_PoolReason = "";
    }

    protected void HCOrder()
    {
        m_DrawOrder.Clear();
        if (!s_Pool) { return; }
        for (int orderIndex = 0; orderIndex < s_Pool.Candidates.Count(); orderIndex++)
        {
            string key = m_State.WorldName + "|" + m_State.Seed.ToString() + "|" + s_Pool.Candidates[orderIndex].Id;
            int hash = key.Hash() & 0x7FFFFF;
            m_DrawOrder.Insert(hash * 256 + orderIndex);
        }
        m_DrawOrder.Sort();
    }

    protected bool HCSpaced(vector point, float spacing, int exceptIndex = -1)
    {
        // At most ten persisted rows; caller examines at most sixteen candidates per tick.
        for (int spaceIndex = 0; spaceIndex < Count() && spaceIndex < 10; spaceIndex++)
        {
            if (spaceIndex == exceptIndex) { continue; }
            vector other = m_State.Rows[spaceIndex].Cache.Position;
            float dx = point[0] - other[0];
            float dz = point[2] - other[2];
            if (dx * dx + dz * dz < spacing * spacing) { return false; }
        }
        return true;
    }

    protected bool HCDraw()
    {
        m_Spacing = Math.Max(1000, HCWorldProfile.Size() / 10);
        while (true)
        {
            m_State.Rows.Clear();
            m_State.DrawCursor = 0;
            for (int drawIndex = 0; drawIndex < m_DrawOrder.Count() && Count() < 8; drawIndex++)
            {
                int candidateIndex = m_DrawOrder[drawIndex] % 256;
                HCDeadDropCandidate candidate = s_Pool.Candidates[candidateIndex];
                vector point = candidate.HCPosition();
                if (!HCSpaced(point, m_Spacing)) { continue; }
                Spot("hc-drop-" + candidate.Id, point, HCEscalationClock.Day());
                m_State.Rows[Count() - 1].Candidate = candidate.Id;
                m_State.DrawCursor = drawIndex + 1;
            }
            if (Count() == 8 || m_Spacing <= 500) { break; }
            m_Spacing = Math.Max(500, m_Spacing / 2);
        }
        return Count() >= 6;
    }

    protected void HCSiteRefused(HCDeadDropRow row, int index, string reason, int queryCount = -1)
    {
        m_TickPhase = 0;
        bool replaceable = row.Cache.Phase == 0 && row.Deposits == 0 && !row.Quarantined && row.SurvivorDeposits.Count() == 0;
        if (replaceable && row.SiteRefusals < 3) { row.SiteRefusals++; m_Dirty = true; m_Unsaved = true; }
        string refusalLine = "[HC DeadDrops] site_refused id=" + row.Id + " reason=" + reason;
        refusalLine += " refusals=" + row.SiteRefusals.ToString() + "/3";
        if (queryCount >= 0) { refusalLine += " count=" + queryCount.ToString(); }
        Print(refusalLine + " runtime=PENDING");
        if (!replaceable || row.SiteRefusals < 3 || !s_Pool) { return; }
        int examined = 0;
        while (m_State.Replacements < 16 && m_State.DrawCursor < m_DrawOrder.Count() && examined < 16)
        {
            int candidateIndex = m_DrawOrder[m_State.DrawCursor] % 256;
            m_State.DrawCursor++;
            examined++;
            m_Dirty = true; m_Unsaved = true;
            HCDeadDropCandidate candidate = s_Pool.Candidates[candidateIndex];
            bool used = false;
            for (int usedIndex = 0; usedIndex < Count() && usedIndex < 10; usedIndex++)
            {
                if (m_State.Rows[usedIndex].Candidate == candidate.Id) { used = true; break; }
            }
            if (used) { continue; }
            vector point = candidate.HCPosition();
            if (!HCSpaced(point, m_Spacing, index)) { continue; }
            string prior = row.Id;
            row.Id = "hc-drop-" + candidate.Id;
            row.Candidate = candidate.Id;
            row.Cache.Position = point;
            row.SiteRefusals = 0;
            m_State.Replacements++;
            Print("[HC DeadDrops] replaced from=" + prior + " to=" + row.Id + " reason=" + reason + " replacements=" + m_State.Replacements.ToString() + "/16");
            return;
        }
        if ((m_State.Replacements >= 16 || m_State.DrawCursor >= m_DrawOrder.Count()) && !m_PoolExhaustedLine)
        {
            m_PoolExhaustedLine = true;
            Print("[HC DeadDrops] replaced from=" + row.Id + " to=" + row.Id + " reason=pool_exhausted replacements=" + m_State.Replacements.ToString() + "/16");
        }
    }

    protected ref HCEncounterStore<HCDeadDropState> m_Store;
    protected ref HCDeadDropState m_State;
    protected ref array<ref HCEncounterCacheIO> m_Caches = new array<ref HCEncounterCacheIO>;
    protected bool m_Ready;
    protected string m_Refusal;
    protected string m_Fault;
    protected ref HCOperationalStatus m_Operational = new HCOperationalStatus;
    protected bool m_Dirty;
    // Writer rewrites are dirty too; only actual DTO mutations are unsaved.
    protected bool m_Unsaved;
    protected int m_RevocationsUnsaved;
    protected bool m_IndexFaultLogged;
    protected float m_IndexFaultLast;
    protected int m_IndexFaultSuppressed;
    protected ref map<int, bool> m_ProvenanceReconciled = new map<int, bool>;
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

    protected void HCSaveFailed(string reason = "dead_drop_save_failed")
    {
        m_Fault = reason;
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
        // Release the old writer before recovery can delete its pending image.
        m_Store = null;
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
        m_Unsaved = false;
        m_RevocationsUnsaved = 0;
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
        if (result == HCSaveJob.STEP_DONE)
        {
            m_Unsaved = false;
            m_RevocationsUnsaved = 0;
        }
        if (result == HCSaveJob.STEP_DONE && m_Retrying)
        {
            m_Fault = "";
            m_Retrying = false;
            m_Ready = true;
            Print("[HC Save] job=DeadDrops state=recovered attempt=" + m_RetryAttempts.ToString() + " runtime=PENDING");
            m_RetryAttempts = 0;
            m_RetryDelay = 60;
            m_RetryElapsed = 0;
            m_RetryExhausted = false;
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

    // Any cargo removal revokes provenance before a player can put it back.
    static void CargoRemoved(EntityAI container, EntityAI item)
    {
        HCDeadDrops module = s_Instance;
        if (!module || !module.m_State || !GetGame().IsServer() || !container || !item) return;
        string itemId = HCSearchSupplyRegistry.PersistentId(item);
        for (int removalIndex = 0; removalIndex < module.Count(); removalIndex++)
        {
            if (removalIndex >= module.m_Caches.Count())
            {
                module.HCIndexFault();
                return;
            }
            HCDeadDropRow removed = module.m_State.Rows[removalIndex];
            if (module.m_Caches[removalIndex].Handle != container && (removed.Cache.EntityRef == "" || removed.Cache.EntityRef != HCSearchSupplyRegistry.PersistentId(container))) continue;
            int recordedIndex = module.m_State.Rows[removalIndex].SurvivorDeposits.Find(itemId);
            if (recordedIndex < 0) return;
            module.m_State.Rows[removalIndex].SurvivorDeposits.Remove(recordedIndex);
            module.m_Dirty = true; module.m_Unsaved = true;
            bool revokeSaved = false;
            if (module.m_Ready) { revokeSaved = module.SaveChanged(); }
            if (revokeSaved) { return; }
            module.m_RevocationsUnsaved++;
            if (!module.m_Ready)
            {
                Print("[HC DeadDrops] provenance_revoked reason=store_faulted persist=pending");
            }
            return;
        }
    }

    protected void HCIndexFault()
    {
        float now = GetGame().GetTickTime();
        if (m_IndexFaultLogged && now - m_IndexFaultLast < 600)
        {
            m_IndexFaultSuppressed++;
            return;
        }
        Print("[HC DeadDrops] provenance_revoked reason=index_invalid suppressed=" + m_IndexFaultSuppressed.ToString());
        m_IndexFaultLogged = true;
        m_IndexFaultLast = now;
        m_IndexFaultSuppressed = 0;
    }

    protected void HCReconcileProvenance(int index)
    {
        if (m_Fault != "" || !m_Ready || !m_State || m_ProvenanceReconciled.Contains(index)) { return; }
        EntityAI container = m_Caches[index].Handle;
        if (!container) { return; }
        HCDeadDropRow row = m_State.Rows[index];
        GameInventory inventory = container.GetInventory();
        if (!inventory) { return; }
        CargoBase cargo = inventory.GetCargo();
        if (!cargo) { return; }
        m_ProvenanceReconciled.Set(index, true);
        int cargoCount = cargo.GetItemCount();
        if (cargoCount > 64)
        {
            Print("[HC DeadDrops] provenance_reconcile_skipped reason=cargo_cap row=" + row.Id);
            return;
        }
        // One bound row per admitted tick; <=64 cargo items and <=32 recorded ids.
        map<string, bool> present = new map<string, bool>;
        for (int cargoIndex = 0; cargoIndex < cargoCount && cargoIndex < 64; cargoIndex++)
        {
            EntityAI item = cargo.GetItem(cargoIndex);
            if (!item) { continue; }
            string itemId = HCSearchSupplyRegistry.PersistentId(item);
            if (itemId != "") { present.Set(itemId, true); }
        }
        int removed = 0;
        for (int recordedIndex = row.SurvivorDeposits.Count() - 1; recordedIndex >= 0 && recordedIndex < 32; recordedIndex--)
        {
            if (present.Contains(row.SurvivorDeposits[recordedIndex])) { continue; }
            row.SurvivorDeposits.Remove(recordedIndex);
            removed++;
        }
        if (removed == 0) { return; }
        m_Dirty = true; m_Unsaved = true;
        m_SaveJob.HCDirty = true;
        Print("[HC DeadDrops] provenance_pruned row=" + row.Id + " removed=" + removed.ToString());
    }

    void Spot(string id, vector position, int day)
    {
        HCDeadDropRow row = new HCDeadDropRow;
        row.Id = id;
        row.Cache.Position = position;
        row.NextDay = day;
        m_State.Rows.Insert(row);
        m_Dirty = true; m_Unsaved = true;
    }

    override void OnStart(HCSettings settings)
    {
        Print(HCV2Admission.Line("DeadDrops", true, "EXP-L4", HCV2Gates.Qualified("EXP-L4")));
        m_Refusal = "";
        m_Fault = "";
        m_Store = new HCEncounterStore<HCDeadDropState>("dead-drops");
        m_State = m_Store.Load(new HCDeadDropState, "Rows");
        if (!m_State || m_State.Version != 1 || !m_State.Rows) { HCRefuseState(); return; }
        HCLoadPool();
        if (m_State.WorldName != "" && m_State.WorldName != HCWorldProfile.WorldName()) { m_Refusal = "dead_drop_world_mismatch"; return; }
        bool seeded = Count() == 0;
        if (!seeded)
        {
            if (m_State.WorldName == "" && HCWorldProfile.IsLegacy() && Count() >= 6 && Count() <= 10)
            {
                m_State.WorldName = HCWorldProfile.WorldName();
                m_State.Seed = Math.RandomInt(1, 2147483647);
                m_Dirty = true; m_Unsaved = true;
            }
            if (m_State.WorldName != HCWorldProfile.WorldName()) { m_Refusal = "dead_drop_world_mismatch"; return; }
        }
        else
        {
            if (!s_Pool) { m_Refusal = s_PoolReason; return; }
            m_State.WorldName = HCWorldProfile.WorldName();
            m_State.Seed = Math.RandomInt(1, 2147483647);
            HCOrder();
            if (!HCDraw()) { m_Refusal = "dead_drop_candidates_insufficient"; return; }
        }
        if (m_State.Seed < 0 || m_State.DrawCursor < 0 || m_State.DrawCursor > 256 || m_State.Replacements < 0 || m_State.Replacements > 16) { HCRefuseState(); return; }
        if (Count() < 6 || Count() > 10) { HCRefuseState(); return; }
        map<string, bool> ids = new map<string, bool>;
        foreach (HCDeadDropRow row : m_State.Rows)
        {
            if (!row || !HCWorldLimits.Token(row.Id) || ids.Contains(row.Id) || !HCEncounterCacheIO.Valid(row.Cache) || row.Deposits < 0 || row.Deposits > 4 || row.NextDay < 0 || !row.SurvivorDeposits || row.SurvivorDeposits.Count() > 32) { HCRefuseState(); return; }
            if (!HCWorldLimits.Strings(row.SurvivorDeposits, 32)) { HCRefuseState(); return; }
            if (row.SiteRefusals < 0 || row.SiteRefusals > 3) { HCRefuseState(); return; }
            if (row.Candidate == "" && HCWorldProfile.IsLegacy())
            {
                if (row.Id.Length() > 8 && row.Id.IndexOf("hc-drop-") == 0)
                {
                    string legacyCandidate = row.Id.Substring(8, row.Id.Length() - 8);
                    if (legacyCandidate == "balota" || legacyCandidate == "pavlovo" || legacyCandidate == "zeleno" || legacyCandidate == "vybor" || legacyCandidate == "stary" || legacyCandidate == "gorka" || legacyCandidate == "severo" || legacyCandidate == "berezino")
                    {
                        row.Candidate = legacyCandidate;
                        m_Dirty = true; m_Unsaved = true;
                    }
                }
            }
            if (row.Candidate != "" && !HCWorldLimits.Token(row.Candidate)) { HCRefuseState(); return; }
            ids.Set(row.Id, true);
            m_Caches.Insert(new HCEncounterCacheIO);
        }
        if (seeded && !SaveChanged()) { HCRefuseState(); return; }
        HCOrder();
        if (!seeded)
        {
            m_Spacing = Math.Max(1000, HCWorldProfile.Size() / 10);
            bool spaced = false;
            while (!spaced && m_Spacing > 500)
            {
                spaced = true;
                for (int spacingIndex = 0; spacingIndex < Count(); spacingIndex++)
                {
                    vector existingPoint = m_State.Rows[spacingIndex].Cache.Position;
                    if (!HCSpaced(existingPoint, m_Spacing, spacingIndex)) { spaced = false; break; }
                }
                if (!spaced) { m_Spacing = Math.Max(500, m_Spacing / 2); }
            }
        }
        int loaded = 0;
        string source = "";
        string selection = "existing";
        if (seeded) { selection = "seeded"; }
        if (s_Pool)
        {
            loaded = s_Pool.Candidates.Count();
            source = s_Pool.SourceSha256;
            if (source.Length() > 12) { source = source.Substring(0, 12); }
        }
        else { Print("[HC DeadDrops] candidates reason=" + s_PoolReason + " replacement=off"); }
        Print("[HC DeadDrops] candidates world=" + m_State.WorldName + " loaded=" + loaded.ToString() + " source=" + source + " selection=" + selection + " rows=" + Count().ToString());
        s_Instance = this;
        m_SaveJob = new HCDeadDropSaveJob;
        m_SaveJob.Owner = this;
        m_SaveJob.HCDirty = m_Dirty;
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
        // Scheduler aborts do not call the owner; poll before either wait path.
        if (m_SaveJob && m_SaveJob.HCFaulted && (m_Fault == "" || m_Retrying))
        {
            Print("[HC Save] job=DeadDrops state=failed reason=job_faulted_external");
            m_Store = null;
            HCSaveFailed("dead_drop_save_aborted");
        }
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
                if (GetGame().SurfaceIsSea(anchor[0], anchor[2]) || GetGame().SurfaceIsPond(anchor[0], anchor[2])) { HCSiteRefused(row, index, "water"); return; }
                vector normal = GetGame().SurfaceGetNormal(anchor[0], anchor[2]);
                if (normal[1] < 0.8660254) { HCSiteRefused(row, index, "slope"); return; }
                vector spot = Vector(anchor[0], GetGame().SurfaceY(anchor[0], anchor[2]) + 0.03, anchor[2]);
                // Cheap observer gate first: a watched spot must not repeat the heavy queries below every round.
                if (!HCObserverTransitionGate.CanTransition(spot, 500)) { m_TickPhase = 0; return; }

                // Validate without changing a row on a refused placement.
                HCEncounterCache placement = new HCEncounterCache;
                placement.Position = spot;
                placement.Orientation = row.Cache.Orientation;
                if (!HCWorldProfile.InBounds(spot)) { HCSiteRefused(row, index, "bounds"); return; }
                if (!HCWorkBudget.HCHeavyAdmit("deaddrops_create", 6)) { return; }
                if (!m_Caches[index].Clear(placement, null)) { HCSiteRefused(row, index, "collision"); return; }
                if (!HCBuildingClaim.HCAIFortificationAllowed(spot)) { HCSiteRefused(row, index, "base_claim"); return; }
                // Native 1.30.164423 DayZPlayerUtils.c:75: dynamic entities only;
                // full terrain-height box excludes static woodland from the cap.
                array<EntityAI> entities = new array<EntityAI>;
                vector baseMin = Vector(spot[0] - 30, -1000, spot[2] - 30);
                vector baseMax = Vector(spot[0] + 30, 10000, spot[2] + 30);
                DayZPlayerUtils.SceneGetEntitiesInBox(baseMin, baseMax, entities, QueryFlags.DYNAMIC);
                if (entities.Count() > 256) { HCSiteRefused(row, index, "base_query_cap", entities.Count()); return; }
                for (int objectIndex = 0; objectIndex < entities.Count() && objectIndex < 256; objectIndex++)
                {
                    EntityAI nearby = entities[objectIndex];
                    if (!nearby) { continue; }
                    vector nearbyPosition = nearby.GetPosition();
                    float baseDx = nearbyPosition[0] - spot[0];
                    float baseDz = nearbyPosition[2] - spot[2];
                    if (baseDx * baseDx + baseDz * baseDz > 900) { continue; }
                    if (nearby.IsInherited(BaseBuildingBase) || nearby.IsInherited(TentBase)) { HCSiteRefused(row, index, "base_object"); return; }
                }
                row.Cache.Position = spot;
                row.Cache.Phase = 1;
                m_HCIntentThisBoot.Set(index, true);
                m_Dirty = true; m_Unsaved = true;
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
        HCReconcileProvenance(index);
        if (Cache(index)) { HCModuleReadiness.HCUse("DeadDrops", "cache_bound"); }
        if (row.Cache.Phase != priorPhase || row.Cache.EntityRef != priorRef)
        {
            m_Dirty = true; m_Unsaved = true;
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
        if (m_Fault != "" && m_State)
        {
            HCSaveScheduler.HCUnregister(m_SaveJob);
            if (m_SaveJob) { m_SaveJob.Owner = null; }
            HCSaveJob.HCDispatchStage = 0;
            HCSaveJob.HCDispatchSettle = false;
            HCSaveJob.HCDispatchTickIO = false;
            // A retry may be mid-stage at stop; release its handles before recovery.
            m_Store = null;
            bool finalOk = HCPrepareRetry();
            if (!finalOk)
            {
                int dirty = 0;
                if (m_Unsaved) { dirty = 1; }
                string finalLine = "[HC Save] job=DeadDrops state=final_attempt result=skipped reason=pending_tmp_unresolved dirty=" + dirty.ToString() + " action=boot_recovery";
                if (m_RevocationsUnsaved > 0) { finalLine += " revocations_unsaved=" + m_RevocationsUnsaved.ToString(); }
                Print("" + finalLine);
            }
            else
            {
                finalOk = m_Store.Save(m_State);
                string finalResult = "failed";
                if (finalOk)
                {
                    finalResult = "ok";
                    m_Unsaved = false;
                    m_RevocationsUnsaved = 0;
                }
                Print("[HC Save] job=DeadDrops state=final_attempt result=" + finalResult + " runtime=PENDING");
            }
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
