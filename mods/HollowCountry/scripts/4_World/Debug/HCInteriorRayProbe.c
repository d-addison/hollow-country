// Diag-only, read-only v18 matrix. No registration/allocation/output when unarmed.
// Native citations: scripts-1.30.164423 (relative to native-scripts snapshot):
// 3_Game/Entities/Object.c:103 GetBoundingCenter, :287 GetPosition, :305 GetOrientation,
// :358 ClippingInfo (model-space min/max), :370 GetCollisionBox, :467 GetType.
// 3_Game/Global/Game.c:930 GetObjectsAtPosition3D, :1120 IsServer, :1176 SurfaceY.
// 3_Game/Global/DayZPhysics.c:49-92 params/defaults/types, :98-116 result, :208 RaycastRVProxy.
// 1_Core/proto/EnDebug.c:140-149 CollisionFlags (enum values, NOT documented bit masks;
// ALLOBJECTS|FIRSTCONTACT is deliberately experimental, recorded alongside ALLOBJECTS).
// 1_Core/proto/EnSystem.c:106 TickCount, :128 GetCLIParam, :397 FileExist,
// :417 OpenFile, :443 CloseFile, :462 FPrint, :525 MakeDirectory, :531 CopyFile.
// 3_Game/tools/JsonFileLoader.c:69 LoadData, :85 MakeData.
// 1_Core/proto/EnDebug.c:96 Print; EnString.c:113 Substring, :156 Replace, :199 Length, :319 TrimInPlace.
// 1_Core/proto/EnScript.c:380 Count, :394 Find, :407 Insert, :385 Clear;
// EnScript.c:866 map.Get, :902 Set, :917 Contains; EnConvert.c:30/115 int/float.ToString, :210 vector.DistanceSq.
// EnMath.c:331 Sin, :343 Cos, :413 Round, :540 Clamp, :553 Min, :566 Max.
// Object references are weak and revalidated before every cast. No mutation natives.
// Input: {"rows":[{"class":"Land_...","x":1,"y":2,"z":3}],"slice_ms":8,"units_per_tick":32}
// A bare row array is also accepted. class is remapped only for the Enforce JSON DTO.
// Matrix: segment-major (p0..p8,v0,v+,v-,x1.5,z1.5,x3,z3), then Geom/View/Fire,
// then nearest/all/all_first. '~' means uncast (missing/ambiguous/stale truth).
class HCRayProbeInputRow
{
    string building_class;
    float x;
    float y;
    float z;
}
class HCRayProbeInput
{
    ref array<ref HCRayProbeInputRow> rows;
    float slice_ms;
    int units_per_tick;
    // 1: cast the nine production cells before any sphere touches the row.
    int cold_first;
}
class HCRayProbeContact
{
    int cell;
    string object_type;
    string parent_type;
    float height;
    // Nearest among the inspected first 32; native results need not be sorted.
    string nearest_type;
    string nearest_parent;
    float nearest_height;
}
class HCRayProbeRow
{
    string building_class;
    vector position;
    string truth = "0";
    bool stale;
    int truth_queries;
    int sphere_ticks;
    vector actual_position;
    vector orientation;
    vector clip_min;
    vector clip_max;
    bool collision_box_valid;
    vector collision_min;
    vector collision_max;
    vector bounding_center;
    ref array<float> surface_y = new array<float>;
    string matrix;
    ref array<int> hit_counts = new array<int>;
    ref array<int> ticks = new array<int>;
    ref array<ref HCRayProbeContact> occluders = new array<ref HCRayProbeContact>;
    // cold_first only: production cells before the truth sphere, with the
    // production class/0.75 m/tilt filter; then a second sphere's cost.
    string cold;
    ref array<int> cold_ticks = new array<int>;
    ref array<int> cold_hits = new array<int>;
    int sphere_ticks_second = -1;
}
class HCRayProbeClass
{
    string building_class;
    int rows;
    int current_misses;
    int rescued;
    ref array<int> max_ticks = new array<int>;
    ref array<int> found = new array<int>;
}
class HCRayProbeHeader
{
    int schema = 1;
    string run_id;
    int furnish_rows;
    int shelter_rows;
    int input_rows;
    int holdout_rows;
    string holdouts = "pending";
    int total;
    int done;
    int truth_found;
    int ambiguous;
    float ticks_per_ms;
    float slice_ms;
    int units_per_tick;
    int cold_first;
    ref array<string> cell_order = new array<string>;
    ref array<int> current_cells = new array<int>;
}
class HCRayProbeGate
{
    static bool HCArmed()
    {
        if (!GetGame() || !GetGame().IsServer()) { return false; }
        string value;
        return GetCLIParam("hcRayProbe", value) || FileExist("$profile:HollowCountry/rayprobe/arm.flag");
    }
}
class HCInteriorRayProbeModule : HCModule
{
    static const string DIR = "$profile:HollowCountry/rayprobe";
    static const string PART = "$profile:HollowCountry/rayprobe/result.json.part";
    static const string RESULT = "$profile:HollowCountry/rayprobe/result.json";
    protected ref HCOperationalStatus m_Operational = new HCOperationalStatus;
    protected ref HCWorkBudget m_Budget = new HCWorkBudget;
    protected ref HCRayProbeHeader m_Header = new HCRayProbeHeader;
    protected ref array<ref HCRayProbeRow> m_Rows = new array<ref HCRayProbeRow>;
    protected ref array<ref HCRayProbeClass> m_Classes = new array<ref HCRayProbeClass>;
    protected ref map<string, int> m_ClassIndex = new map<string, int>;
    protected ref map<string, bool> m_Seen = new map<string, bool>;
    protected ref HCRayProbeInput m_Input;
    protected ref array<Object> m_Objects = new array<Object>;
    protected ref array<CargoBase> m_Cargos = new array<CargoBase>;
    protected ref array<ref RaycastRVResult> m_Hits = new array<ref RaycastRVResult>;
    protected Object m_Truth;
    protected bool m_Running;
    protected bool m_Begun;
    protected bool m_Done;
    protected float m_Elapsed;
    protected float m_Progress;
    protected float m_Slice = 8;
    protected int m_Units = 32;
    protected int m_Source;
    protected int m_SourceRow;
    protected int m_Site;
    protected int m_Alternate;
    protected int m_Cell = -1;
    protected int m_ColdCell;
    protected int m_Class;
    protected FileHandle m_File;
    protected int m_WriteStage;
    protected int m_WriteRow;
    protected string m_Text;
    protected int m_TextAt;
    protected int m_SummaryClass;
    protected int m_SummaryCell = -1;

    override string GetName() { return "InteriorRayProbe"; }
    override HCOperationalStatus HCGetOperationalStatus()
    {
        HCModuleReadiness.HCDerive(m_Operational, m_Running, "", "", "ray_probe_armed");
        return m_Operational;
    }
    override bool IsEnabled(HCSettings settings) { return HCRayProbeGate.HCArmed(); }
    override void OnStart(HCSettings settings) { m_Running = HCRayProbeGate.HCArmed(); }
    override void OnStop()
    {
        if (m_File) { CloseFile(m_File); m_File = null; }
        m_Running = false;
        m_Truth = null;
        m_Objects.Clear(); m_Cargos.Clear(); m_Hits.Clear();
    }
    override void OnTick(float deltaTime)
    {
        if (!m_Running || m_Done || deltaTime <= 0) { return; }
        m_Elapsed += deltaTime;
        if (m_Elapsed < 30) { return; }
        if (!m_Begun) { HCBegin(); m_Begun = true; }
        m_Progress += deltaTime;
        if (m_Progress >= 60)
        {
            m_Progress = 0;
            Print("[HC RayProbe] progress rows=" + m_Header.done.ToString() + "/" + m_Header.total.ToString() + " truth_found=" + m_Header.truth_found.ToString() + " ambiguous=" + m_Header.ambiguous.ToString());
        }
        m_Budget.HCReset(m_Units, m_Slice);
        while (!m_Done && m_Budget.HCContinue())
        {
            if (m_WriteStage > 0) { HCWriteStep(); }
            else if (m_Source < 4) { HCSourceStep(); }
            else if (m_Header.done < m_Rows.Count()) { HCProbeStep(); }
            else { HCSummaryStep(); }
        }
    }
    protected void HCBegin()
    {
        m_Header.run_id = "rayprobe-" + TickCount(0).ToString();
        MakeDirectory("$profile:HollowCountry"); MakeDirectory(DIR);
        string raw;
        string error;
        if (HCGroupIO.HCReadRaw("$profile:HollowCountry/rayprobe/input.json", 1048576, raw))
        {
            raw.TrimInPlace();
            raw.Replace("\"class\"", "\"building_class\"");
            if (raw.Length() > 0 && raw.Substring(0, 1) == "[") { raw = "{\"rows\":" + raw + "}"; }
            if (!JsonFileLoader<HCRayProbeInput>.LoadData(raw, m_Input, error) || !m_Input || !m_Input.rows)
            {
                m_Input = null;
                Print("[HC RayProbe] input skipped reason=invalid_json_or_rows");
            }
        }
        else { Print("[HC RayProbe] input skipped reason=missing_or_unreadable"); }
        if (m_Input)
        {
            if (m_Input.slice_ms > 0) { m_Slice = Math.Clamp(m_Input.slice_ms, 1, 32); }
            if (m_Input.units_per_tick > 0) { m_Units = Math.Clamp(m_Input.units_per_tick, 1, 256); }
            if (m_Input.cold_first > 0) { m_Header.cold_first = 1; }
        }
        m_Header.slice_ms = m_Slice; m_Header.units_per_tick = m_Units;
        array<string> segments = {"p0", "p1", "p2", "p3", "p4", "p5", "p6", "p7", "p8", "v0", "v+", "v-", "x1.5", "z1.5", "x3", "z3"};
        array<string> types = {"Geom", "View", "Fire"};
        array<string> flags = {"nearest", "all", "all_first"};
        for (int s = 0; s < 16; s++)
        {
            for (int t = 0; t < 3; t++)
            {
                for (int f = 0; f < 3; f++) { m_Header.cell_order.Insert(segments[s] + "/" + types[t] + "/" + flags[f]); }
            }
            int current = s * 9;
            if (s >= 3) { current++; }
            if (s < 9) { m_Header.current_cells.Insert(current); }
        }
    }
    protected void HCAdd(string cls, vector point)
    {
        if (cls == "" || !HCInteriorRules.SaneVector(point, 20000)) { return; }
        string key = cls + ":" + Math.Round(point[0] * 10).ToString();
        key += ":" + Math.Round(point[1] * 10).ToString() + ":" + Math.Round(point[2] * 10).ToString();
        if (m_Seen.Contains(key)) { return; }
        m_Seen.Set(key, true);
        HCRayProbeRow row = new HCRayProbeRow;
        row.building_class = cls; row.position = point;
        m_Rows.Insert(row);
        m_Header.total = m_Rows.Count();
        if (!m_ClassIndex.Contains(cls))
        {
            HCRayProbeClass stats = new HCRayProbeClass;
            stats.building_class = cls;
            for (int i = 0; i < 144; i++) { stats.max_ticks.Insert(0); stats.found.Insert(0); }
            m_ClassIndex.Set(cls, m_Classes.Count()); m_Classes.Insert(stats);
        }
    }
    // One catalog row per granted unit. Furnishing data must be loaded before sampling.
    protected void HCSourceStep()
    {
        if (m_Source == 0)
        {
            array<ref HCInteriorFurnishRow> furnishings = HCInteriorTemplates.FurnishRows();
            if (!furnishings)
            {
                // Never silently produce an incomplete built-in census.
                if (m_Elapsed > 300) { Print("[HC RayProbe] source_failed reason=furnish_rows_unavailable"); m_Done = true; }
                return;
            }
            if (m_SourceRow < furnishings.Count())
            {
                HCInteriorFurnishRow furnished = furnishings[m_SourceRow]; m_SourceRow++;
                if (furnished) { m_Header.furnish_rows++; HCAdd(furnished.BuildingClass, HCInteriorTemplates.AsVector(furnished.Position)); }
                return;
            }
            m_Source = 1; m_SourceRow = 0;
            return;
        }
        if (m_Source == 1)
        {
            if (m_SourceRow < HCShelterCatalog.Count())
            {
                HCShelterEntry shelter = HCShelterCatalog.Get(m_SourceRow);
                if (shelter && m_Site < shelter.SitePool.Count())
                {
                    HCShelterRegionalSite site = shelter.SitePool[m_Site]; m_Site++;
                    if (site) { m_Header.shelter_rows++; HCAdd(site.BuildingClass, HCInteriorTemplates.AsVector(site.Position)); }
                    return;
                }
                // Include the legacy emergency anchor exposed alongside the normal site pool.
                if (shelter && m_Alternate < shelter.AlternatePositions.Count())
                {
                    vector alternate = shelter.AlternatePositions[m_Alternate]; m_Alternate++;
                    string shelterClass = HCShelterCatalog.BUILDING_CLASS;
                    if (shelter.Scene) { shelterClass = shelter.Scene.BuildingClass; }
                    m_Header.shelter_rows++; HCAdd(shelterClass, alternate); return;
                }
                m_SourceRow++; m_Site = 0; m_Alternate = 0; return;
            }
            m_Source = 2; m_SourceRow = 0; return;
        }
        if (m_Source == 2)
        {
            HCHoldouts holdoutOwner = HCHoldouts.Get();
            if (!holdoutOwner)
            {
                m_Header.holdouts = "skipped:owner_not_ready_or_disabled";
                Print("[HC RayProbe] source holdouts skipped reason=owner_not_ready_or_disabled");
                m_Source = 3; m_SourceRow = 0; return;
            }
            m_Header.holdouts = "read_only_snapshot";
            if (m_SourceRow < holdoutOwner.Count())
            {
                HCWorldHoldout holdout = holdoutOwner.Snapshot(m_SourceRow); m_SourceRow++;
                if (holdout) { m_Header.holdout_rows++; HCAdd(holdout.HouseClass, holdout.HousePos); }
                else { Print("[HC RayProbe] source holdouts skipped reason=snapshot_unavailable"); }
                return;
            }
            m_Source = 3; m_SourceRow = 0; return;
        }
        if (m_Input && m_SourceRow < m_Input.rows.Count())
        {
            HCRayProbeInputRow extra = m_Input.rows[m_SourceRow]; m_SourceRow++;
            if (extra && extra.building_class != "" && HCInteriorRules.SaneVector(Vector(extra.x, extra.y, extra.z), 20000))
            {
                m_Header.input_rows++; HCAdd(extra.building_class, Vector(extra.x, extra.y, extra.z));
            }
            else { Print("[HC RayProbe] input skipped reason=invalid_row"); }
            return;
        }
        m_Source = 4;
        m_Input = null;
        if (m_Rows.Count() == 0) { HCWriteBegin(); }
    }
    protected bool HCMatches(Object candidate, HCRayProbeRow row)
    {
        if (!candidate || candidate.GetType() != row.building_class) { return false; }
        if (vector.DistanceSq(row.position, candidate.GetPosition()) > 0.5625) { return false; }
        vector angles = candidate.GetOrientation();
        if (!HCInteriorRules.SaneVector(angles, 360)) { return false; }
        return HCInteriorRules.TiltAcceptable(angles, HCInteriorRules.MAX_HOUSE_TILT_DEGREES);
    }
    protected void HCTruth(HCRayProbeRow row)
    {
        m_Truth = null;
        m_Objects.Clear(); m_Cargos.Clear();
        int started = TickCount(0);
        GetGame().GetObjectsAtPosition3D(row.position, 0.75, m_Objects, m_Cargos);
        row.sphere_ticks += TickCount(started); row.truth_queries++;
        Object matched;
        bool ambiguous;
        for (int i = 0; i < m_Objects.Count(); i++)
        {
            Object candidate = m_Objects[i];
            if (!HCMatches(candidate, row)) { continue; }
            if (matched && matched != candidate) { ambiguous = true; }
            matched = candidate;
        }
        if (m_Header.cold_first > 0 && row.truth_queries == 1)
        {
            m_Objects.Clear(); m_Cargos.Clear();
            int secondStarted = TickCount(0);
            GetGame().GetObjectsAtPosition3D(row.position, 0.75, m_Objects, m_Cargos);
            row.sphere_ticks_second = TickCount(secondStarted);
        }
        row.truth = "0";
        if (ambiguous) { row.truth = "amb"; }
        else if (matched)
        {
            m_Truth = matched; row.truth = "1";
            row.actual_position = matched.GetPosition(); row.orientation = matched.GetOrientation();
            vector clips[2]; vector collision[2];
            matched.ClippingInfo(clips);
            row.clip_min = clips[0]; row.clip_max = clips[1];
            row.collision_box_valid = matched.GetCollisionBox(collision);
            row.collision_min = collision[0]; row.collision_max = collision[1];
            row.bounding_center = matched.GetBoundingCenter();
        }
        m_Objects.Clear(); m_Cargos.Clear();
        row.surface_y.Clear();
        vector p = row.position;
        row.surface_y.Insert(GetGame().SurfaceY(p[0], p[2]));
        row.surface_y.Insert(GetGame().SurfaceY(p[0] - 48, p[2]));
        row.surface_y.Insert(GetGame().SurfaceY(p[0] + 48, p[2]));
        row.surface_y.Insert(GetGame().SurfaceY(p[0], p[2] - 48));
        row.surface_y.Insert(GetGame().SurfaceY(p[0], p[2] + 48));
    }
    protected vector HCFrame(vector localPoint, HCRayProbeRow row)
    {
        float yaw = row.orientation[0] * Math.DEG2RAD;
        float sn = Math.Sin(yaw); float cs = Math.Cos(yaw);
        return row.actual_position + Vector(localPoint[0] * cs + localPoint[2] * sn, localPoint[1], -localPoint[0] * sn + localPoint[2] * cs);
    }
    protected void HCSegment(int segment, HCRayProbeRow row, out vector start, out vector end)
    {
        start = row.position + "0 64 0"; end = row.position + "0 -2 0";
        float offset = 3;
        if (segment == 2) { offset = -3; }
        if (segment == 1 || segment == 2)
        {
            start = row.position + Vector(offset, 64, offset); end = row.position + Vector(offset, -2, offset);
        }
        if (segment >= 3 && segment < 9)
        {
            float height = 3;
            if (segment == 5 || segment == 6) { height = 6; }
            if (segment == 7 || segment == 8) { height = 1.5; }
            if (segment % 2 == 1) { start = row.position + Vector(-48, height, 0); end = row.position + Vector(48, height, 0); }
            else { start = row.position + Vector(0, height, -48); end = row.position + Vector(0, height, 48); }
        }
        if (segment < 9) { return; }
        float hx = (row.clip_max[0] - row.clip_min[0]) * 0.5;
        float hz = (row.clip_max[2] - row.clip_min[2]) * 0.5;
        offset = 0;
        if (segment == 10) { offset = 0.5 * Math.Min(hx, hz); }
        if (segment == 11) { offset = -0.5 * Math.Min(hx, hz); }
        start = HCFrame(Vector(offset, row.clip_max[1] + 1, offset), row);
        end = HCFrame(Vector(offset, row.clip_min[1] - 0.5, offset), row);
        if (segment >= 12)
        {
            float shortHeight = 1.5;
            if (segment >= 14) { shortHeight = 3; }
            if (segment % 2 == 0) { start = HCFrame(Vector(-hx - 1, shortHeight, 0), row); end = HCFrame(Vector(hx + 1, shortHeight, 0), row); }
            else { start = HCFrame(Vector(0, shortHeight, -hz - 1), row); end = HCFrame(Vector(0, shortHeight, hz + 1), row); }
        }
    }
    protected void HCProbeStep()
    {
        HCRayProbeRow row = m_Rows[m_Header.done];
        if (m_Cell < 0)
        {
            m_Class = m_ClassIndex.Get(row.building_class);
            if (m_Header.cold_first > 0 && m_ColdCell < 9) { HCColdCast(row); return; }
            HCTruth(row); m_Cell = 0; return;
        }
        if (row.truth == "1" && !HCMatches(m_Truth, row))
        {
            if (row.truth_queries < 2)
            {
                // Restart all cells so refreshed truth never mixes object generations.
                row.matrix = ""; row.hit_counts.Clear(); row.ticks.Clear(); row.occluders.Clear();
                HCTruth(row); m_Cell = 0;
                if (row.truth != "1") { row.stale = true; HCComplete(row); }
                return;
            }
            row.stale = true; HCComplete(row); return;
        }
        int segment = m_Cell / 9;
        if (segment >= 9 && row.truth != "1") { HCComplete(row); return; }
        vector start; vector end;
        HCSegment(segment, row, start, end);
        RaycastRVParams ray = new RaycastRVParams(start, end);
        int typeIndex = (m_Cell % 9) / 3;
        ray.type = ObjIntersectGeom;
        if (typeIndex == 1) { ray.type = ObjIntersectView; }
        if (typeIndex == 2) { ray.type = ObjIntersectFire; }
        int flagIndex = m_Cell % 3;
        if (flagIndex == 1) { ray.flags = CollisionFlags.ALLOBJECTS; }
        if (flagIndex == 2) { ray.flags = CollisionFlags.ALLOBJECTS | CollisionFlags.FIRSTCONTACT; }
        m_Hits.Clear();
        int started = TickCount(0);
        bool contact = DayZPhysics.RaycastRVProxy(ray, m_Hits);
        int ticks = TickCount(started);
        row.ticks.Insert(ticks); row.hit_counts.Insert(m_Hits.Count());
        bool trueHit;
        int stop = Math.Min(32, m_Hits.Count());
        float nearestDistance = float.MAX;
        RaycastRVResult nearest;
        for (int i = 0; i < stop; i++)
        {
            RaycastRVResult hit = m_Hits[i];
            if (!hit) { continue; }
            if (m_Truth && (hit.obj == m_Truth || hit.parent == m_Truth)) { trueHit = true; }
            float distance = vector.DistanceSq(start, hit.pos);
            if (distance < nearestDistance) { nearestDistance = distance; nearest = hit; }
        }
        string code = "-";
        if (contact || m_Hits.Count() > 0) { code = "o"; }
        if (trueHit) { code = "H"; }
        row.matrix += code;
        if (segment < 9 && stop > 0) { HCContact(row, m_Hits[0], nearest); }
        m_Hits.Clear(); m_Cell++;
        if (m_Cell >= 144) { HCComplete(row); }
    }
    // One production cell per budget unit (p0-p2 default flags, p3-p8 ALLOBJECTS, Geom),
    // matched like HCRayBuilding: hit object, else its parent.
    protected void HCColdCast(HCRayProbeRow row)
    {
        vector coldStart; vector coldEnd;
        HCSegment(m_ColdCell, row, coldStart, coldEnd);
        RaycastRVParams coldRay = new RaycastRVParams(coldStart, coldEnd);
        coldRay.type = ObjIntersectGeom;
        if (m_ColdCell >= 3) { coldRay.flags = CollisionFlags.ALLOBJECTS; }
        m_Hits.Clear();
        int coldStarted = TickCount(0);
        bool coldContact = DayZPhysics.RaycastRVProxy(coldRay, m_Hits);
        row.cold_ticks.Insert(TickCount(coldStarted)); row.cold_hits.Insert(m_Hits.Count());
        string coldCode = "-";
        if (coldContact || m_Hits.Count() > 0) { coldCode = "o"; }
        int coldStop = Math.Min(32, m_Hits.Count());
        for (int c = 0; c < coldStop; c++)
        {
            RaycastRVResult coldHit = m_Hits[c];
            if (!coldHit) { continue; }
            if (HCMatches(coldHit.obj, row) || HCMatches(coldHit.parent, row)) { coldCode = "H"; }
        }
        row.cold += coldCode;
        m_Hits.Clear(); m_ColdCell++;
    }
    protected void HCContact(HCRayProbeRow row, RaycastRVResult first, RaycastRVResult nearest)
    {
        HCRayProbeContact info = new HCRayProbeContact;
        info.cell = m_Cell;
        if (first)
        {
            if (first.obj) { info.object_type = first.obj.GetType(); }
            if (first.parent) { info.parent_type = first.parent.GetType(); }
            info.height = first.pos[1] - row.position[1];
        }
        if (nearest)
        {
            if (nearest.obj) { info.nearest_type = nearest.obj.GetType(); }
            if (nearest.parent) { info.nearest_parent = nearest.parent.GetType(); }
            info.nearest_height = nearest.pos[1] - row.position[1];
        }
        row.occluders.Insert(info);
    }
    protected void HCComplete(HCRayProbeRow row)
    {
        HCRayProbeClass stats = m_Classes[m_Class];
        bool currentHit; bool anyHit;
        while (row.matrix.Length() < 144) { row.matrix += "~"; row.hit_counts.Insert(-1); row.ticks.Insert(-1); }
        for (int i = 0; i < 144; i++)
        {
            if (row.ticks[i] > stats.max_ticks[i]) { stats.max_ticks[i] = row.ticks[i]; }
            if (row.matrix.Substring(i, 1) == "H")
            {
                stats.found[i] = stats.found[i] + 1; anyHit = true;
                int expected = 0;
                if (i >= 27) { expected = 1; }
                if (i < 81 && i % 9 == expected) { currentHit = true; }
            }
        }
        stats.rows++;
        if (!currentHit) { stats.current_misses++; }
        if (!currentHit && anyHit) { stats.rescued++; }
        if (row.truth == "1" && !row.stale) { m_Header.truth_found++; }
        if (row.truth == "amb") { m_Header.ambiguous++; }
        m_Header.done++; m_Cell = -1; m_ColdCell = 0; m_Truth = null;
        if (m_Header.done % 100 == 0 || m_Header.done == m_Rows.Count()) { HCWriteBegin(); }
    }
    protected void HCWriteBegin()
    {
        m_Header.ticks_per_ms = HCWorkBudget.HCTicksPerMs();
        m_WriteStage = 1; m_WriteRow = 0; m_Text = ""; m_TextAt = 0;
        m_File = OpenFile(PART, FileMode.WRITE);
        if (!m_File) { HCWriteFailed(); }
    }
    protected void HCWriteFailed()
    {
        if (m_File) { CloseFile(m_File); m_File = null; }
        m_WriteStage = 0; m_Text = "";
        Print("[HC RayProbe] write_failed");
    }
    // Staged whole-file snapshots; <=4 KiB per native write (engine FPrint cap).
    // Rows/counters cannot mutate while the snapshot is being written.
    protected void HCWriteStep()
    {
        string error;
        if (m_TextAt < m_Text.Length())
        {
            int count = Math.Min(4096, m_Text.Length() - m_TextAt);
            FPrint(m_File, m_Text.Substring(m_TextAt, count)); m_TextAt += count; return;
        }
        m_Text = ""; m_TextAt = 0;
        if (m_WriteStage == 1)
        {
            if (!JsonFileLoader<HCRayProbeHeader>.MakeData(m_Header, m_Text, error, false)) { HCWriteFailed(); return; }
            m_Text = "{\"header\":" + m_Text + ",\"rows\":["; m_WriteStage = 2; return;
        }
        if (m_WriteStage == 2)
        {
            if (m_WriteRow < m_Header.done)
            {
                if (!JsonFileLoader<HCRayProbeRow>.MakeData(m_Rows[m_WriteRow], m_Text, error, false)) { HCWriteFailed(); return; }
                if (m_WriteRow > 0) { m_Text = "," + m_Text; }
                m_WriteRow++; return;
            }
            m_Text = "],\"classes\":["; m_WriteRow = 0; m_WriteStage = 3; return;
        }
        if (m_WriteStage == 3)
        {
            if (m_WriteRow < m_Classes.Count())
            {
                if (!JsonFileLoader<HCRayProbeClass>.MakeData(m_Classes[m_WriteRow], m_Text, error, false)) { HCWriteFailed(); return; }
                if (m_WriteRow > 0) { m_Text = "," + m_Text; }
                m_WriteRow++; return;
            }
            m_Text = "]}"; m_WriteStage = 4; return;
        }
        CloseFile(m_File); m_File = null; m_WriteStage = 0;
        // CopyFile is the same publication primitive as SiteSurvey (not atomic rename).
        if (!CopyFile(PART, RESULT)) { HCWriteFailed(); }
    }
    // One summary cell per budget unit, keeping every RPT line under the Print cap.
    protected void HCSummaryStep()
    {
        if (m_SummaryClass >= m_Classes.Count()) { m_Done = true; return; }
        HCRayProbeClass stats = m_Classes[m_SummaryClass];
        if (m_SummaryCell < 0)
        {
            Print("[HC RayProbe] summary class=" + stats.building_class + " rows=" + stats.rows.ToString() + " current_misses=" + stats.current_misses.ToString() + " rescued=" + stats.rescued.ToString());
        }
        else
        {
            Print("[HC RayProbe] summary class=" + stats.building_class + " cell=" + m_Header.cell_order[m_SummaryCell] + " found=" + stats.found[m_SummaryCell].ToString() + " max_ticks=" + stats.max_ticks[m_SummaryCell].ToString());
        }
        m_SummaryCell++;
        if (m_SummaryCell >= 144) { m_SummaryCell = -1; m_SummaryClass++; }
    }
}
modded class HCModuleRegistry
{
    override void RegisterModules()
    {
        super.RegisterModules();
        if (HCRayProbeGate.HCArmed()) { Register(new HCInteriorRayProbeModule); }
    }
}
