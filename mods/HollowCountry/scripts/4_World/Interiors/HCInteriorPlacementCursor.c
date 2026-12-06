// W5-PERF-1. <=1 slot per HCTick call (the module runs HCTick calls until its shared HCUnitBudget
// is spent, issue #138: HCLastCost() reports SLOT_UNITS after a creation attempt, else CHEAP_UNITS); cursor advances only after an attempted slot or
// deliberate refusal. Deferred rows retain catalog references (<=1500), never
// re-resolve/claim a completed house. No new inventory or persistence state.
// Native scripts-1.30.164289: 1_Core/proto/EnScript.c:380/389/407
// Count/Set/Insert; EnDebug.c:96 Print; EnConvert.c:30 int.ToString.
// Native placement/time calls are owned by HCInteriorTemplatePlacement and
// World/HCWorkBudget.c, with their installed signatures cited there.
class HCInteriorPlacementCursor
{
    // Work units charged to the module's HCUnitBudget per HCTick call (issue #138). A slot that
    // reaches the creation path (Resolve + spawn + collision checks) is the measured burst source.
    static const int CHEAP_UNITS = 1;
    static const int SLOT_UNITS = 8;
    // Estimated cost of one gated resolve chunk in ms; provisional, from R3 218 window 1.
    static const float RESOLVE_HEAVY_MS = 6;
    protected int m_LastCost = 1;
    protected bool m_Yield;
    protected int m_Next;
    protected int m_Slot;
    protected int m_HousePlaced;
    protected int m_DeferredNext;
    protected int m_DeferredSlot;
    protected int m_DeferredRemaining;
    protected bool m_FromDeferred;
    protected ref array<ref HCInteriorFurnishRow> m_Deferred = new array<ref HCInteriorFurnishRow>;
    protected HCInteriorFurnishRow m_Current;
    protected bool m_Complete;
    protected ref HCInteriorResolveCursor m_Resolve;
    protected bool m_Resolved;
    protected ref HCWorkBudget m_Budget = new HCPerfSlices("Interiors");

    // One deadline/count for the outer furnishing loop, never one per slot.
    void HCBeginTick() { m_Budget.HCReset(HCPerfConfig.HCGet().InteriorStepsPerTick, Math.Min(HCPerfConfig.HCGet().SliceMs, 2)); }

    bool HCComplete() { return m_Complete; }
    int HCLastCost() { return m_LastCost; }
    bool HCYield() { return m_Yield; }

    protected void HCReportProgress(bool complete)
    {
        int total = HCInteriorTemplates.FurnishRows().Count();
        int done = m_Next - m_DeferredRemaining;
        if (m_Current && !m_FromDeferred) { done = done - 1; }
        HCInteriorResolveCursor.HCResolveSummary(done, total, m_DeferredRemaining, complete);
    }

    void HCTick(HCInteriorsModule module, HCSettings settings, array<Object> placed)
    {
        int visitStart = TickCount(0);
        m_LastCost = CHEAP_UNITS;
        m_Yield = false;
        if (m_Complete || !HCInteriorTemplates.Loaded()) { return; }
        HCReportProgress(false);
        if (!m_Budget.HCContinue()) { m_Budget.HCDeferred("Interiors", 1); return; }
        array<ref HCInteriorFurnishRow> rows = HCInteriorTemplates.FurnishRows();
        if (!m_Current)
        {
            if (m_Next < rows.Count())
            {
                m_FromDeferred = false;
                m_Current = rows[m_Next];
                m_Next = m_Next + 1;
            }
            else
            {
                if (m_DeferredRemaining > 0)
                {
                    if (m_DeferredNext >= m_Deferred.Count()) { m_DeferredNext = 0; }
                    m_DeferredSlot = m_DeferredNext;
                    m_DeferredNext = m_DeferredNext + 1;
                    m_Current = m_Deferred[m_DeferredSlot];
                    m_FromDeferred = true;
                    // Tombstones avoid ordered-array shifts and swap/remove
                    // starvation when several occupied rows keep deferring.
                    if (!m_Current) { return; }
                }
            }
            m_Resolve = null;
            m_Resolved = false;
            m_Slot = 0;
            m_HousePlaced = 0;
        }
        if (!m_Current)
        {
            m_Complete = true;
            HCReportProgress(true);
            Print("[HC Interiors] templates placement complete props=" + placed.Count().ToString() + "; native acceptance pending");
            return;
        }
        // Recheck proximity on EVERY continuation; a joining player must never
        // see a subsequent furnishing appear in the same house.
        if (HCInteriorTemplatePlacement.PlayersNearRow(m_Current, HCPerfPlayers.HCGet()))
        {
            // A player can hold a partially filtered row for many ticks.
            // Retain the pending resolver on the row binding across this hold;
            // map buildings are static, so no native tile is paid twice.
            m_Resolve = null;
            m_Resolved = false;
            if (m_Slot == 0)
            {
                if (!m_FromDeferred)
                {
                    m_Deferred.Insert(m_Current);
                    m_DeferredRemaining = m_DeferredRemaining + 1;
                }
                m_Current = null;
            }
            m_Budget.HCDeferred("Interiors", rows.Count() - m_Next + m_DeferredRemaining + 1);
            return;
        }
        if (HCInteriorRules.PlacementAdmitted())
        {
            m_LastCost = SLOT_UNITS;
            // The outer shared HCWorkBudget admits ONE resolve chunk; keep
            // the candidate index across uninterrupted module ticks.
            if (!m_Resolve)
            {
                m_Resolve = HCInteriorTemplatePlacement.HCResolver(m_Current);
                // Separate row/cursor preparation from native query cost.
                // Build 131's CementWorks query-labelled 33 ms item had only
                // 0.5 ms inside HCStep: its remaining cost was not a query.
                HCInteriorTemplatePlacement.HCRecordResolve(m_Current, 0, "prepare", TickCount(visitStart));
                m_Yield = true;
                return;
            }
            if (!m_Resolved)
            {
                // #386: one resolve chunk is a heavy item (resolve_tile_slow, R3 218 window 1: 5.7 ms). A refusal
                // runs nothing: m_Current, m_Resolve, m_Resolved and m_Slot stay as they are, so the same chunk
                // is retried on a later tick. Yield so the module stops furnishing for this tick.
                if (!m_Resolve.HCTouchPending() && !HCWorkBudget.HCHeavyAdmit("interiors_resolve", RESOLVE_HEAVY_MS)) { m_Yield = true; return; }
                m_Resolved = m_Resolve.HCStep(m_Current);
                if (m_Resolve.HCRetryPending())
                {
                    if (!m_FromDeferred)
                    {
                        m_Deferred.Insert(m_Current);
                        m_DeferredRemaining = m_DeferredRemaining + 1;
                    }
                    // The binding retains this resolver for one later pass.
                    m_Current = null;
                    m_Resolve = null;
                    m_Yield = true;
                    return;
                }
                // A completed candidate loop gets no prop inspection/creation
                // in the same grant. The resolved house and slot stay pinned.
                m_Yield = true;
                return;
            }
            if (m_FromDeferred)
            {
                m_Deferred.Set(m_DeferredSlot, null);
                m_DeferredRemaining = m_DeferredRemaining - 1;
                m_FromDeferred = false;
            }
            int beforeCount = placed.Count();
            if (!HCInteriorTemplatePlacement.HCPlaceRowSlice(module, m_Current, settings, placed, m_Slot, 1, m_Slot, m_HousePlaced, m_Resolve))
            {
                m_Current = null;
                return;
            }
            m_HousePlaced = m_HousePlaced + placed.Count() - beforeCount;
        }
        else
        {
            if (m_FromDeferred)
            {
                m_Deferred.Set(m_DeferredSlot, null);
                m_DeferredRemaining = m_DeferredRemaining - 1;
                m_FromDeferred = false;
            }
            HCInteriorTemplatePlacement.CountRefusal("acceptance_pending", m_Current.Props.Count());
            m_Current = null;
            return;
        }
        m_Resolve = null;
        m_Resolved = false;
        m_Slot = m_Slot + 1;
        if (m_Slot >= m_Current.Props.Count()) { m_Current = null; }
        m_Budget.HCDeferred("Interiors", rows.Count() - m_Next + m_DeferredRemaining);
    }
}

// Weak Object handles become null when the native object is deleted.
class HCInteriorResolvedBuilding
{
    string Key;
    Object BoundObject;
    string Reason;
    bool Complete;
    bool HadHouse;
    bool Retried;
    ref HCInteriorResolveCursor Pending;
}

// Three vertical Geom rays, then one admitted sphere touch. Only query-cap
// overflow uses tiles. Filtering and merging remain bounded to eight candidates.
// All users share the native frame token; results retain the existing binding rules.
class HCInteriorResolveCursor
{
    static const int CANDIDATES_PER_STEP = 8;
    static const int RAY_ATTEMPTS = 3;
    static const int RAY_HITS_SCANNED = 32;
    static const int RAY_DIAG_HITS = 4;
    static const int HEAVY_CLASS_CAP = 64;
    static const int TOUCH_DEFAULT_MS = 8;
    static const float HEAVY_MS = 10;
    static const float RAY_ROOF_OFFSET_M = 3;
    protected static int s_SphereFrame = -1;
    // Once per class and boot (bounded by HEAVY_CLASS_CAP, never persisted).
    protected static ref array<string> s_RayMissLogged = new array<string>;
    protected static ref map<string, int> s_TouchCosts = new map<string, int>;
    protected static ref array<string> s_NotFoundLogged = new array<string>;
    protected static ref array<string> s_QueryCapLogged = new array<string>;
    protected static int s_RayHit;
    protected static int s_Touch;
    protected static int s_TouchWait;
    protected static int s_TouchOverBudget;
    protected static int s_TouchOver20;
    protected static int s_TouchMaxMs;
    protected static string s_TouchMaxClass = "none";
    protected static int s_NotFound;
    protected static int s_QueryCap;
    protected static int s_TouchSlowLogged;
    protected static int s_SummaryAt;
    protected static string s_SummaryFields;
    // Hits of the last ray, kept only for the all-miss diagnostic; no extra native call.
    protected ref array<ref RaycastRVResult> m_RayHits;
    // Classes whose single native resolve call measured >= RESOLVE_HEAVY_MS this boot (bounded, never persisted).
    protected static ref array<string> s_HeavyClasses = new array<string>;
    protected static ref array<string> s_InspectHeavy = new array<string>;
    protected ref HCInteriorResolveEntry m_Entry;
    protected ref HCInteriorResolvedBuilding m_Binding;
    protected int m_RayAttempts;
    protected bool m_TouchRetried;
    protected bool m_RetryPending;
    protected bool m_Fresh;
    protected int m_Next;
    protected int m_QueryTile;
    protected int m_QueryNext;
    protected bool m_QueryMerging;
    protected bool m_QueryComplete;
    protected ref array<Object> m_QueryObjects = new array<Object>;
    protected Object m_Found;
    protected string m_Reason = "unresolved";
    protected bool m_Complete;
    protected bool m_FrameWait;
    protected bool m_StartupDeferred;
    protected int m_FilterMaxTicks;
    protected string m_FilterPhase;

    // The outer 6 ms admission must not consume/reset the heavy request's wait state.
    bool HCTouchPending()
    {
        return !m_Entry && m_RayAttempts >= RAY_ATTEMPTS;
    }

    bool HCRetryPending() { return m_RetryPending; }
    bool HCWaitingForFrame() { return m_FrameWait; }
    Object HCHouse() { return m_Found; }
    string HCReason() { return m_Reason; }
    int HCQuerySize() { return m_Entry.QuerySize; }

    bool HCStep(HCInteriorFurnishRow row)
    {
        m_FrameWait = false;
        m_RetryPending = false;
        if (m_Complete) { return true; }
        int mark = TickCount(0);
        vector position = HCInteriorTemplates.AsVector(row.Position);
        if (!m_Binding)
        {
            m_Binding = HCInteriorTemplatePlacement.HCBinding(row);
            if (m_Binding.Complete && m_Binding.HadHouse && !m_Binding.BoundObject && !m_Binding.Retried)
            {
                // One fresh native retry for a deleted static object; never reuse
                // its stale query snapshot. Further deletion is a stable refusal.
                m_Binding.Complete = false;
                m_Binding.Retried = true;
                m_Fresh = true;
                HCModuleReadiness.HCUse("Interiors", "resolve_deleted_retry");
            }
            if (m_Binding.Complete)
            {
                m_Entry = new HCInteriorResolveEntry;
                m_Found = m_Binding.BoundObject;
                m_Reason = m_Binding.Reason;
                if (m_Binding.HadHouse && !m_Found) { m_Reason = "deleted_cached_object"; }
                m_Complete = true;
                m_Binding.Pending = null;
                HCInteriorTemplatePlacement.HCRecordResolve(row, 0, "cache", TickCount(mark));
                return true;
            }
        }
        if (!m_Entry)
        {
            // Reuse only the same native query shape at this exact centre;
            // sphere and circle snapshots have different candidate-cap semantics.
            if (!m_Fresh) { m_Entry = HCInteriorTemplatePlacement.HCFindResolveObjects(position, true); }
            if (m_Entry) { m_QueryComplete = true; }
            else
            {
                if (m_RayAttempts < RAY_ATTEMPTS)
                {
                    if (!HCNativeQueryAdmitted(row, mark)) { return false; }
                    int rayIndex = m_RayAttempts;
                    m_RayAttempts = m_RayAttempts + 1;
                    m_RayHits = null;
                    Object rayHouse = HCRayBuilding(position, row.BuildingClass, rayIndex);
                    int raySize = 0;
                    string rayPhase = "ray";
                    if (rayIndex > 0) { rayPhase = "ray" + rayIndex.ToString(); }
                    if (rayHouse)
                    {
                        // Private single-hit entry: never publish it as a complete
                        // sphere/circle snapshot. The normal filter binds the row.
                        m_Entry = new HCInteriorResolveEntry;
                        m_Entry.Position = position;
                        m_Entry.Objects.Insert(rayHouse);
                        m_Entry.QuerySize = 1;
                        m_QueryComplete = true;
                        raySize = 1;
                        HCModuleReadiness.HCUse("Interiors", "resolve_ray_hit");
                        s_RayHit = s_RayHit + 1;
                        m_RayHits = null;
                    }
                    else
                    {
                        if (m_RayAttempts == RAY_ATTEMPTS)
                        {
                            HCModuleReadiness.HCUse("Interiors", "resolve_ray_fallback");
                            HCRayMissDiagnostic(position, row.BuildingClass);
                            m_RayHits = null;
                        }
                    }
                    HCInteriorTemplatePlacement.HCRecordResolve(row, raySize, rayPhase, TickCount(mark));
                    // A miss leaves the next probe, the sphere and the tiled paths intact,
                    // each starting on its own grant; never two native queries here.
                    return false;
                }
                if (!HCNativeQueryAdmitted(row, mark)) { return false; }
                int estimate = HCTouchEstimate(row.BuildingClass);
                if (!HCWorkBudget.HCHeavyAdmit("interiors_touch", estimate))
                {
                    s_TouchWait = s_TouchWait + 1;
                    m_FrameWait = true;
                    return false;
                }
                if (HCPerfConfig.HCGet().HeavyTickBudgetMs > 0 && estimate > HCPerfConfig.HCGet().HeavyTickBudgetMs) { s_TouchOverBudget = s_TouchOverBudget + 1; }
                m_Entry = new HCInteriorResolveEntry;
                m_Entry.Position = position;
                m_Entry.Sphere = true;
                // Installed scripts-1.30.164423 Game.c:930. No ray after this touch.
                int sphereMark = TickCount(0);
                GetGame().GetObjectsAtPosition3D(position, 0.75, m_Entry.Objects, null);
                int sphereTicks = TickCount(sphereMark);
                HCNoteTouch(row.BuildingClass, position, sphereTicks);
                HCNoteQueryCost(row.BuildingClass, sphereTicks);
                m_Entry.QuerySize = m_Entry.Objects.Count();
                m_QueryComplete = true;
                if (m_Entry.QuerySize > 256)
                {
                    HCResolveFailure("query_cap", row.BuildingClass, position);
                    HCModuleReadiness.HCUse("Interiors", "resolve_query_fallback");
                    m_Entry.Objects.Clear();
                    m_Entry.QuerySize = 0;
                    m_Entry.Sphere = false;
                    m_QueryComplete = false;
                }
                else { HCInteriorTemplatePlacement.HCStoreResolveObjects(m_Entry); }
                HCInteriorTemplatePlacement.HCRecordResolve(row, m_Entry.QuerySize, "query3d", TickCount(mark));
                return false;
            }
        }
        if (!m_QueryComplete)
        {
            string phase = "query" + m_QueryTile.ToString();
            if (m_QueryMerging) { phase = "merge"; }
            if (!m_QueryMerging && !HCNativeQueryAdmitted(row, mark)) { return false; }
            HCQueryStep(position);
            int querySize = m_Entry.QuerySize;
            if (phase != "merge") { querySize = m_QueryObjects.Count(); }
            int phaseTicks = TickCount(mark);
            // Evidence only: a slow tile cannot be split further, so count it for the soak.
            if (phaseTicks >= HCWorkBudget.HCTicksPerMs() * HCInteriorPlacementCursor.RESOLVE_HEAVY_MS) { HCModuleReadiness.HCUse("Interiors", "resolve_tile_slow"); }
            HCInteriorTemplatePlacement.HCRecordResolve(row, querySize, phase, phaseTicks);
            return false;
        }
        m_FilterMaxTicks = -1;
        m_FilterPhase = "filter_other";
        bool done = HCFilter(position, row.BuildingClass, row);
        // HCRecordResolve stores the last label: retain the most expensive sub-item label.
        HCInteriorTemplatePlacement.HCRecordResolve(row, m_Entry.QuerySize, m_FilterPhase, 0);
        if (done)
        {
            if (!m_Found && (m_Reason == "unresolved" || m_Reason == "query_cap"))
            {
                if (m_Reason == "unresolved") { m_Reason = "not_found"; }
                HCResolveFailure(m_Reason, row.BuildingClass, position);
                if (!m_TouchRetried)
                {
                    // Retry once, on a later pass, ignoring the failed snapshot.
                    // Shared Shelters/Holdouts callers resume on their next HCStep.
                    m_TouchRetried = true;
                    m_RetryPending = true;
                    m_Fresh = true;
                    m_Entry = null;
                    m_Next = 0;
                    m_QueryTile = 0;
                    m_QueryMerging = false;
                    m_QueryComplete = false;
                    m_Complete = false;
                    m_Reason = "unresolved";
                    m_RayAttempts = RAY_ATTEMPTS;
                    return false;
                }
            }
            m_Binding.BoundObject = m_Found;
            m_Binding.HadHouse = m_Found != null;
            m_Binding.Reason = m_Reason;
            m_Binding.Complete = true;
            m_Binding.Pending = null;
        }
        return done;
    }

    protected static string HCPosition(vector position)
    {
        int x = Math.Round(position[0]);
        int y = Math.Round(position[1]);
        int z = Math.Round(position[2]);
        return x.ToString() + " " + y.ToString() + " " + z.ToString();
    }

    protected static int HCTouchEstimate(string buildingClass)
    {
        int estimate = TOUCH_DEFAULT_MS;
        if (buildingClass == "Land_House_2B04") { estimate = 141; }
        if (buildingClass == "Land_Tenement_Small") { estimate = 30; }
        if (buildingClass == "Land_House_2B01") { estimate = 16; }
        int learned;
        if (s_TouchCosts.Find(buildingClass, learned)) { estimate = Math.Max(estimate, learned); }
        return estimate;
    }

    protected static void HCNoteTouch(string buildingClass, vector position, int ticks)
    {
        float measuredMs = ticks / HCWorkBudget.HCTicksPerMs();
        int ms = Math.Ceil(measuredMs);
        int previous;
        bool known = s_TouchCosts.Find(buildingClass, previous);
        if (known || s_TouchCosts.Count() < HEAVY_CLASS_CAP)
        {
            s_TouchCosts.Set(buildingClass, Math.Max(previous, ms));
        }
        s_Touch = s_Touch + 1;
        HCModuleReadiness.HCUse("Interiors", "resolve_touch");
        if (s_Touch == 1 || ms > s_TouchMaxMs)
        {
            s_TouchMaxMs = ms;
            s_TouchMaxClass = buildingClass;
        }
        if (measuredMs < 20) { return; }
        s_TouchOver20 = s_TouchOver20 + 1;
        HCModuleReadiness.HCUse("Interiors", "resolve_touch_slow");
        if (s_TouchSlowLogged >= 32) { return; }
        s_TouchSlowLogged = s_TouchSlowLogged + 1;
        Print("[HC Interiors] resolve touch_slow class=" + buildingClass + " pos=" + HCPosition(position) + " ms=" + ms.ToString());
    }

    protected static void HCResolveFailure(string reason, string buildingClass, vector position)
    {
        array<string> logged = s_NotFoundLogged;
        if (reason == "query_cap")
        {
            s_QueryCap = s_QueryCap + 1;
            logged = s_QueryCapLogged;
        }
        else { s_NotFound = s_NotFound + 1; }
        // The validated catalog holds at most 1500 rows/classes; log each failing class once.
        if (logged.Find(buildingClass) >= 0 || logged.Count() >= 1500) { return; }
        logged.Insert(buildingClass);
        Print("[HC Interiors] resolve " + reason + " class=" + buildingClass + " pos=" + HCPosition(position));
    }

    // GetTime is mission milliseconds. Build strings only at the five-minute
    // deadline or completion; compare the complete fields including refusals.
    static void HCResolveSummary(int done, int total, int deferred, bool complete)
    {
        int now = GetGame().GetTime();
        if (!complete && now - s_SummaryAt < 300000) { return; }
        s_SummaryAt = now;
        string fields = " rows_done=" + done.ToString() + " rows_total=" + total.ToString() + " rows_deferred=" + deferred.ToString();
        fields = fields + " ray_hit=" + s_RayHit.ToString() + " touch=" + s_Touch.ToString() + " touch_wait=" + s_TouchWait.ToString();
        fields = fields + " touch_over_budget=" + s_TouchOverBudget.ToString() + " touch_over_20ms=" + s_TouchOver20.ToString();
        fields = fields + " touch_max_ms=" + s_TouchMaxMs.ToString() + " touch_max_class=" + s_TouchMaxClass;
        fields = fields + " not_found=" + s_NotFound.ToString() + " query_cap=" + s_QueryCap.ToString();
        int refusalStop = Math.Min(16, HCInteriorTemplatePlacement.HCRefusedCount());
        for (int refusalIndex = 0; refusalIndex < refusalStop; refusalIndex = refusalIndex + 1)
        {
            fields = fields + " refused_" + HCInteriorTemplatePlacement.HCRefusedKey(refusalIndex) + "=" + HCInteriorTemplatePlacement.HCRefusedValue(refusalIndex).ToString();
        }
        if (!complete && fields == s_SummaryFields) { return; }
        s_SummaryFields = fields;
        Print("[HC Interiors] resolve_summary" + fields);
    }

    // Shared cold-query admission for ray and sphere. GetTime is the existing
    // frame token; no caller can perform both native calls in that frame.
    protected bool HCNativeQueryAdmitted(HCInteriorFurnishRow row, int mark)
    {
        if (!HCStartupPump.HCInteriorQueriesReady())
        {
            m_FrameWait = true;
            if (!m_StartupDeferred)
            {
                m_StartupDeferred = true;
                HCModuleReadiness.HCUse("Interiors", "resolve_startup_deferred");
            }
            HCInteriorTemplatePlacement.HCRecordResolve(row, 0, "startup_wait", TickCount(mark));
            return false;
        }
        int queryFrame = GetGame().GetTime();
        if (s_SphereFrame == queryFrame) { m_FrameWait = true; return false; }
        s_SphereFrame = queryFrame;
        return true;
    }

    static bool HCQueryFrameAdmitted()
    {
        if (!HCStartupPump.HCInteriorQueriesReady()) { return false; }
        int queryFrame = GetGame().GetTime();
        if (s_SphereFrame == queryFrame) { return false; }
        s_SphereFrame = queryFrame;
        return true;
    }

    // First RAY_DIAG_HITS entries of the last ray's result array, already held: hit type, parent type
    // and distance of the contact from the row position. At most one line per class and boot.
    // Installed 3_Game/Global/DayZPhysics.c:96-107 RaycastRVResult obj/parent/pos;
    // 1_Core/proto/EnConvert.c:196 vector.Distance.
    protected void HCRayMissDiagnostic(vector position, string buildingClass)
    {
        if (s_RayMissLogged.Find(buildingClass) >= 0 || s_RayMissLogged.Count() >= HEAVY_CLASS_CAP) { return; }
        s_RayMissLogged.Insert(buildingClass);
        int hitTotal = 0;
        if (m_RayHits) { hitTotal = m_RayHits.Count(); }
        int rayCount = RAY_ATTEMPTS;
        string line = "[HC Interiors] ray_miss class=" + buildingClass + " pos=" + HCPosition(position) + " rays=" + rayCount.ToString() + " last_ray_hits=" + hitTotal.ToString();
        int diagStop = Math.Min(hitTotal, RAY_DIAG_HITS);
        int diagIndex = 0;
        while (diagIndex < diagStop)
        {
            RaycastRVResult diagHit = m_RayHits[diagIndex];
            string hitType = "none";
            string parentType = "none";
            float hitDistance = -1;
            if (diagHit)
            {
                if (diagHit.obj) { hitType = diagHit.obj.GetType(); }
                if (diagHit.parent) { parentType = diagHit.parent.GetType(); }
                hitDistance = vector.Distance(position, diagHit.pos);
            }
            line = line + " h" + diagIndex.ToString() + "=" + hitType + "/" + parentType + "/" + hitDistance.ToString() + "m";
            diagIndex = diagIndex + 1;
        }
        Print(line + " runtime=PENDING");
        m_RayHits = null;
    }

    // Installed DayZPhysics.c:208 RaycastRVProxy; Game.c:1176 SurfaceY.
    // Three vertical Geom rays. p0 reaches terrain even for elevated origins.
    protected Object HCRayBuilding(vector position, string buildingClass, int probe)
    {
        vector rayStart = position + "0 64 0";
        vector rayEnd = position + "0 -2 0";
        if (probe == 0)
        {
            float terrainEnd = GetGame().SurfaceY(position[0], position[2]) - 0.5;
            rayEnd[1] = Math.Min(rayEnd[1], terrainEnd);
        }
        if (probe == 1 || probe == 2)
        {
            float roofOffset = RAY_ROOF_OFFSET_M;
            if (probe == 2) { roofOffset = -RAY_ROOF_OFFSET_M; }
            rayStart = position + Vector(roofOffset, 64, roofOffset);
            rayEnd = position + Vector(roofOffset, -2, roofOffset);
        }
        RaycastRVParams ray = new RaycastRVParams(rayStart, rayEnd);
        ray.type = ObjIntersectGeom;
        array<ref RaycastRVResult> hits = new array<ref RaycastRVResult>;
        bool rayHit = DayZPhysics.RaycastRVProxy(ray, hits);
        m_RayHits = hits;
        if (!rayHit) { return null; }
        Object matched;
        int hitStop = Math.Min(hits.Count(), RAY_HITS_SCANNED);
        int hitIndex = 0;
        while (hitIndex < hitStop)
        {
            RaycastRVResult hit = hits[hitIndex];
            hitIndex = hitIndex + 1;
            if (!hit) { continue; }
            Object candidate = hit.obj;
            if (!HCRayObjectMatches(candidate, position, buildingClass)) { candidate = hit.parent; }
            if (!HCRayObjectMatches(candidate, position, buildingClass)) { continue; }
            if (matched && matched != candidate) { return null; }
            matched = candidate;
        }
        return matched;
    }

    // Installed 3_Game/Entities/Object.c:287/305 position/orientation;
    // 1_Core/proto/EnConvert.c:210 DistanceSq. Same exact filter and tilt rules.
    protected bool HCRayObjectMatches(Object candidate, vector position, string buildingClass)
    {
        if (!candidate) { return false; }
        if (candidate.GetType() != buildingClass) { return false; }
        if (vector.DistanceSq(position, candidate.GetPosition()) > 0.5625) { return false; }
        vector orientation = candidate.GetOrientation();
        if (!HCInteriorRules.SaneVector(orientation, 360)) { return false; }
        return HCInteriorRules.TiltAcceptable(orientation, HCInteriorRules.MAX_HOUSE_TILT_DEGREES);
    }

    // The slot inspect is the same indivisible sphere as the resolve query, so a building that is
    // heavy for resolve (listed, or measured this boot) is heavy for inspect. A class whose one
    // inspect call measures >= HEAVY_MS joins s_InspectHeavy; its remaining slots skip the native
    // call (HCInteriorModule.InspectOwnedProp). The first measured call still pays once.
    static bool HCInspectHeavy(string buildingClass)
    {
        // R3 2026-12-05: Office2 ray 13.4 ms; AircraftShelter filter 10.5 ms.
        if (buildingClass == "Land_Office2") { return true; }
        if (buildingClass == "Land_Mil_AircraftShelter") { return true; }
        if (buildingClass == "Land_Tenement_Small") { return true; }
        if (buildingClass == "Land_House_2B04") { return true; }
        if (buildingClass == "Land_House_2B01") { return true; }
        if (s_HeavyClasses.Find(buildingClass) >= 0) { return true; }
        return s_InspectHeavy.Find(buildingClass) >= 0;
    }

    // Shelters occupied queries share all measured-heavy resolve/inspect classes.
    static bool HCHeavyClass(string buildingClass)
    {
        if (HCInspectHeavy(buildingClass)) { return true; }
        return HCQuerySliced(buildingClass);
    }

    static void HCNoteInspectCost(string buildingClass, int ticks)
    {
        if (ticks < HCHeavyTicks()) { return; }
        HCModuleReadiness.HCUse("Interiors", "inspect_query_heavy");
        if (s_InspectHeavy.Find(buildingClass) >= 0 || s_InspectHeavy.Count() >= HEAVY_CLASS_CAP) { return; }
        s_InspectHeavy.Insert(buildingClass);
        float heavyMs = ticks / HCWorkBudget.HCTicksPerMs();
        Print("[HC Interiors] heavy inspect query skipped for later slots class=" + buildingClass + " ms=" + heavyMs.ToString());
    }

    // Raw TickCount units for HEAVY_MS, from the shared calibrated clock rate.
    protected static float HCHeavyTicks()
    {
        return HCWorkBudget.HCTicksPerMs() * HEAVY_MS;
    }

    // A class whose one native resolve call took >= RESOLVE_HEAVY_MS is remembered for the boot; its
    // inspect classification is retained, but resolve routing is unaffected.
    protected static void HCNoteQueryCost(string buildingClass, int ticks)
    {
        if (ticks < HCWorkBudget.HCTicksPerMs() * HCInteriorPlacementCursor.RESOLVE_HEAVY_MS) { return; }
        HCModuleReadiness.HCUse("Interiors", "resolve_query_heavy");
        if (s_HeavyClasses.Find(buildingClass) >= 0 || s_HeavyClasses.Count() >= HEAVY_CLASS_CAP) { return; }
        s_HeavyClasses.Insert(buildingClass);
        float heavyMs = ticks / HCWorkBudget.HCTicksPerMs();
        Print("[HC Interiors] heavy resolve query observed class=" + buildingClass + " ms=" + heavyMs.ToString());
    }

    // Build 131's five heaviest query-labelled classes. Avoid multiplying
    // startup latency for the remaining catalog's already-cheap queries.
    protected static bool HCQuerySliced(string buildingClass)
    {
        // One comparison per statement: a continued "||" line fails to compile.
        if (buildingClass == "Land_CementWorks_ExpeditionA") { return true; }
        if (buildingClass == "Land_Tenement_Small") { return true; }
        if (buildingClass == "Land_Mil_Barracks3") { return true; }
        if (buildingClass == "Land_Mil_Barracks4") { return true; }
        // R3 2026-12-05, 14-43/17-45/19-14: query3d 10.2, 8.1/13.3, 8.6 ms;
        // Airfield control earlier soak: 18.3 ms. Route before the first cold sphere.
        if (buildingClass == "Land_BusStop_City") { return true; }
        if (buildingClass == "Land_HouseBlock_1F1") { return true; }
        if (buildingClass == "Land_Village_Pub") { return true; }
        return buildingClass == "Land_Airfield_Small_Control";
    }

    protected void HCQueryStep(vector position)
    {
        if (!m_QueryMerging)
        {
            int column = m_QueryTile % 2;
            int line = m_QueryTile / 2;
            vector centre = position + Vector(column * 0.75 - 0.375, 0, line * 0.75 - 0.375);
            // Native scripts-1.30.164289: 3_Game/Global/Game.c:923.
            // Never enumerate proxy cargo. Rounded outward to cover seams.
            GetGame().GetObjectsAtPosition(centre, 0.531, m_QueryObjects, null);
            m_QueryNext = 0;
            m_QueryMerging = true;
            return;
        }
        int stop = Math.Min(m_QueryNext + CANDIDATES_PER_STEP, m_QueryObjects.Count());
        while (m_QueryNext < stop)
        {
            Object candidate = m_QueryObjects[m_QueryNext];
            m_QueryNext = m_QueryNext + 1;
            if (!candidate) { continue; }
            vector origin = candidate.GetPosition();
            float dx = origin[0] - position[0];
            float dz = origin[2] - position[2];
            // Each origin belongs to exactly one quadrant, including seams.
            // That quadrant's query circle covers its entire bounding square.
            // This removes overlapping results without a nested object scan.
            int ownerTile = 0;
            if (dx >= 0) { ownerTile = 1; }
            if (dz >= 0) { ownerTile = ownerTile + 2; }
            // Retain nonmatching classes for the existing 256-object refusal.
            if (ownerTile != m_QueryTile || dx * dx + dz * dz > 0.5625) { continue; }
            m_Entry.QuerySize = m_Entry.QuerySize + 1;
            if (m_Entry.QuerySize > 256)
            {
                m_Entry.Objects.Clear();
                HCQueryFinish();
                return;
            }
            m_Entry.Objects.Insert(candidate);
        }
        if (m_QueryNext < m_QueryObjects.Count()) { return; }
        m_QueryObjects.Clear();
        m_QueryMerging = false;
        m_QueryTile = m_QueryTile + 1;
        if (m_QueryTile == 4) { HCQueryFinish(); }
    }

    protected void HCQueryFinish()
    {
        m_QueryObjects.Clear();
        m_QueryComplete = true;
        HCInteriorTemplatePlacement.HCStoreResolveObjects(m_Entry);
    }

    protected void HCFilterCost(HCInteriorFurnishRow row, string phase, int ticks)
    {
        HCInteriorTemplatePlacement.HCRecordResolve(row, m_Entry.QuerySize, phase, ticks);
        if (ticks > m_FilterMaxTicks) { m_FilterMaxTicks = ticks; m_FilterPhase = phase; }
    }

    protected bool HCFilter(vector position, string buildingClass, HCInteriorFurnishRow row)
    {
        int filterMark = TickCount(0);
        if (m_Entry.QuerySize > 256)
        {
            HCInteriorTemplatePlacement.HCRecordResolve(row, m_Entry.QuerySize, "filter_other", TickCount(filterMark));
            m_Reason = "query_cap";
            m_Complete = true;
            return true;
        }
        int first = m_Next;
        int stop = Math.Min(m_Next + CANDIDATES_PER_STEP, m_Entry.Objects.Count());
        while (m_Next < stop)
        {
            // At least one candidate, then a cooperative 6 ms deadline; retain m_Next.
            if (TickCount(filterMark) >= HCWorkBudget.HCTicksPerMs() * HCInteriorPlacementCursor.RESOLVE_HEAVY_MS && m_Next > first)
            {
                HCModuleReadiness.HCUse("Interiors", "resolve_filter_sliced");
                break;
            }
            int candidateMark = TickCount(0);
            Object candidate = m_Entry.Objects[m_Next];
            m_Next = m_Next + 1;
            bool matches = false;
            if (candidate && candidate.GetType() == buildingClass) { matches = true; }
            if (matches && vector.DistanceSq(position, candidate.GetPosition()) > 0.5625) { matches = false; }
            HCFilterCost(row, "filter_candidate", TickCount(candidateMark));
            if (!matches) { continue; }
            if (m_Found)
            {
                m_Found = null;
                m_Reason = "ambiguous";
                m_Complete = true;
                return true;
            }
            m_Found = candidate;
        }
        if (m_Next < m_Entry.Objects.Count()) { return false; }
        // Even the final candidate must yield before a potentially cold orientation read.
        if (m_Next > first && TickCount(filterMark) >= HCWorkBudget.HCTicksPerMs() * HCInteriorPlacementCursor.RESOLVE_HEAVY_MS)
        {
            HCModuleReadiness.HCUse("Interiors", "resolve_filter_sliced");
            return false;
        }
        m_Complete = true;
        if (!m_Found) { return true; }
        int otherMark = TickCount(0);
        vector orientation = m_Found.GetOrientation();
        bool tiltValid = HCInteriorRules.SaneVector(orientation, 360) && HCInteriorRules.TiltAcceptable(orientation, HCInteriorRules.MAX_HOUSE_TILT_DEGREES);
        HCFilterCost(row, "filter_other", TickCount(otherMark));
        if (!tiltValid)
        {
            m_Found = null;
            m_Reason = "tilted";
            return true;
        }
        m_Reason = "";
        return true;
    }
}

// Only pack loading and house recovery delay cold ray/sphere queries. Shelters may
// itself be a pump owner; waiting for the whole pump would deadlock its resolver.
modded class HCStartupPump
{
    static bool HCInteriorQueriesReady()
    {
        // Fixed shared registration cap is 32. Consult actual work even after
        // an owner's pump deadline: normal-tick fallback may still be loading.
        foreach (HCStartupOwner queryOwner : s_Owners)
        {
            bool relevant = queryOwner.Name == "interiors_pack" || queryOwner.Name == "search_house_recovery" || queryOwner.Name == "search_house_recovery_pilot";
            if (relevant && queryOwner.HCNeedsWork()) { return false; }
        }
        // Template completion publishes after the inner placement tick. Do not
        // slip a cold query into the gap before recovery registers its owner.
        HCSearchHouses houses = HCSearchBinding.Houses();
        if (houses && houses.HCJournalWaiting()) { return false; }
        return true;
    }
}
