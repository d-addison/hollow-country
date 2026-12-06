// W5-PERF: <=1 ledger row/tick, 4 ms cooperative budget; one minute batch
// retains its cursor/time across ticks. Routine saves use HCSaveScheduler.
// LC-T303 traces only; LC-T401 catalog lives in 3_Game. Native evidence:
// scripts-1.30.164289/1_Core/proto/EnScript.c:380,385,407 (arrays),
// 1_Core/proto/EnSystem.c:76,100 (UTC via HCWorldClock),
// 3_Game/tools/JsonFileLoader.c:69,85 (snapshot cloning).
// 1_Core/proto/EnString.c:240 IndexOf; EnMath.c:553 Math.Min; EnConvert.c:30 (int.ToString),
// 1_Core/proto/EnDebug.c:96 (Print); EnScript.c:389 array.Set.
// HCModule/HCModuleRegistry lifecycle is the project's runtime contract.
// No provider bodies, entities, inventories, RPCs or player state here.
class HCWorldModule : HCModule
{
    protected static HCWorldModule s_Instance;
    protected ref HCWorldStore m_Store;
    protected ref HCWorldData m_Data;
    protected bool m_Running;
    protected bool m_ReadWaiting;
    protected bool m_AdmissionPrinted;
    protected bool m_Dirty;
    protected bool m_ShelterPoolsFresh;
    protected float m_StepSeconds;
    protected ref HCWorldSaveJob m_SaveJob;
    protected int m_CheckpointGeneration;
    protected int m_DurableGeneration;
    protected int m_BarrierGeneration;
    protected ref HCWorkBudget m_WorkBudget = new HCWorkBudget;
    protected int m_WorkLeft;
    protected bool m_StepActive;
    protected int m_WorkNow;
    protected int m_Cursor;
    protected int m_StepsSinceSave;
    protected string m_HoldoutRefusal;
    protected ref map<string, bool> m_HoldoutLive;
    protected ref map<string, bool> m_HoldoutPresent;
    protected ref map<int, string> m_HoldoutHouseOwners;
    protected ref map<int, bool> m_HoldoutKept;
    protected int m_HoldoutReused;
    protected int m_HoldoutDropped;
    protected string m_Refusal;
    protected ref HCOperationalStatus m_Operational = new HCOperationalStatus;

    static HCWorldModule Get()
    {
        if (s_Instance && s_Instance.m_Running) { return s_Instance; }
        return null;
    }

    override string GetName() { return "World"; }

    // Wave 16: ready = world data loaded and ticking; a closed recovery gate on a running world is a real fault.
    override HCOperationalStatus HCGetOperationalStatus()
    {
        string fault = "";
        if (m_Running && !HCRecoveryGate.HCReady("world")) { fault = "recovery_gate_closed"; }
        HCModuleReadiness.HCDerive(m_Operational, m_Running, m_Refusal, fault, "world_data_loaded");
        return m_Operational;
    }

    override bool IsEnabled(HCSettings settings)
    {
        return settings && settings.EnableWorld;
    }

    override void OnStart(HCSettings settings)
    {
        if (m_Running || !IsEnabled(settings)) { return; }
        if (m_ReadWaiting) { m_Refusal = m_Store.HCReadReason(); return; }
        // Installed 1.30.164289: 2_GameLib/tools.c:61/65 CallLater/Remove;
        // 3_Game/Global/Game.c:1550 GetCallQueue. Cancel old lifecycle callbacks.
        GetGame().GetCallQueue(CALL_CATEGORY_SYSTEM).Remove(this.HCRetryRead);
        m_Refusal = "";
        HCPersistenceDisposition.HCStartStore("world");
        if (!HCPersistenceDisposition.HCLoad(settings.EnableWorld) || !HCPersistenceDisposition.HCAdmitStore("world"))
        {
            Print("[HC Plan] HC-28 store=world state=refused runtime=PENDING");
            m_Refusal = "recovery_gate_refused_world_store";
            return;
        }
        if (!m_AdmissionPrinted)
        {
            Print(HCV2Admission.Line("World", true, "EXP-P1", HCV2Gates.Qualified("EXP-P1")));
            m_AdmissionPrinted = true;
        }
        int now = HCWorldClock.UTC();
        if (now < 1)
        {
            HCRecoveryGate.HCClose("world");
            Print("[HollowCountry] V2 world unavailable: unsupported UTC clock");
            m_Refusal = "utc_clock_unsupported";
            return;
        }
        m_Store = new HCWorldStore;
        if (!m_Store.Load())
        {
            Print("[HollowCountry] V2 world unavailable: profile or UTC inaccessible");
            m_Refusal = "world_store_unavailable";
            if (m_Store.HCReadPending())
            {
                m_ReadWaiting = true;
                HCScheduleRead();
            }
            return;
        }
        HCFinishLoad();
    }

    protected void HCScheduleRead()
    {
        m_Refusal = m_Store.HCReadReason();
        if (!m_Store.HCReadExhausted())
        {
            GetGame().GetCallQueue(CALL_CATEGORY_SYSTEM).CallLater(this.HCRetryRead, m_Store.HCRetryDelayMs(), false);
        }
    }

    protected void HCRetryRead()
    {
        if (!m_ReadWaiting || !m_Store || m_Running) { return; }
        if (m_Store.HCReadExhausted()) { return; }
        if (m_Store.Load()) { HCFinishLoad(); return; }
        if (m_Store.HCReadPending()) { HCScheduleRead(); return; }
        m_ReadWaiting = false;
        m_Refusal = "world_store_unavailable";
    }

    protected void HCFinishLoad()
    {
        int now = HCWorldClock.UTC();
        if (now < 1)
        {
            m_ReadWaiting = false;
            m_Refusal = "utc_clock_unsupported";
            return;
        }
        m_ReadWaiting = false;
        m_Refusal = "";
        m_Data = m_Store.Data();
        m_Data.Escalation.Day = HCWorldClock.Day(m_Data, now);
        // Store.Fresh clears after a checkpoint; retain the load disposition
        // until Shelters resolves its marker, including deferred startup.
        m_ShelterPoolsFresh = m_Store.Fresh();
        m_ShelterSitesChecked = false;
        m_ShelterPoolsReason = "";
        m_Dirty = m_Store.Fresh();
        foreach (HCWorldParty restartedParty : m_Data.Parties)
        {
            if (restartedParty.Materialized)
            {
                restartedParty.Materialized = false;
                restartedParty.LastMoved = now;
                m_Dirty = true;
            }
        }
        m_Cursor = 0;
        m_StepSeconds = 0;
        m_SaveJob = new HCWorldSaveJob;
        m_SaveJob.Owner = this;
        HCSaveScheduler.HCRegister(m_SaveJob);
        m_Running = true;
        s_Instance = this;
        Print("[HollowCountry] V2 world loaded day=" + Day().ToString() + " places=" + m_Data.Places.Count().ToString() + " facts=" + m_Data.Facts.Count().ToString() + " factions=" + m_Data.Factions.Count().ToString());
    }

    override void OnTick(float deltaTime)
    {
        if (!m_Running || !HCRecoveryGate.HCReady("world") || !(deltaTime > 0)) { return; }
        // Long stalls never produce a burst of catch-up steps or saves.
        float elapsed = deltaTime;
        if (elapsed > 60) { elapsed = 60; }
        m_StepSeconds += elapsed;
        if (m_StepSeconds >= 60 && !m_StepActive)
        {
            m_StepSeconds = 0;
            m_StepActive = true;
            m_WorkNow = HCWorldClock.UTC();
            // Review P1: a failed clock read must not latch the step forever.
            if (m_WorkNow < 1) { m_StepActive = false; m_StepSeconds = 50; return; }
            m_WorkLeft = Math.Min(HCWorldLimits.STEP_ROWS, m_Data.Factions.Count() + m_Data.Holdouts.Count() + m_Data.Parties.Count());
        }
        if (m_StepActive)
        {
            HCWorldStep(m_WorkNow);
            m_WorkBudget.HCDeferred(GetName(), m_WorkLeft);
        }
        if (m_Dirty) { m_SaveJob.HCDirty = true; }
        HCSaveScheduler.HCPumpFallback(m_SaveJob);
    }

    override void OnStop()
    {
        GetGame().GetCallQueue(CALL_CATEGORY_SYSTEM).Remove(this.HCRetryRead);
        m_ReadWaiting = false;
        if (!m_Running) { HCPersistenceDisposition.HCStopStore("world"); return; }
        s_Instance = null;
        m_Running = false;
        // A staged checkpoint already in flight finishes first (its snapshot is valid); changes made
        // after that snapshot re-set m_Dirty and are written by the second, whole flush.
        if (m_SaveJob.HCInFlight) { HCSaveScheduler.HCFlush(m_SaveJob); }
        if (m_Dirty) { m_SaveJob.HCDirty = true; }
        HCSaveScheduler.HCFlush(m_SaveJob);
        HCSaveScheduler.HCUnregister(m_SaveJob);
        HCPersistenceDisposition.HCStopStore("world");
    }

    // Pollable conflict continuation: the encounter keeps its applied receipt
    // unacknowledged until a snapshot containing this outcome has committed.
    bool HCFlushRoutine()
    {
        if (!m_Running || !m_SaveJob) { return false; }
        if (m_BarrierGeneration == 0)
        {
            m_BarrierGeneration = m_CheckpointGeneration + 1;
            m_SaveJob.HCDirty = true;
            m_SaveJob.HCUrgent = true;
            m_SaveJob.HCDue = GetGame().GetTickTime();
            return false;
        }
        if (m_DurableGeneration < m_BarrierGeneration) { return false; }
        m_BarrierGeneration = 0;
        return true;
    }

    // Issue #138: one stage of the routine checkpoint per scheduler tick (serialize | verify prior |
    // commit). The serialized snapshot is taken by the first stage, so the dirty flag is cleared there:
    // a change made while the later stages run sets m_Dirty again and is saved by the next checkpoint.
    int HCStepRoutine()
    {
        bool starting = !m_Store.SaveInFlight();
        if (starting) { m_CheckpointGeneration++; }
        int result = m_Store.SaveStep(m_Data);
        if (result == HCSaveJob.STEP_DONE) { m_DurableGeneration = m_CheckpointGeneration; }
        if (starting && result == HCSaveJob.STEP_MORE)
        {
            m_Dirty = false;
            m_StepsSinceSave = 0;
        }
        if (result == HCSaveJob.STEP_FAILED) { m_Dirty = true; }
        // A conflict arriving during an older image needs the following snapshot.
        // Retain scheduler ownership/urgency, including when routine saves are off.
        if (result == HCSaveJob.STEP_DONE && m_BarrierGeneration > m_DurableGeneration) { return HCSaveJob.STEP_MORE; }
        return result;
    }

    // A row means one faction, hold-out or abstract party. Store serialization
    // is a separate, bounded whole-image operation, at most once per minute.
    protected void HCWorldStep(int now)
    {
        if (now < 1) { return; }
        int factionRows = m_Data.Factions.Count();
        int holdoutRows = m_Data.Holdouts.Count();
        int totalRows = factionRows + holdoutRows + m_Data.Parties.Count();
        m_WorkBudget.HCReset(1);
        while (m_WorkLeft > 0 && m_WorkBudget.HCContinue())
        {
            if (m_Cursor >= totalRows) { m_Cursor = 0; }
            m_WorkLeft = m_WorkLeft - 1;
            int rowIndex = m_Cursor;
            HCReached.Mark("world.row");
            HCModuleReadiness.HCUse("World", "row_simulated");
            m_Cursor++;
            if (rowIndex < factionRows)
            {
                StepFaction(m_Data.Factions[rowIndex], now);
            }
            else
            {
                if (rowIndex < factionRows + holdoutRows)
                {
                    StepHoldout(m_Data.Holdouts[rowIndex - factionRows], now);
                }
                else
                {
                    StepParty(m_Data.Parties[rowIndex - factionRows - holdoutRows], now);
                }
            }
        }
        if (m_WorkLeft > 0) { return; }
        if (!m_WorkBudget.HCContinue()) { return; }
        // V2 settlement decay/faction conflict reads the previous day from LastTick,
        // so it runs before the stamp moves.
        // Conflict growth and a daily place search also yield across ticks.
        // Stamp only after completion so a day boundary cannot be skipped.
        if (!HCFactionConflict.Tick(this, m_Data, now)) { m_WorkBudget.HCDeferred(GetName(), 1); return; }
        m_StepActive = false;
        m_Data.Meta.LastTick = now;
        m_Data.Escalation.Day = HCWorldClock.Day(m_Data, now);
        // Review P2: the tick stamp alone does not need a save every minute;
        // persist the stepped rows at most every ten steps unless a row changed.
        m_StepsSinceSave = m_StepsSinceSave + 1;
        if (m_StepsSinceSave >= 10) { m_Dirty = true; }
    }

    protected void StepFaction(HCWorldFaction faction, int now)
    {
        if (faction.LastAlertDecay == 0) { faction.LastAlertDecay = now; }
        if (now - faction.LastAlertDecay < 3600) { return; }
        int decay = (now - faction.LastAlertDecay) / 3600;
        faction.Alert -= decay;
        if (faction.Alert < 0) { faction.Alert = 0; }
        faction.LastAlertDecay += decay * 3600;
        // Outcomes and bounded real-time regrowth use AdjustStrength; positive factions retain a remnant.
    }

    protected void StepHoldout(HCWorldHoldout holdout, int now)
    {
        if (holdout.State == "RAIDED" && now >= holdout.ReoccupyAfter)
        {
            holdout.State = "DORMANT";
            holdout.Since = now;
            holdout.Routine = "AWAITING_OCCUPANTS";
        }
        if (holdout.State == "ALERT" && now - holdout.Since >= 3600)
        {
            holdout.State = "OCCUPIED";
            holdout.Since = now;
        }
        if (holdout.State == "OCCUPIED" || holdout.State == "ALERT")
        {
            // Abstract daily life only. No item transfers, lit windows or
            // invented replacement survivors; LC-T408 owns those integrations.
            int hour = (now % HCWorldLimits.DAY) / 3600;
            holdout.Routine = "SHELTER";
            if (hour >= 6 && hour < 18) { holdout.Routine = "DAY"; }
        }
    }

    protected void StepParty(HCWorldParty party, int now)
    {
        int today = HCWorldClock.Day(m_Data, now);
        if (party.TransferDay != today)
        {
            party.DailyTransfers = 0;
            party.TransferDay = today;
        }
        // A later body lease owns movement while materialized. On load there
        // are no retained bodies; no entity handle or position is persisted.
        if (party.Materialized) { return; }
        if (party.LastMoved == 0) { party.LastMoved = now; return; }
        if (now <= party.LastMoved) { return; }
        // Provisional one wall-clock hour per named-place edge. At most one
        // edge per processed row, even across downtime; never an entity move.
        float seconds = now - party.LastMoved;
        party.Progress += seconds / 3600.0;
        party.LastMoved = now;
        if (party.Progress >= 1)
        {
            party.Progress = 0;
            party.Edge = (party.Edge + 1) % party.Route.Count();
            AddFact("party_passed", party.Route[party.Edge], 0);
        }
    }

    // UTC seconds, zero-based since Meta.Epoch; no accelerated game dates.
    int Day()
    {
        if (!m_Running) { return 0; }
        int now = HCWorldClock.UTC();
        if (now < 1) { return m_Data.Escalation.Day; }
        return HCWorldClock.Day(m_Data, now);
    }

    int WorldDay() { return Day(); }

    // Running-world accessor only: absent old markers never invalidate the store.
    // Dirty publication uses the existing scheduler and staged world snapshot.
    // "" = marker unchanged this boot; otherwise fresh, missing, repair or salt.
    protected string m_ShelterPoolsReason = "";
    protected bool m_ShelterSitesChecked;

    string HCShelterPoolsReason() { return m_ShelterPoolsReason; }

    int HCShelterPoolsGen(int salt)
    {
        if (!m_Running || !m_Data || !m_Data.Meta) { return 0; }
        HCWorldShelterPools marker = m_Data.Meta.ShelterPools;
        int gen = 1;
        string reason;
        if (!marker)
        {
            if (m_ShelterPoolsFresh) { gen = 2; reason = "fresh"; }
            else { reason = "missing"; }
        }
        else if (marker.Gen != 1 && marker.Gen != 2) { reason = "repair"; }
        else if (marker.Salt != salt) { gen = 2; reason = "salt"; }
        else { return marker.Gen; }
        ref HCWorldShelterPools replacement = new HCWorldShelterPools;
        if (marker) { replacement.Sites = marker.Sites; }
        m_ShelterPoolsReason = reason;
        replacement.Gen = gen;
        replacement.Salt = salt;
        m_Data.Meta.ShelterPools = replacement;
        m_Dirty = true;
        m_SaveJob.HCDirty = true;
        Print("[HC Shelters] pools_gen=" + gen.ToString() + " reason=" + reason);
        return gen;
    }

    // Optional rows self-repair independently of world Valid(). Catalog identities
    // bound both the ledger size and uniqueness; old profiles simply start empty.
    protected HCWorldShelterPools HCShelterSites()
    {
        if (!m_Running || !m_Data || !m_Data.Meta || !m_Data.Meta.ShelterPools) { return null; }
        HCWorldShelterPools pools = m_Data.Meta.ShelterPools;
        if (m_ShelterSitesChecked) { return pools; }
        m_ShelterSitesChecked = true;
        ref array<ref HCWorldShelterSite> clean = new array<ref HCWorldShelterSite>;
        ref map<string, bool> allowed = new map<string, bool>;
        ref map<string, bool> seen = new map<string, bool>;
        for (int index = 0; index < HCShelterCatalog.Count() && index < 128; index++)
        {
            HCShelterEntry entry = HCShelterCatalog.Get(index);
            string id = entry.Name;
            if (entry.Scene) { id = entry.Scene.Id; }
            allowed.Set(id, true);
        }
        if (pools.Sites && pools.Sites.Count() > 128) { Print("[HC Shelters] move_rows reason=cap"); }
        else if (pools.Sites)
        {
            foreach (HCWorldShelterSite row : pools.Sites)
            {
                if (!row || row.Id == "" || row.At == vector.Zero || !allowed.Contains(row.Id) || seen.Contains(row.Id))
                {
                    Print("[HC Shelters] move_row_invalid");
                    continue;
                }
                if (row.MovedUtc <= 0 || row.From == vector.Zero)
                {
                    row.MovedUtc = 0;
                    row.From = vector.Zero;
                }
                seen.Set(row.Id, true);
                clean.Insert(row);
            }
        }
        pools.Sites = clean;
        m_Dirty = true;
        return pools;
    }

    HCWorldShelterSite HCShelterSiteRecord(string id, vector at, bool qualifies, int now)
    {
        if (now < 1) { Print("[HC Shelters] move_skip reason=clock"); return null; }
        HCWorldShelterPools pools = HCShelterSites();
        if (!pools) { return null; }
        HCWorldShelterSite found;
        foreach (HCWorldShelterSite row : pools.Sites)
        {
            if (row.Id == id) { found = row; break; }
        }
        if (!found)
        {
            // A fallback pick never becomes the remembered site, or the next deterministic pick reads as a move.
            if (!qualifies) { return null; }
            if (pools.Sites.Count() >= 128 || pools.Sites.Count() >= HCShelterCatalog.Count()) { return null; }
            found = new HCWorldShelterSite;
            found.Id = id;
            found.At = at;
            pools.Sites.Insert(found);
            m_Dirty = true;
        }
        else if (qualifies && vector.DistanceSq(at, found.At) > 25)
        {
            found.From = found.At;
            found.At = at;
            found.MovedUtc = now;
            m_Dirty = true;
            string line = "[HC Shelters] move id=" + id + " from=" + HCMissionBeacon.Grid(found.From[0], found.From[2]);
            string moveReason = "seeded";
            if (m_ShelterPoolsReason == "salt") { moveReason = "salt"; }
            line += " to=" + HCMissionBeacon.Grid(at[0], at[2]) + " reason=" + moveReason;
            Print("" + line);
        }
        return found;
    }

    int HCShelterSiteRows()
    {
        HCWorldShelterPools pools = HCShelterSites();
        if (!pools || !pools.Sites) { return 0; }
        return pools.Sites.Count();
    }

    int Epoch()
    {
        if (!m_Running) { return 0; }
        return m_Data.Meta.Epoch;
    }

    // Accept either a stable place ID or the authored display name. Generic
    // short fact kinds are data; callers must supply observed world facts and
    // must never put an identity, live position or free-form player text here.
    bool AddFact(string kind, string place, int severity)
    {
        if (!m_Running) { return false; }
        HCWorldPlace anchor = m_Data.Place(place);
        if (!anchor || !HCWorldLimits.Token(kind) || severity < 0 || severity > 3) { return false; }
        int now = HCWorldClock.UTC();
        if (now < m_Data.Meta.Epoch) { return false; }
        if (kind == "party_passed")
        {
            foreach (HCWorldFact priorPass : m_Data.Facts)
            {
                bool samePlace = priorPass.Kind == kind && priorPass.PlaceId == anchor.Id;
                bool recentPass = priorPass.At <= now && now - priorPass.At < 21600;
                if (samePlace && recentPass && priorPass.Expires > now) { return true; }
            }
        }
        HCWorldFact fact = new HCWorldFact;
        fact.Kind = kind;
        fact.PlaceId = anchor.Id;
        fact.Severity = severity;
        fact.At = now;
        fact.Expires = now + HCWorldLimits.FACT_LIFETIME;
        if (!m_Data.AppendFact(fact)) { return false; }
        m_Dirty = true;
        return true;
    }

    // Re-publication repairs an interrupted world write using the durable
    // transition time. It never grants a restart another full fact lifetime.
    bool AddHoldoutFact(HCWorldHoldout row)
    {
        if (!m_Running || !m_Data.HoldoutValid(row)) { return false; }
        if (row.State != "RAIDED" && row.State != "ABANDONED") { return true; }
        HCWorldPlace anchor = m_Data.Place(row.PlaceId);
        int now = HCWorldClock.UTC();
        if (row.Since < m_Data.Meta.Epoch || row.Since > now) { return false; }
        if (now - row.Since >= HCWorldLimits.FACT_LIFETIME) { return true; }
        foreach (HCWorldFact priorTransition : m_Data.Facts)
        {
            // Legacy publishes stamped At with publication time (>= Since).
            // Keep that existing fact and expiry as well as exact-time rows.
            if (priorTransition.Kind == row.State && priorTransition.PlaceId == anchor.Id && priorTransition.At >= row.Since && priorTransition.At <= now) { return true; }
        }
        HCWorldFact fact = new HCWorldFact;
        fact.Kind = row.State;
        fact.PlaceId = anchor.Id;
        fact.Severity = 1;
        if (row.State == "RAIDED") { fact.Severity = 2; }
        fact.At = row.Since;
        fact.Expires = row.Since + HCWorldLimits.FACT_LIFETIME;
        if (!m_Data.AppendFact(fact)) { return false; }
        m_Dirty = true;
        return true;
    }

    // maxAge is real seconds. Newest first, expired/future rows excluded;
    // copies keep consumers from mutating stored facts or bypassing dirty state.
    void GetRecentFacts(int maxAge, array<ref HCWorldFact> output)
    {
        if (!output) { return; }
        output.Clear();
        if (!m_Running || maxAge < 0) { return; }
        int now = HCWorldClock.UTC();
        int factCount = m_Data.Facts.Count();
        for (int factOffset = 0; factOffset < factCount; factOffset++)
        {
            int factIndex = factCount - 1 - factOffset;
            if (factCount == HCWorldLimits.FACTS) { factIndex = (m_Data.FactHead + factCount - 1 - factOffset) % factCount; }
            HCWorldFact stored = m_Data.Facts[factIndex];
            if (stored.At > now || stored.Expires <= now || now - stored.At > maxAge) { continue; }
            HCWorldFact copy = new HCWorldFact;
            copy.Kind = stored.Kind;
            copy.PlaceId = stored.PlaceId;
            copy.Severity = stored.Severity;
            copy.At = stored.At;
            copy.Expires = stored.Expires;
            output.Insert(copy);
        }
    }

    // Allocation-free history reader for incremental decay. <=32 existing
    // fact references per call; returns the next cursor, -1 when exhausted.
    int HCScanDamage(string placeId, int now, int first, out int severity)
    {
        severity = 0;
        if (!m_Running || first < 0) { return -1; }
        int next = first;
        int end = Math.Min(first + 32, m_Data.Facts.Count());
        while (next < end)
        {
            HCWorldFact fact = m_Data.Facts[next];
            next = next + 1;
            if (fact.PlaceId != placeId || fact.At > now || fact.Expires <= now) { continue; }
            if (now - fact.At > 7 * HCWorldLimits.DAY) { continue; }
            bool directDamage = fact.Kind == "RAIDED" || fact.Kind == "STOLEN";
            bool conflictDamage = fact.Kind == "faction_clash" || HCDamagePushed(fact.Kind);
            bool damage = directDamage || conflictDamage || fact.Kind == "holdout_raided";
            if (damage && fact.Severity > severity) { severity = fact.Severity; }
        }
        if (next >= m_Data.Facts.Count()) { return -1; }
        return next;
    }

    // Native EnString.c:113/448 via HCTextWindow; preserve substring matching.
    protected bool HCDamagePushed(string kind)
    {
        HCTextWindow window = new HCTextWindow(kind);
        for (int i = 0; i + 7 <= window.Length(); i++)
        {
            if (window.Range(i, 7) == "pushed_") { return true; }
        }
        return false;
    }

    string NearestPlace(vector pos)
    {
        if (!m_Running || !HCWorldLimits.Position(pos)) { return ""; }
        string nearest;
        float best = 2250000; // 1500 m horizontal naming cap.
        foreach (HCWorldPlace candidate : m_Data.Places)
        {
            float dx = pos[0] - candidate.Position[0];
            float dz = pos[2] - candidate.Position[2];
            float distance = dx * dx + dz * dz;
            if (distance <= best)
            {
                best = distance;
                nearest = candidate.Name;
            }
        }
        return nearest;
    }

    HCWorldFaction GetFaction(string id)
    {
        if (!m_Running) { return null; }
        HCWorldFaction stored = m_Data.Faction(id);
        if (!stored) { return null; }
        HCWorldFaction copy;
        string text;
        string error;
        if (!JsonFileLoader<HCWorldFaction>.MakeData(stored, text, error)) { return null; }
        if (!JsonFileLoader<HCWorldFaction>.LoadData(text, copy, error)) { return null; }
        return copy;
    }

    int Relation(string a, string b)
    {
        return HCWorldFactionCatalog.Relation(a, b);
    }

    // Narrow registration seams for authored downstream catalogs. Copy on input
    // so an external caller cannot mutate a retained row or evade admission.
    bool AddHoldout(HCWorldHoldout row)
    {
        if (!m_Running || !m_Data.HoldoutValid(row)) { return false; }
        HCWorldHoldout copy = HCCopyHoldout(row);
        if (!copy || !m_Data.InsertHoldout(copy)) { return false; }
        m_Dirty = true;
        return true;
    }

    // Validated copy-on-input refresh; replacing a row never changes its index.
    // Synchronous refusal detail for the immediately preceding upsert only.
    string HoldoutRefusal() { return m_HoldoutRefusal; }

    bool UpsertHoldout(HCWorldHoldout row)
    {
        m_HoldoutRefusal = "world inactive";
        if (!m_Running) { return false; }
        m_HoldoutRefusal = "invalid holdout";
        if (!m_Data.HoldoutValid(row)) { return false; }
        int rowIndex = -1;
        int occupiedOthers = 0;
        for (int holdoutIndex = 0; holdoutIndex < m_Data.Holdouts.Count(); holdoutIndex++)
        {
            HCWorldHoldout stored = m_Data.Holdouts[holdoutIndex];
            if (stored.Id == row.Id) { rowIndex = holdoutIndex; }
            if (stored.Id != row.Id && stored.Occupants > 0) { occupiedOthers++; }
        }
        int prospective = -1;
        if (rowIndex < 0 && m_Data.Holdouts.Count() >= HCAILimits.Get().MaxHoldouts)
        {
            prospective = HCStaleHoldout(row);
            // Count other occupied rows, excluding the prospective target.
            if (prospective >= 0 && m_Data.Holdouts[prospective].Occupants > 0) { occupiedOthers--; }
        }
        m_HoldoutRefusal = "occupied cap";
        if (row.Occupants > 0 && occupiedOthers >= HCAILimits.Get().MaxOccupiedPlaces)
        {
            // A refused proposal keeps its candidate intact, including retirement.
            if (prospective >= 0 && m_HoldoutKept) { m_HoldoutKept.Set(prospective, true); }
            return false;
        }
        HCWorldHoldout copy = HCCopyHoldout(row);
        if (!copy) { m_HoldoutRefusal = "invalid holdout"; return false; }
        if (rowIndex >= 0) { m_Data.Holdouts.Set(rowIndex, copy); }
        else
        {
            m_HoldoutRefusal = "catalog cap";
            if (m_Data.Holdouts.Count() >= HCAILimits.Get().MaxHoldouts)
            {
                HCHoldouts owner = HCHoldouts.Get();
                if (!owner) { m_HoldoutRefusal = "catalog_unavailable"; return false; }
                string catalogReason = owner.HCReconcileCatalogReason();
                if (catalogReason != "") { m_HoldoutRefusal = catalogReason; return false; }
                int staleIndex = HCStaleHoldout(row);
                if (staleIndex < 0) { return false; }
                HCWorldHoldout stale = m_Data.Holdouts[staleIndex];
                // Recheck authority immediately before Set, never authored slots.
                if (owner.HCLiveHoldout(stale.Id)) { return false; }
                int dropped = stale.Occupants;
                Print("[HC World] holdout reuse id=" + stale.Id + " dropped_occupants=" + dropped.ToString());
                m_Data.Holdouts.Set(staleIndex, copy);
                m_HoldoutReused++;
                m_HoldoutDropped += dropped;
            }
            else
            {
                m_HoldoutRefusal = "catalog admission";
                if (!m_Data.InsertHoldout(copy)) { return false; }
            }
        }
        if (m_HoldoutPresent) { m_HoldoutPresent.Set(row.Id, true); }
        m_HoldoutRefusal = "";
        m_Dirty = true;
        Print("[HollowCountry] V2 world holdout id=" + row.Id + " state=" + row.State);
        return true;
    }

    // #374 native scripts-1.30.164289: 1_Core/proto/EnScript.c:380/389
    // array Count/Set, :866/902/917 map Get/Set/Contains; EnConvert.c:210 DistanceSq;
    // EnConvert.c:30 int.ToString; EnDebug.c:96 Print. Never shift row indices.
    protected HCWorldHoldout HCCopyHoldout(HCWorldHoldout row)
    {
        if (!m_Data.HoldoutValid(row)) { return null; }
        HCWorldHoldout copy = new HCWorldHoldout;
        copy.Id = row.Id;
        copy.PlaceId = row.PlaceId;
        copy.FactionId = row.FactionId;
        copy.HouseClass = row.HouseClass;
        copy.HousePos = row.HousePos;
        copy.CacheRef = row.CacheRef;
        copy.Occupants = row.Occupants;
        copy.State = row.State;
        copy.Since = row.Since;
        copy.ReoccupyAfter = row.ReoccupyAfter;
        copy.Routine = row.Routine;
        return copy;
    }

    protected int HCStaleHoldout(HCWorldHoldout proposal)
    {
        HCHoldouts owner = HCHoldouts.Get();
        if (!owner || owner.HCReconcileCatalogReason() != "" || !m_HoldoutLive || !owner.HCLiveHoldout(proposal.Id)) { return -1; }
        int first = -1;
        for (int candidateIndex = 0; candidateIndex < m_Data.Holdouts.Count(); candidateIndex++)
        {
            HCWorldHoldout candidate = m_Data.Holdouts[candidateIndex];
            if (m_HoldoutLive.Contains(candidate.Id)) { continue; }
            if (m_HoldoutKept && m_HoldoutKept.Contains(candidateIndex)) { continue; }
            if (candidate.HouseClass == proposal.HouseClass && vector.DistanceSq(candidate.HousePos, proposal.HousePos) <= 1) { return candidateIndex; }
            string houseOwner = m_HoldoutHouseOwners.Get(candidateIndex);
            if (houseOwner != "" && !m_HoldoutPresent.Contains(houseOwner)) { continue; }
            if (first < 0) { first = candidateIndex; }
        }
        return first;
    }

    // Reserve the first same-house stale index before any generic fallback;
    // a later live publisher must keep its house. At most 48 x 48 comparisons.
    protected void HCReserveStaleHouse(HCWorldHoldout proposal)
    {
        if (!m_Data.HoldoutValid(proposal) || m_HoldoutPresent.Contains(proposal.Id)) { return; }
        for (int houseIndex = 0; houseIndex < m_Data.Holdouts.Count(); houseIndex++)
        {
            HCWorldHoldout candidate = m_Data.Holdouts[houseIndex];
            if (m_HoldoutLive.Contains(candidate.Id)) { continue; }
            if (candidate.HouseClass == proposal.HouseClass && vector.DistanceSq(candidate.HousePos, proposal.HousePos) <= 1)
            {
                m_HoldoutHouseOwners.Set(houseIndex, proposal.Id);
                return;
            }
        }
    }

    protected int HCRetireStaleHoldout(int index)
    {
        ref HCWorldHoldout stale = m_Data.Holdouts[index];
        HCWorldHoldout copy = HCCopyHoldout(stale);
        if (!copy) { return 0; }
        int dropped = copy.Occupants;
        copy.Occupants = 0;
        copy.State = "DORMANT";
        copy.Routine = "STALE";
        m_Data.Holdouts.Set(index, copy);
        m_Dirty = true;
        Print("[HC World] holdout retire id=" + stale.Id + " dropped_occupants=" + dropped.ToString());
        return dropped;
    }

    // Called only through the running-world getter, after the authoritative
    // catalog is durable/quiescent. <=MaxHoldouts live and world rows, no cursor.
    // HCAllowsMaterializer rejects absent ledger ids; leases are memory-only.
    // Stale occupants therefore own no ledger, reserves or bodies: no refund/raid.
    void HCReconcileHoldouts(array<ref HCWorldHoldout> live, map<string, bool> ids)
    {
        m_HoldoutLive = ids;
        m_HoldoutPresent = new map<string, bool>;
        m_HoldoutHouseOwners = new map<int, string>;
        m_HoldoutKept = new map<int, bool>;
        m_HoldoutReused = 0;
        m_HoldoutDropped = 0;
        int staleCount = 0;
        int retired = 0;
        string refused = "none";
        foreach (HCWorldHoldout before : m_Data.Holdouts)
        {
            m_HoldoutPresent.Set(before.Id, true);
            if (!ids.Contains(before.Id)) { staleCount++; }
        }
        foreach (HCWorldHoldout houseProposal : live) { HCReserveStaleHouse(houseProposal); }
        foreach (HCWorldHoldout proposal : live)
        {
            if (!UpsertHoldout(proposal) && refused == "none") { refused = HoldoutRefusal(); }
        }
        HCHoldouts owner = HCHoldouts.Get();
        for (int retireIndex = 0; retireIndex < m_Data.Holdouts.Count(); retireIndex++)
        {
            HCWorldHoldout stale = m_Data.Holdouts[retireIndex];
            if (ids.Contains(stale.Id) || m_HoldoutKept.Contains(retireIndex) || stale.Occupants == 0) { continue; }
            if (!owner || owner.HCLiveHoldout(stale.Id)) { continue; }
            int dropped = HCRetireStaleHoldout(retireIndex);
            if (dropped > 0) { m_HoldoutDropped += dropped; retired++; }
        }
        m_HoldoutKept = null;
        // Existing scheduler owns whole-row snapshots and STEP_FAILED retries.
        HCModuleReadiness.HCUse("Holdouts", "holdout_reconcile");
        Print("[HC World] holdout reconcile stale=" + staleCount.ToString() + " reused=" + m_HoldoutReused.ToString() + " dropped_occupants=" + m_HoldoutDropped.ToString() + " retired=" + retired.ToString() + " refused=" + refused);
    }

    bool AdjustStrength(string faction, int delta)
    {
        if (!m_Running) { return false; }
        HCWorldFaction targetFaction = m_Data.Faction(faction);
        if (!targetFaction) { return false; }
        // Clamp before adding, including extreme caller deltas, without overflow.
        int strength = targetFaction.Strength;
        int room = HCAILimits.Get().FactionStrengthMax - strength;
        if (delta > 0)
        {
            if (delta >= room) { strength = HCAILimits.Get().FactionStrengthMax; }
            else { strength = strength + delta; }
        }
        if (delta < 0)
        {
            if (strength >= 1)
            {
                if (delta <= 1 - strength) { strength = 1; }
                else { strength = strength + delta; }
            }
        }
        if (strength == targetFaction.Strength) { return true; }
        targetFaction.Strength = strength;
        m_Dirty = true;
        Print("[HollowCountry] V2 world strength faction=" + faction + " strength=" + strength.ToString());
        return true;
    }

    bool AddParty(HCWorldParty row)
    {
        if (!m_Running || !m_Data.PartyValid(row) || row.Materialized) { return false; }
        HCWorldParty copy;
        string text;
        string error;
        if (!JsonFileLoader<HCWorldParty>.MakeData(row, text, error) || !JsonFileLoader<HCWorldParty>.LoadData(text, copy, error) || !m_Data.InsertParty(copy)) { return false; }
        m_Dirty = true;
        return true;
    }

    // Record an actual downstream raid result, with no stock/loot operation.
    bool MarkHoldoutRaided(string id)
    {
        if (!m_Running) { return false; }
        foreach (HCWorldHoldout holdout : m_Data.Holdouts)
        {
            if (holdout.Id != id) { continue; }
            if (holdout.State == "RAIDED") { return false; }
            int now = HCWorldClock.UTC();
            if (now < m_Data.Meta.Epoch) { return false; }
            holdout.State = "RAIDED";
            holdout.Occupants = 0;
            holdout.Since = now;
            holdout.ReoccupyAfter = now + 7 * HCWorldLimits.DAY;
            holdout.Routine = "LOCKOUT";
            AddFact("holdout_raided", holdout.PlaceId, 2);
            m_Dirty = true;
            return true;
        }
        return false;
    }
}

class HCWorldSaveJob : HCSaveJob
{
    HCWorldModule Owner;
    override string HCName() { return "World"; }
    override int HCStep()
    {
        if (!Owner) { return HCSaveJob.STEP_FAILED; }
        return Owner.HCStepRoutine();
    }
}

modded class HCModuleRegistry
{
    override void RegisterModules()
    {
        super.RegisterModules();
        Register(new HCWorldModule);
    }
}
