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

    void HCTick(HCInteriorsModule module, HCSettings settings, array<Object> placed)
    {
        int visitStart = TickCount(0);
        m_LastCost = CHEAP_UNITS;
        m_Yield = false;
        if (m_Complete || !HCInteriorTemplates.Loaded()) { return; }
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
                if (!m_Resolve.HCHeavyFallbackPending(m_Current.BuildingClass) && !HCWorkBudget.HCHeavyAdmit("interiors_resolve", RESOLVE_HEAVY_MS)) { m_Yield = true; return; }
                m_Resolved = m_Resolve.HCStep(m_Current);
                if (m_Resolve.HCHeavyFallbackParked())
                {
                    if (!m_FromDeferred)
                    {
                        m_Deferred.Insert(m_Current);
                        m_DeferredRemaining = m_DeferredRemaining + 1;
                    }
                    // The binding owns the pending resolver. Retry in deferred
                    // round-robin order after all untouched catalog rows.
                    m_Current = null;
                    m_Resolve = null;
                    m_LastCost = CHEAP_UNITS;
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

// One native call per admitted grant: nine Geom rays, then up to six View/Fire rays.
// Every hit uses the same exact class/0.75 m/tilt/uniqueness filter. After all misses,
// HCRayHeavy classes wait for an admitted sphere, globally at most once per ten minutes;
// they never take tiles or refuse a row because rays missed. The indivisible heavy
// sphere is measured and printed, including its final filtered found status.
// Other classes retain the sphere/circle/tile fallback: measured-heavy circles cover
// the original 0.75 m circle with four overlapping 0.531 m circles, one per grant.
// Installed 3_Game/Global/Game.c:923/930: circle/sphere enumeration. Query merging
// and filtering visit <=8 candidates per tick. No house is claimed and no cache
// snapshot is published until all native query work completes. Native latency and
// the alternate types finding cold models still require retail soak evidence.
class HCInteriorResolveCursor
{
    static const int CANDIDATES_PER_STEP = 8;
    // Probe order (cheapest and most likely first), see HCRayBuilding: 0 vertical through the
    // origin, 1-2 vertical onto the roof offset by RAY_ROOF_OFFSET_M, 3-4 horizontal at 3 m on X
    // and Z, 5-6 horizontal at 6 m, 7-8 horizontal at 1.5 m.
    static const int RAY_ATTEMPTS = 9;
    static const int RAY_ALT_ATTEMPTS = 6;
    static const int HEAVY_FALLBACK_INTERVAL_MS = 600000;
    // Horizontal rays cross every object on a 2 x RAY_REACH_M line, so the scan must outlast them.
    static const int RAY_HITS_SCANNED = 32;
    static const int RAY_DIAG_HITS = 4;
    static const int HEAVY_CLASS_CAP = 64;
    static const float HEAVY_MS = 10;
    // Horizontal rays start and end this far from the recorded origin, outside any footprint
    // (the repo holds no per-class size outside two apartment prototypes of +-10 and +-20 m).
    static const float RAY_REACH_M = 48;
    static const float RAY_ROOF_OFFSET_M = 3;
    static const float RAY_LOW_HEIGHT_M = 1.5;
    static const float RAY_MID_HEIGHT_M = 3;
    static const float RAY_HIGH_HEIGHT_M = 6;
    protected static int s_SphereFrame = -1;
    // Once per class and boot (bounded by HEAVY_CLASS_CAP, never persisted).
    protected static ref array<string> s_RayMissLogged = new array<string>;
    protected static ref array<string> s_RayAltLogged = new array<string>;
    protected static ref array<string> s_HeavyParkLogged = new array<string>;
    // Native scripts-1.30.164423 3_Game/Global/Game.c:1535 GetTime (server ms).
    protected static bool s_HeavyFallbackUsed;
    protected static int s_HeavyFallbackAt;
    protected static ref map<string, float> s_HeavyFallbackCosts = new map<string, float>;
    // Hits of the last ray, kept only for the all-miss diagnostic; no extra native call.
    protected ref array<ref RaycastRVResult> m_RayHits;
    // Classes whose single native resolve call measured >= RESOLVE_HEAVY_MS this boot (bounded, never persisted).
    protected static ref array<string> s_HeavyClasses = new array<string>;
    protected static ref array<string> s_InspectHeavy = new array<string>;
    protected ref HCInteriorResolveEntry m_Entry;
    protected ref HCInteriorResolvedBuilding m_Binding;
    protected int m_RayAttempts;
    protected bool m_TrySphere;
    protected bool m_HeavyFallback;
    protected int m_HeavyFallbackTicks;
    protected bool m_Sphere;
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
    protected bool m_HeavyParked;
    protected bool m_StartupDeferred;
    protected int m_FilterMaxTicks;
    protected string m_FilterPhase;

    // The outer 6 ms admission must not consume/reset the heavy request's wait state.
    bool HCHeavyFallbackPending(string buildingClass)
    {
        return !m_Entry && m_RayAttempts >= RAY_ATTEMPTS + RAY_ALT_ATTEMPTS && HCRayHeavy(buildingClass);
    }

    bool HCHeavyFallbackParked() { return m_HeavyParked; }
    bool HCWaitingForFrame() { return m_FrameWait; }
    Object HCHouse() { return m_Found; }
    string HCReason() { return m_Reason; }
    int HCQuerySize() { return m_Entry.QuerySize; }

    bool HCStep(HCInteriorFurnishRow row)
    {
        m_FrameWait = false;
        m_HeavyParked = false;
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
            m_TrySphere = HCInteriorQueryConfig.HCGet().UseSphereLookup;
            if (m_TrySphere && HCQueryTiled(row.BuildingClass))
            {
                m_TrySphere = false;
                HCModuleReadiness.HCUse("Interiors", "resolve_tiled_routed");
            }
        }
        if (!m_Entry)
        {
            // Reuse only the same native query shape at this exact centre;
            // sphere and circle snapshots have different candidate-cap semantics.
            if (!m_Fresh) { m_Entry = HCInteriorTemplatePlacement.HCFindResolveObjects(position, m_TrySphere); }
            if (m_Entry) { m_QueryComplete = true; m_Sphere = m_Entry.Sphere; }
            else
            {
                if (m_RayAttempts < RAY_ATTEMPTS + RAY_ALT_ATTEMPTS)
                {
                    if (!HCNativeQueryAdmitted(row, mark)) { return false; }
                    int rayIndex = m_RayAttempts;
                    m_RayAttempts = m_RayAttempts + 1;
                    m_RayHits = null;
                    int shape = rayIndex;
                    int intersection = ObjIntersectGeom;
                    string altName;
                    if (rayIndex >= RAY_ATTEMPTS)
                    {
                        int alternate = rayIndex - RAY_ATTEMPTS;
                        int axis = alternate % 3;
                        shape = 0;
                        if (axis > 0) { shape = axis + 2; }
                        intersection = ObjIntersectView;
                        altName = "view";
                        if (alternate >= 3) { intersection = ObjIntersectFire; altName = "fire"; }
                        if (axis == 1) { altName = altName + "_x"; }
                        if (axis == 2) { altName = altName + "_z"; }
                    }
                    int rayMark = TickCount(0);
                    Object rayHouse = HCRayBuilding(position, row.BuildingClass, shape, intersection);
                    int rayTicks = TickCount(rayMark);
                    int raySize = 0;
                    string rayPhase = "ray";
                    if (rayIndex > 0) { rayPhase = "ray" + rayIndex.ToString(); }
                    if (altName != "")
                    {
                        rayPhase = "ray_alt_" + altName;
                        if (rayHouse) { HCRecordRayAltHit(altName); }
                        // One summary per class/boot: successful alternate, or final miss.
                        if (rayHouse || m_RayAttempts == RAY_ATTEMPTS + RAY_ALT_ATTEMPTS)
                        {
                            HCRayAltDiagnostic(row.BuildingClass, altName, rayHouse != null, rayTicks);
                        }
                    }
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
                        if (rayIndex > 0) { HCModuleReadiness.HCUse("Interiors", "resolve_ray_hit_alt"); }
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
                bool heavyFallback = HCRayHeavy(row.BuildingClass);
                if (heavyFallback)
                {
                    int fallbackNow = GetGame().GetTime();
                    if (s_HeavyFallbackUsed && fallbackNow - s_HeavyFallbackAt < HEAVY_FALLBACK_INTERVAL_MS)
                    {
                        m_HeavyParked = true;
                        if (s_HeavyParkLogged.Find(row.BuildingClass) < 0 && s_HeavyParkLogged.Count() < HEAVY_CLASS_CAP)
                        {
                            s_HeavyParkLogged.Insert(row.BuildingClass);
                            Print("[HC Interiors] resolve heavy_fallback_parked class=" + row.BuildingClass);
                        }
                        return false;
                    }
                    // Refused native admission must not spend the heavy grant.
                    if (!HCNativeQueryAdmitted(row, mark)) { return false; }
                    float fallbackMs = 100;
                    // Soak upper bounds: 140.623 ms House_2B04, 29.1 ms Tenement,
                    // 15.7 ms House_2B01 tiles (the same indivisible model cost).
                    if (row.BuildingClass == "Land_House_2B04") { fallbackMs = 141; }
                    if (row.BuildingClass == "Land_Tenement_Small") { fallbackMs = 30; }
                    if (row.BuildingClass == "Land_House_2B01") { fallbackMs = 16; }
                    float observedMs;
                    if (s_HeavyFallbackCosts.Find(row.BuildingClass, observedMs)) { fallbackMs = Math.Max(fallbackMs, observedMs); }
                    if (!HCWorkBudget.HCHeavyAdmit("interiors_resolve", fallbackMs)) { m_FrameWait = true; return false; }
                }
                if (m_TrySphere || heavyFallback)
                {
                    if (!heavyFallback && !HCNativeQueryAdmitted(row, mark)) { return false; }
                    if (heavyFallback)
                    {
                        s_HeavyFallbackUsed = true;
                        s_HeavyFallbackAt = GetGame().GetTime();
                        m_HeavyFallback = true;
                        HCModuleReadiness.HCUse("Interiors", "resolve_heavy_fallback");
                    }
                    m_Entry = new HCInteriorResolveEntry;
                    m_Entry.Position = position;
                    m_Entry.Sphere = true;
                    // Installed Game.c:930, sphere encloses every admissible
                    // origin (<=0.75 m in the unchanged exact filter).
                    int sphereMark = TickCount(0);
                    GetGame().GetObjectsAtPosition3D(position, 0.75, m_Entry.Objects, null);
                    int sphereTicks = TickCount(sphereMark);
                    if (heavyFallback)
                    {
                        m_HeavyFallbackTicks = sphereTicks;
                        float measuredMs = sphereTicks / HCWorkBudget.HCTicksPerMs();
                        s_HeavyFallbackCosts.Set(row.BuildingClass, measuredMs);
                    }
                    HCNoteQueryCost(row.BuildingClass, sphereTicks);
                    m_Entry.QuerySize = m_Entry.Objects.Count();
                    if (m_Entry.QuerySize > 256) { m_Entry.Objects.Clear(); }
                    HCInteriorTemplatePlacement.HCStoreResolveObjects(m_Entry);
                    m_QueryComplete = true;
                    m_Sphere = true;
                    string spherePhase = "query3d";
                    if (heavyFallback) { spherePhase = "heavy_fallback"; }
                    HCInteriorTemplatePlacement.HCRecordResolve(row, m_Entry.QuerySize, spherePhase, TickCount(mark));
                    return false;
                }
                if (!HCQueryTiled(row.BuildingClass))
                {
                    if (!HCNativeQueryAdmitted(row, mark)) { return false; }
                    int plainMark = TickCount(0);
                    m_Entry = HCInteriorTemplatePlacement.HCResolveObjects(position, m_Fresh);
                    HCNoteQueryCost(row.BuildingClass, TickCount(plainMark));
                    m_QueryComplete = true;
                    HCInteriorTemplatePlacement.HCRecordResolve(row, m_Entry.QuerySize, "query", TickCount(mark));
                    return false;
                }
                m_Entry = new HCInteriorResolveEntry;
                m_Entry.Position = position;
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
        // A completed heavy sphere goes straight to the normal final binding/not-found
        // handling below. Do not repeat its indivisible cost through circle/tiles.
        if (done && m_Sphere && !m_HeavyFallback && (m_Reason == "unresolved" || m_Reason == "query_cap"))
        {
            // Fallback starts on a separate grant; never hide a second native
            // query in this filter's timing/count. Keep exact class/tilt rules.
            m_TrySphere = false;
            m_Sphere = false;
            m_Fresh = true;
            m_Entry = null;
            m_Next = 0;
            m_QueryComplete = false;
            m_Complete = false;
            m_Reason = "unresolved";
            HCModuleReadiness.HCUse("Interiors", "resolve_query_fallback");
            return false;
        }
        if (done)
        {
            if (m_HeavyFallback)
            {
                int fallbackFound = 0;
                if (m_Found) { fallbackFound = 1; }
                Print("[HC Interiors] resolve heavy_fallback class=" + row.BuildingClass + " ticks=" + m_HeavyFallbackTicks.ToString() + " found=" + fallbackFound.ToString());
            }
            m_Binding.BoundObject = m_Found;
            m_Binding.HadHouse = m_Found != null;
            m_Binding.Reason = m_Reason;
            m_Binding.Complete = true;
            m_Binding.Pending = null;
        }
        return done;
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

    // Measured-heavy classes, committed list (no list type exists in the settings registry).
    // Evidence: soaks 165-175, window 2, `[HC Step] owner=Interiors ... heaviest=<class>#q2:query3d`,
    // one GetObjectsAtPosition3D(position, 0.75) costing 16.9, 20.8, 25.05 and 29.1 ms on
    // Land_Tenement_Small and 92-98 ms on Land_House_2B04 (soaks 170-172). No repo data shows that
    // Land_Tenement_Big or the other Land_House_2B variants share those models, so they stay unlisted
    // until a soak measures them. One comparison per statement (a continued "||" fails to compile).
    protected static bool HCRayHeavy(string buildingClass)
    {
        if (buildingClass == "Land_Tenement_Small") { return true; }
        if (buildingClass == "Land_House_2B04") { return true; }
        // R3 2026-12-05, 14-43/17-45/19-14: #q2:query0 tiles cost 8.3/15.7 ms.
        return buildingClass == "Land_House_2B01";
    }

    // Literal names keep the offline reach map aligned with the runtime counters.
    protected void HCRecordRayAltHit(string probeName)
    {
        if (probeName == "view") { HCModuleReadiness.HCUse("Interiors", "resolve_ray_alt_view"); }
        if (probeName == "view_x") { HCModuleReadiness.HCUse("Interiors", "resolve_ray_alt_view_x"); }
        if (probeName == "view_z") { HCModuleReadiness.HCUse("Interiors", "resolve_ray_alt_view_z"); }
        if (probeName == "fire") { HCModuleReadiness.HCUse("Interiors", "resolve_ray_alt_fire"); }
        if (probeName == "fire_x") { HCModuleReadiness.HCUse("Interiors", "resolve_ray_alt_fire_x"); }
        if (probeName == "fire_z") { HCModuleReadiness.HCUse("Interiors", "resolve_ray_alt_fire_z"); }
    }

    protected void HCRayAltDiagnostic(string buildingClass, string probeName, bool found, int ticks)
    {
        if (s_RayAltLogged.Find(buildingClass) >= 0 || s_RayAltLogged.Count() >= HEAVY_CLASS_CAP) { return; }
        s_RayAltLogged.Insert(buildingClass);
        int hitValue = 0;
        if (found) { hitValue = 1; }
        Print("[HC Interiors] ray_alt class=" + buildingClass + " probe=" + probeName + " hit=" + hitValue.ToString() + " ticks=" + ticks.ToString());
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
        string line = "[HC Interiors] ray_miss class=" + buildingClass + " rays=" + rayCount.ToString() + " last_ray_hits=" + hitTotal.ToString();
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

    // Installed scripts-1.30.164289: 3_Game/Global/DayZPhysics.c:49-92
    // RaycastRVParams; :98-107 hit obj/parent; :208 RaycastRVProxy reports those handles,
    // including landscape proxies. 1_Core/proto/EnDebug.c:140-148 CollisionFlags; the vanilla
    // callers 4_World/Classes/Hologram.c:1439 and UserActionsComponent/ActionTargets.c:249 use
    // ALLOBJECTS ("first contact for each object") to get several results from one ray.
    // Each probe is ONE RaycastRVProxy (the caller holds the native grant). Order, cheapest first:
    //   0    vertical 66 m segment through the recorded origin (zero radius, NEARESTCONTACT as before);
    //   1,2  the same vertical segment offset by RAY_ROOF_OFFSET_M on (+X,+Z) and (-X,-Z), for an
    //        open stairwell, courtyard or roof opening under the centre;
    //   3,4  horizontal segments along X then Z at RAY_MID_HEIGHT_M;
    //   5,6  the same at RAY_HIGH_HEIGHT_M;
    //   7,8  the same at RAY_LOW_HEIGHT_M (door and window openings can pass this height).
    // Horizontal segments run from -RAY_REACH_M to +RAY_REACH_M, so they begin and end outside the
    // footprint and cross an outer face (the former +-20 m probes could start inside a long building).
    // They use ALLOBJECTS because NEARESTCONTACT could return only a neighbour or tree nearest to the
    // start. Every hit (bounded by RAY_HITS_SCANNED) is checked, since a proxy hierarchy can return
    // several results; the unchanged exact class/0.75 m/tilt filter below decides, only a unique
    // match binds, so a wrong or ambiguous hit never places anything. This bounds requests, not
    // native latency: ray cost needs retail soak evidence.
    // Alternates use scripts-1.30.164423 3_Game/Global/DayZPhysics.c:67-73
    // (View/Fire type), :78-90 (constructor/defaults), :208 (RaycastRVProxy).
    // Order: View vertical/X/Z, Fire vertical/X/Z, using shapes 0/3/4 above.
    // Vanilla 4_World/Classes/Hologram.c:1162 also probes with ObjIntersectFire.
    protected Object HCRayBuilding(vector position, string buildingClass, int probe, int intersection)
    {
        vector rayStart = position + "0 64 0";
        vector rayEnd = position + "0 -2 0";
        bool horizontal = probe >= 3;
        if (probe == 1 || probe == 2)
        {
            float roofOffset = RAY_ROOF_OFFSET_M;
            if (probe == 2) { roofOffset = -RAY_ROOF_OFFSET_M; }
            rayStart = position + Vector(roofOffset, 64, roofOffset);
            rayEnd = position + Vector(roofOffset, -2, roofOffset);
        }
        if (horizontal)
        {
            float rayHeight = RAY_MID_HEIGHT_M;
            if (probe == 5 || probe == 6) { rayHeight = RAY_HIGH_HEIGHT_M; }
            if (probe == 7 || probe == 8) { rayHeight = RAY_LOW_HEIGHT_M; }
            if (probe % 2 == 1)
            {
                rayStart = position + Vector(-RAY_REACH_M, rayHeight, 0);
                rayEnd = position + Vector(RAY_REACH_M, rayHeight, 0);
            }
            else
            {
                rayStart = position + Vector(0, rayHeight, -RAY_REACH_M);
                rayEnd = position + Vector(0, rayHeight, RAY_REACH_M);
            }
        }
        RaycastRVParams ray = new RaycastRVParams(rayStart, rayEnd);
        ray.type = intersection;
        if (horizontal) { ray.flags = CollisionFlags.ALLOBJECTS; }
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
        if (HCRayHeavy(buildingClass)) { return true; }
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
    // remaining rows are routed to the sliced path. The first occurrence still pays once.
    protected static void HCNoteQueryCost(string buildingClass, int ticks)
    {
        if (ticks < HCWorkBudget.HCTicksPerMs() * HCInteriorPlacementCursor.RESOLVE_HEAVY_MS) { return; }
        HCModuleReadiness.HCUse("Interiors", "resolve_query_heavy");
        if (s_HeavyClasses.Find(buildingClass) >= 0 || s_HeavyClasses.Count() >= HEAVY_CLASS_CAP) { return; }
        s_HeavyClasses.Insert(buildingClass);
        float heavyMs = ticks / HCWorkBudget.HCTicksPerMs();
        Print("[HC Interiors] heavy resolve query routed to sliced path class=" + buildingClass + " ms=" + heavyMs.ToString());
    }

    // Measured-heavy this boot, or in the build 131 list below.
    protected bool HCQueryTiled(string buildingClass)
    {
        if (HCQuerySliced(buildingClass)) { return true; }
        return s_HeavyClasses.Find(buildingClass) >= 0;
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
