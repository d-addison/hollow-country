// W5-PERF: production lifecycle uses HCInteriorPlacementCursor: <=1 prop attempt per
// cursor step, <=1 resolver native query per grant; HCUnitBudget bounds steps per tick.
// Native scripts-1.30.164289: 3_Game/Global/Game.c:923 GetObjectsAtPosition;
// Object.c:287/305/311/873 position/orientation/set/model transform;
// 1_Core/proto/EnScript.c:380/394/407 Count/Find/Insert;
// EnConvert.c:30/210 ToString/DistanceSq; EnDebug.c:96 Print;
// EnMath.c:553 Min. Shared time/player cache: World/HCWorkBudget.c.
// Native 1.30.164289: 3_Game/Global/Game.c:703 CreateObjectEx;
// 3_Game/CE/CentralEconomy.c:30-33 NOLIFETIME/NOPERSISTENCY_WORLD flags.
// One deterministic startup pass, advanced in bounded batches by module ticks.
// Issue #138 round 2: every native step of a creation attempt is sub-timed with EnSystem.c:106
// TickCount into the shared Core/HCStepTimer (owner=Interiors, one '[HC Step]' line per window).
// Resolve work is staged; placement predicates, flags and order remain unchanged.
class HCInteriorTemplatePlacement
{
    static const int STEP_RESOLVE = 0;   // Resolve: Game.c:923 GetObjectsAtPosition at the house
    static const int STEP_LOOKUP = 1;    // template/slot lookup, Object.c:873 ModelToWorld, :305 GetOrientation
    static const int STEP_INSPECT = 2;   // Available -> InspectProp: a second GetObjectsAtPosition3D
    static const int STEP_CREATE = 3;    // Game.c:703 CreateObjectEx (CREATEPHYSICS)
    static const int STEP_ORIENT = 4;    // Object.c:311 SetOrientation
    static const int STEP_LOG = 5;       // LogPropBox: Object.c:358 ClippingInfo + Print (<=25 types)
    static const int STEP_SCHEDULE = 6;  // CallLater queueing of the deferred pathgraph update
    static const int STEP_MAINT = 7;     // module search maintenance phases
    protected static ref HCStepTimer s_Steps;
    protected static string s_LastType;
    // Objects the last house resolve query returned; the step line shows it as heaviest=<type>#q<n>.
    protected static int s_LastQuery;
    // ":ray"/":query3d"/":query"/":filter" from the last visit; empty for direct resolves.
    protected static string s_LastPhase;
    protected static ref HCPathgraphRefresh s_TemplateRegion;
    protected static HCInteriorFurnishRow s_PathgraphRow;
    protected static bool s_Started;
    protected static int s_Placed;
    protected static int s_Capped;
    protected static int s_DeferredNext;
    protected static ref array<ref HCInteriorFurnishRow> s_Deferred = new array<ref HCInteriorFurnishRow>;
    protected static string s_ResolveReason;
    protected static ref array<Object> s_Houses = new array<Object>;
    protected static ref map<string, int> s_Refused = new map<string, int>;
    protected static ref array<string> s_BoxLogged = new array<string>;
    // Exact query centres only: nearby rows can have different ambiguity/refusal results.
    // FIFO bounds retained snapshots and lookup work; never retain >256 native objects per entry.
    static const int RESOLVE_CACHE_LIMIT = 128;
    protected static ref array<ref HCInteriorResolveEntry> s_ResolveCache = new array<ref HCInteriorResolveEntry>;
    protected static int s_ResolveNext;

    // Lifetime results use validated unique catalog SlotId values (0..1499),
    // not rounded coordinates. No eviction: one Object/refusal per catalog row.
    // ResetPlacement deliberately leaves these static-map bindings intact.
    // Synthetic rows (Shelters, SlotId -1) never enter the map, and a slot whose
    // first binding was for another class/position is never reused (build 166:
    // every regional shelter shared slot 0's building and failed bounds).
    protected static ref map<int, ref HCInteriorResolvedBuilding> s_Bindings = new map<int, ref HCInteriorResolvedBuilding>;

    // Read-only refusal summary; callers bound indices by HCRefusedCount.
    static int HCRefusedCount() { return s_Refused.Count(); }
    static string HCRefusedKey(int index) { return s_Refused.GetKey(index); }
    static int HCRefusedValue(int index) { return s_Refused.GetElement(index); }

    static HCInteriorResolvedBuilding HCBinding(HCInteriorFurnishRow row)
    {
        string key = row.BuildingClass + "@" + HCInteriorTemplates.AsVector(row.Position).ToString();
        HCInteriorResolvedBuilding binding;
        if (row.SlotId >= 0 && row.SlotId < 1500) { binding = s_Bindings.Get(row.SlotId); }
        if (binding && binding.Key == key) { return binding; }
        bool mismatch = binding != null;
        binding = new HCInteriorResolvedBuilding;
        binding.Key = key;
        if (mismatch)
        {
            HCModuleReadiness.HCUse("Interiors", "resolve_binding_mismatch");
            return binding;
        }
        if (row.SlotId >= 0 && row.SlotId < 1500) { s_Bindings.Set(row.SlotId, binding); }
        return binding;
    }

    static HCInteriorResolveCursor HCResolver(HCInteriorFurnishRow row)
    {
        // Published furnishing rows always have a preloaded, validated template.
        if (!HCInteriorTemplates.Template(row.BuildingClass)) { return null; }
        HCInteriorResolvedBuilding binding = HCBinding(row);
        if (!binding.Pending) { binding.Pending = new HCInteriorBoundedResolveCursor; }
        return binding.Pending;
    }

    static void ResetPlacement()
    {
        s_TemplateRegion = null;
        s_PathgraphRow = null;
        s_Started = false;
        s_Placed = 0;
        s_Capped = 0;
        s_DeferredNext = 0;
        s_Deferred.Clear();
        s_ResolveReason = "";
        s_Houses.Clear();
        s_Refused.Clear();
        s_BoxLogged.Clear();
        s_LastType = "";
        s_LastQuery = 0;
        s_LastPhase = "";
        s_ResolveCache.Clear();
        s_ResolveNext = 0;
    }

    // Shared sub-timer of the Interiors module tick; the step order matches the STEP_* indices.
    static HCStepTimer HCSteps()
    {
        if (s_Steps) { return s_Steps; }
        s_Steps = new HCInteriorPlacementSteps("Interiors");
        s_Steps.HCDefine("resolve");
        s_Steps.HCDefine("lookup");
        s_Steps.HCDefine("inspect");
        s_Steps.HCDefine("create");
        s_Steps.HCDefine("orient");
        s_Steps.HCDefine("log");
        s_Steps.HCDefine("schedule");
        s_Steps.HCDefine("maint");
        return s_Steps;
    }

    // House class, plus ':' and the prop type once a slot reached the creation path.
    static string HCLastType() { return s_LastType; }

    // One deferred engine rebuild for the merged final transforms.
    static void HCTimedPathgraph(HCPathgraphRefresh region)
    {
        if (!GetGame() || !region) { return; }
        int mark = TickCount(0);
        region.Update();
        HCPathgraphRefresh.Release(region);
        HCInteriorPathgraph.Applied();
        HCSteps().HCDeferred(TickCount(mark));
    }

    static void LogPropBox(Object prop)
    {
        if (!prop)
        {
            return;
        }
        string propType = prop.GetType();
        if (s_BoxLogged.Find(propType) >= 0 || s_BoxLogged.Count() >= 25)
        {
            return;
        }
        s_BoxLogged.Insert(propType);
        // Installed 1.30.164289: 3_Game/Entities/Object.c:358 (model clipping min/max).
        // 1_Core/proto/EnConvert.c:138: false emits space-separated vector components.
        // Observe only the already-created furnishing prop; no measurement spawns.
        vector propBox[2];
        prop.ClippingInfo(propBox);
        vector propMin = propBox[0];
        vector propMax = propBox[1];
        if (!HCInteriorRules.SaneVector(propMin, 100) || !HCInteriorRules.SaneVector(propMax, 100) || propMin[0] >= propMax[0] || propMin[1] >= propMax[1] || propMin[2] >= propMax[2])
        {
            return;
        }
        Print("[HC Interiors] prop box type=" + propType + " min=<" + propMin.ToString(false) + "> max=<" + propMax.ToString(false) + ">");
    }

    // Stairs shipped as keep-out boxes cover only the rising cells. The landing at either end is where
    // a prop would cut the only route upstairs, so it keeps a 0.3 m floor margin (doors get 0.6 m).
    static const float STAIR_LANDING_MARGIN = 0.3;

    static bool StairLandingClear(HCInteriorTemplate templateRow, HCInteriorTemplatePropSlot propRow)
    {
        if (!templateRow || !propRow || !propRow.Bounds) { return true; }
        foreach (HCInteriorTemplateKeepOut keepOut : templateRow.KeepOuts)
        {
            if (keepOut.Kind != "stair") { continue; }
            if (HCInteriorTemplates.Intersects(propRow.Bounds.Min, propRow.Bounds.Max, keepOut.Min, keepOut.Max, STAIR_LANDING_MARGIN)) { return false; }
        }
        return true;
    }

    static void CountRefusal(string reason, int count)

    {
        s_Refused.Set(reason, s_Refused.Get(reason) + count);
    }

    // Native 1_Core/proto/EnScript.c:380/385/389/407 Count/Clear/Set/Insert.
    // Reuse the 0.75 m native candidate query for all slices/templates at this building centre.
    // Filtering still runs on live object state in Resolve; cached failure snapshots retain #q.
    static HCInteriorResolveEntry HCFindResolveObjects(vector position, bool sphere = false)
    {
        foreach (HCInteriorResolveEntry cached : s_ResolveCache)
        {
            if (cached.Position == position && cached.Sphere == sphere)
            {
                return cached;
            }
        }
        return null;
    }

    static HCInteriorResolveEntry HCResolveObjects(vector position, bool fresh = false)
    {
        HCInteriorResolveEntry cached;
        if (!fresh) { cached = HCFindResolveObjects(position); }
        if (cached) { return cached; }
        HCInteriorResolveEntry entry = new HCInteriorResolveEntry;
        entry.Position = position;
        // #275: the sphere query still cost 20 ms on Tenement after cargo
        // enumeration was removed (boot 117). Resolve needs a building origin,
        // not a spherical geometry intersection. Use the native circle query
        // (Game.c:923; GeyserArea.c:210 passes null for unused cargo), then keep
        // the existing exact class / <=0.75 m 3D origin / ambiguity / tilt checks
        // in the staged filter. Retain the 256-candidate cap. Native query cost
        // and binding equivalence still require observation.
        GetGame().GetObjectsAtPosition(position, 0.75, entry.Objects, null);
        entry.QuerySize = entry.Objects.Count();
        if (entry.QuerySize > 256)
        {
            entry.Objects.Clear();
        }
        HCStoreResolveObjects(entry);
        return entry;
    }

    // Publish only completed sphere/circle snapshots. A ray hit binds its row
    // privately; it is not a candidate enumeration and must never enter this cache.
    // Other rows must never consume an unfinished tiled union.
    static void HCStoreResolveObjects(HCInteriorResolveEntry entry)
    {
        if (s_ResolveCache.Count() < RESOLVE_CACHE_LIMIT)
        {
            s_ResolveCache.Insert(entry);
        }
        else
        {
            s_ResolveCache.Set(s_ResolveNext, entry);
            s_ResolveNext = (s_ResolveNext + 1) % RESOLVE_CACHE_LIMIT;
        }
    }

    // Keep query/filter attribution within the existing resolve stage and
    // eight-step timer. The heaviest suffix distinguishes an indivisible
    // native query from a bounded script filter on the next native boot.
    static void HCRecordResolve(HCInteriorFurnishRow row, int querySize, string phase, int ticks)
    {
        HCSteps().HCAdd(STEP_RESOLVE, ticks);
        s_LastQuery = querySize;
        s_LastPhase = ":" + phase;
        s_LastType = row.BuildingClass + "#q" + querySize.ToString() + s_LastPhase;
    }

    static Object Resolve(HCInteriorFurnishRow row)

    {
        s_ResolveReason = "unresolved";
        vector position = HCInteriorTemplates.AsVector(row.Position);
        HCInteriorResolveEntry entry = HCResolveObjects(position);
        s_LastQuery = entry.QuerySize;
        if (s_LastQuery > 256)

        {
            s_ResolveReason = "query_cap";
            return null;
        }
        Object found;
        foreach (Object object : entry.Objects)

        {
            if (!object || object.IsPlainObject() || object.GetType() != row.BuildingClass || vector.DistanceSq(position, object.GetPosition()) > 0.5625)

            {
                continue;
            }
            if (found)

            {
                s_ResolveReason = "ambiguous";
                return null;
            }
            found = object;
        }
        if (!found)

        {
            return null;
        }
        vector orientation = found.GetOrientation();
        if (!HCInteriorRules.SaneVector(orientation, 360) || !HCInteriorRules.TiltAcceptable(orientation, HCInteriorRules.MAX_HOUSE_TILT_DEGREES))

        {
            s_ResolveReason = "tilted";
            return null;
        }
        s_ResolveReason = "";
        return found;
    }

    static bool Available(HCInteriorsModule module, vector position, vector orientation, string type, string buildingClass)

    {
        Object reusable;
        // Same orphan refusal as the shared InspectProp check. Never adopt a foreign prop or
        // duplicate a possible persistent object at the intended slot. A heavy building's native
        // sphere (14.7 to 29 ms, soak 176) cannot be split, so its slots compare only the props
        // this module owns; the first measured heavy call joins the list for the rest of the boot.
        if (HCInteriorResolveCursor.HCInspectHeavy(buildingClass))
        {
            HCModuleReadiness.HCUse("Interiors", "inspect_native_skipped");
            return module.InspectOwnedProp(position, orientation, type, reusable) == 0;
        }
        int mark = TickCount(0);
        int decision = module.InspectProp(position, orientation, type, reusable);
        HCInteriorResolveCursor.HCNoteInspectCost(buildingClass, TickCount(mark));
        return decision == 0;
    }

    static Object Spawn(string type, vector position, vector orientation)

    {
        // Final transform precedes pathgraph influence and the deferred rebuild.
        int flags = ECE_SETUP | ECE_KEEPHEIGHT | ECE_CREATEPHYSICS | ECE_NOLIFETIME | ECE_NOPERSISTENCY_WORLD;
        HCStepTimer steps = HCSteps();
        int mark = TickCount(0);
        Object object = GetGame().CreateObjectEx(type, position, flags, RF_IGNORE);
        steps.HCAdd(STEP_CREATE, TickCount(mark));
        if (object)

        {
            mark = TickCount(0);
            object.SetOrientation(orientation);
            HCGroundSnap.Snap(object);
            steps.HCAdd(STEP_ORIENT, TickCount(mark));
        }
        return object;
    }

    static void Schedule(array<Object> objects)
    {
        HCInteriorPathgraph.Schedule(objects);
    }

    static void PlaceRow(HCInteriorsModule module, HCInteriorFurnishRow row, HCSettings settings, array<Object> placed)
    {
        HCPlaceRowSlice(module, row, settings, placed, 0, 5, 0, 0);
    }

    // A production cursor visits one slot per grant. Retain bounds across
    // those visits, including refusal/limit exits, and queue only at row end.
    static bool HCPlaceRowSlice(HCInteriorsModule module, HCInteriorFurnishRow row, HCSettings settings, array<Object> placed, int firstSlot, int slotCount, int resume, int placedBefore, HCInteriorResolveCursor resolved = null)
    {
        if (s_PathgraphRow != row)
        {
            if (s_TemplateRegion) { HCInteriorPathgraph.HCQueueRegion(s_TemplateRegion); }
            s_TemplateRegion = new HCPathgraphRefresh;
            s_PathgraphRow = row;
        }
        bool result = HCPlaceRowSliceWork(module, row, settings, placed, firstSlot, slotCount, resume, placedBefore, resolved);
        bool finished = !result;
        if (firstSlot + slotCount >= row.Props.Count()) { finished = true; }
        if (finished)
        {
            HCInteriorPathgraph.HCQueueRegion(s_TemplateRegion);
            s_TemplateRegion = null;
            s_PathgraphRow = null;
        }
        return result;
    }

    static bool HCPlaceRowSliceWork(HCInteriorsModule module, HCInteriorFurnishRow row, HCSettings settings, array<Object> placed, int firstSlot, int slotCount, int resume, int placedBefore, HCInteriorResolveCursor resolved = null)

    {
        int limit = Math.Min(settings.HCSearchCap("MaxFurnishedProps", settings.MaxFurnishedProps), 1500);
        int houseLimit = Math.Min(settings.HCSearchCap("MaxPropsPerInterior", settings.MaxPropsPerInterior), 5);
        s_LastType = row.BuildingClass;
        if (placed.Count() >= limit)

        {
            s_Capped = s_Capped + row.Props.Count();
            return false;
        }
        HCStepTimer steps = HCSteps();
        int mark = TickCount(0);
        Object house;
        if (resolved)
        {
            house = resolved.HCHouse();
            s_ResolveReason = resolved.HCReason();
            s_LastQuery = resolved.HCQuerySize();
        }
        else { s_LastPhase = ""; house = Resolve(row); }
        steps.HCAdd(STEP_RESOLVE, TickCount(mark));
        s_LastType = row.BuildingClass + "#q" + s_LastQuery.ToString() + s_LastPhase;
        if (!house)

        {
            CountRefusal(s_ResolveReason, row.Props.Count());
            return false;
        }
        if (resume == 0 && s_Houses.Find(house) >= 0)

        {
            CountRefusal("duplicate_house", row.Props.Count());
            return false;
        }
        if (resume == 0) { s_Houses.Insert(house); }
        mark = TickCount(0);
        HCInteriorTemplate templateRow = HCInteriorTemplates.Template(row.BuildingClass);
        steps.HCAdd(STEP_LOOKUP, TickCount(mark));
        if (!templateRow)

        {
            CountRefusal("binding", row.Props.Count());
            return false;
        }
        if (row.Props.Count() > houseLimit)
        {
            // Namespaced keys share the existing once-only diagnostic cache.
            string capKey = "cap_" + row.BuildingClass;
            if (s_BoxLogged.Find(capKey) < 0)
            {
                Print("[HC Interiors] furnishing capped class=" + row.BuildingClass + " limit=" + houseLimit.ToString());
                s_BoxLogged.Insert(capKey);
            }
        }
        int houseCount = placedBefore;
        int slotIndex = -1;
        foreach (int slotId : row.Props)

        {
            slotIndex = slotIndex + 1;
            if (slotIndex < firstSlot || slotIndex >= firstSlot + slotCount) { continue; }
            if (placed.Count() >= limit || houseCount >= houseLimit)

            {
                s_Capped = s_Capped + 1;
                continue;
            }
            mark = TickCount(0);
            HCInteriorTemplatePropSlot slot = HCInteriorTemplates.Prop(templateRow, slotId);
            if (!slot || !HCInteriorTemplates.HistoryAllows(slot, row.History) || !HCInteriorTemplates.SlotClear(templateRow, slot))

            {
                steps.HCAdd(STEP_LOOKUP, TickCount(mark));
                CountRefusal("clearance", 1);
                continue;
            }
            if (!StairLandingClear(templateRow, slot))
            {
                steps.HCAdd(STEP_LOOKUP, TickCount(mark));
                CountRefusal("stair_landing", 1);
                continue;
            }
            vector position = house.ModelToWorld(HCInteriorTemplates.AsVector(slot.Position));
            vector orientation = HCInteriorTemplates.AsVector(slot.Orientation);
            orientation[0] = orientation[0] + house.GetOrientation()[0];
            s_LastType = row.BuildingClass + ":" + slot.Type + "#q" + s_LastQuery.ToString() + s_LastPhase;
            steps.HCAdd(STEP_LOOKUP, TickCount(mark));
            mark = TickCount(0);
            bool available = Available(module, position, orientation, slot.Type, row.BuildingClass);
            steps.HCAdd(STEP_INSPECT, TickCount(mark));
            if (!available)

            {
                CountRefusal("foreign_or_ambiguous_prop", 1);
                continue;
            }
            Object object = Spawn(slot.Type, position, orientation);
            if (!object)

            {
                CountRefusal("create_failed", 1);
                continue;
            }
            mark = TickCount(0);
            LogPropBox(object);
            steps.HCAdd(STEP_LOG, TickCount(mark));
            placed.Insert(object);
            mark = TickCount(0);
            s_TemplateRegion.IncludeRespectConfig(object);
            steps.HCAdd(STEP_SCHEDULE, TickCount(mark));
            houseCount = houseCount + 1;
            s_Placed = s_Placed + 1;
            HCModuleReadiness.HCUse("Interiors", "prop_placed");
        }
        // The wrapper queues the merged region after the final slot.
        return true;
    }

    // Native 1.30.164289: 3_Game/Global/Game.c:945 GetPlayers(out array<Man>),
    // 3_Game/Entities/Object.c:287 GetPosition; 1_Core/proto/EnConvert.c:210 DistanceSq.
    static bool PlayersNearRow(HCInteriorFurnishRow row, array<Man> players)
    {
        vector rowPosition = HCInteriorTemplates.AsVector(row.Position);
        foreach (Man nearbyPlayer : players)
        {
            if (nearbyPlayer && vector.DistanceSq(nearbyPlayer.GetPosition(), rowPosition) <= 900.0)
            {
                return true;
            }
        }
        return false;
    }

    static bool DeferredPlacementPending()
    {
        return s_Deferred.Count() > 0;
    }

    static void Place(HCInteriorsModule module, HCSettings settings, array<Object> placed, int firstRow = 0)
    {
        if (s_Started || !HCInteriorTemplates.Loaded())
        {
            return;
        }
        array<ref HCInteriorFurnishRow> rows = HCInteriorTemplates.FurnishRows();
        if (firstRow < 0)
        {
            Print("[HC Interiors] templates placement queued max_attempted_props_per_tick=1");
            return;
        }
        if (firstRow == 0)
        {
            int queuedRows = rows.Count();
            Print("[HC Interiors] templates placement queued rows=" + queuedRows.ToString() + " max_attempted_props_per_tick=1");
        }
        array<Man> players = new array<Man>();
        GetGame().GetPlayers(players);
        bool retrying = firstRow >= rows.Count();
        int rowCount = Math.Min(10, rows.Count() - firstRow);
        if (retrying)
        {
            rowCount = Math.Min(10, s_Deferred.Count());
        }
        int examined = 0;
        // Every admitted row contains <=5 slots: <=50 attempted props per tick.
        // Deferred rows are existing catalog references, bounded by its row cap.
        while (examined < rowCount)
        {
            HCInteriorFurnishRow row;
            if (retrying)
            {
                if (s_DeferredNext >= s_Deferred.Count()) { s_DeferredNext = 0; }
                row = s_Deferred[s_DeferredNext];
            }
            else
            {
                row = rows[firstRow + examined];
            }
            examined = examined + 1;
            // Defer before resolving/claiming the house or mutating any prop state.
            if (PlayersNearRow(row, players))
            {
                if (retrying)
                {
                    s_DeferredNext = s_DeferredNext + 1;
                }
                else
                {
                    s_Deferred.Insert(row);
                }
                continue;
            }
            if (retrying)
            {
                // Native 1_Core/proto/EnScript.c:463 swaps the last row into this slot.
                s_Deferred.Remove(s_DeferredNext);
            }
            if (HCInteriorRules.PlacementAdmitted())
            {
                module.PlaceCandidate(row, settings);
            }
            else
            {
                CountRefusal("acceptance_pending", row.Props.Count());
            }
        }
        if (firstRow + examined < rows.Count() || DeferredPlacementPending()) { return; }
        s_Started = true;
        string summary = "[HC Interiors] templates placement placed=" + s_Placed.ToString() + " capped=" + s_Capped.ToString();
        int reasonIndex = 0;
        // Only fixed refusal reasons enter this map (<=11).
        while (reasonIndex < s_Refused.Count() && reasonIndex < 16)
        {
            summary = summary + " refused_" + s_Refused.GetKey(reasonIndex) + "=" + s_Refused.GetElement(reasonIndex).ToString();
            reasonIndex = reasonIndex + 1;
        }
        Print(summary + "; native acceptance pending");
    }
}
