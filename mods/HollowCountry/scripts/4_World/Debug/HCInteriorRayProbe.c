// Diag-only, read-only v18 matrix. No registration/allocation/output when unarmed.
// Native citations: scripts-1.30.164423 (relative to native-scripts snapshot):
// 3_Game/Entities/Object.c:103 GetBoundingCenter, :287 GetPosition, :305 GetOrientation,
// :358 ClippingInfo (model-space min/max), :370 GetCollisionBox, :467 GetType.
// 3_Game/Global/Game.c:930 GetObjectsAtPosition3D, :1120 IsServer, :1176 SurfaceY.
// 3_Game/Global/DayZPhysics.c:49-92 params/defaults/types, :98-116 result, :208 RaycastRVProxy.
// 1_Core/proto/EnDebug.c:140-149 CollisionFlags (enum values, NOT documented bit masks;
// ALLOBJECTS|FIRSTCONTACT is deliberately experimental, recorded alongside ALLOBJECTS).
// 1_Core/proto/EnSystem.c:106 TickCount, :397 FileExist,
// :417 OpenFile, :443 CloseFile, :462 FPrint, :525 MakeDirectory, :531 CopyFile.
// 3_Game/tools/JsonFileLoader.c:69 LoadData, :85 MakeData.
// 1_Core/proto/EnDebug.c:96 Print; EnString.c:113 Substring, :156 Replace, :199 Length, :319 TrimInPlace.
// 1_Core/proto/EnScript.c:380 Count, :394 Find, :407 Insert, :385 Clear;
// EnScript.c:866 map.Get, :902 Set, :917 Contains; EnConvert.c:30/115 int/float.ToString, :210 vector.DistanceSq.
// EnMath.c:331 Sin, :343 Cos, :413 Round, :540 Clamp, :553 Min, :566 Max.
// Additional cell APIs, scripts-1.30.164423:
// 3_Game/Global/Game.c:914 GetTickTime (seconds), :923 GetObjectsAtPosition,
// :945 GetPlayers, :1333 IsBoxColliding, :1366 IsBoxCollidingGeometry, :1535 GetTime (ms).
// 3_Game/Global/DayZPhysics.c:6 BUILDING layer, :56 radius, :211 RayCastBullet.
// 1_Core/proto/EnString.c:286 Contains; EnMath.c:225 AbsFloat; EnConvert.c:169 vector.Length.
// Cells run B,E,F,A,C before the legacy matrix, one measured native per frame.
// Cold/touched_before means this probe has not called at that catalog row; other
// modules, neighboring queries, and engine streaming can still warm its geometry.
// P-C pauses all probe geometry work between intervals; D clocks are seconds.
// cells.samples: cell/row/phase join paired calls; ticks=-1 denotes a skipped
// sample (reason), hit is the production class/position/tilt match, contact is
// the raw ray/box return. E uses InspectProp's r=0.75/null-cargos at row origin.
// Legacy matrix runs only after the experiments, including all C intervals.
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
    string cells;
    int pa_offset;
}
// Deliberately separate DTOs: legacy header/rows/classes retain their JSON shape.
class HCRayProbeSample
{
    string cell;
    string variant;
    string assignment;
    int phase;
    int row = -1;
    string building_class;
    string matched_class;
    vector position;
    bool touched_before;
    int ticks = -1;
    int ticks_per_ms = 10000;
    bool host_clock;
    float host_before;
    float host_after;
    bool contact;
    bool hit;
    int hit_count;
    float surface_y;
    string reason;
    int anchor_row = -1;
    float ring_m;
    float distance_m;
    int interval_ms;
    int time_ms;
    int since_touch_ms;
}
class HCRayProbeCells
{
    string selected;
    int pa_offset;
    string order = "B,E,F,A,C";
    string cold_scope = "probe_row_only_not_engine_residency";
    ref array<ref HCRayProbeSample> samples = new array<ref HCRayProbeSample>;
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
        return FileExist("$profile:HollowCountry/rayprobe/arm.flag");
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

    protected string m_Selected;
    protected int m_PAOffset;
    protected ref HCRayProbeCells m_CellResults;
    protected ref map<int, bool> m_Touched;
    protected ref map<string, int> m_CellCounts;
    protected ref array<int> m_PersistentRows;
    protected ref map<int, int> m_FirstTouch;
    protected ref array<Man> m_Players;
    protected ref array<Object> m_Excluded;
    protected int m_Experiment;
    protected int m_ExperimentRow;
    protected int m_ExperimentPhase;
    protected int m_Target = -1;
    protected int m_Anchor = -1;
    protected int m_Ring;
    protected float m_RingError;
    protected float m_RingDistance;
    protected int m_RayWarmRows;
    protected int m_CheaperRows;
    protected bool m_PersistenceSeeded;
    protected int m_PlayerCursor;
    protected int m_Interval;
    protected int m_NextWake;
    protected int m_LegacyTruthPhase;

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
        if (m_NextWake > 0)
        {
            if (GetGame().GetTime() < m_NextWake) { return; }
            m_NextWake = 0;
        }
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
            else if (m_Selected != "" && m_Experiment < 5)
            {
                HCExperimentStep(); return;
            }
            else if (m_Header.done < m_Rows.Count()) { HCProbeStep(); }
            else { HCSummaryStep(); }
            // Legacy cold/truth/matrix work is also limited to one step per frame
            // in cells mode; the no-cells path retains its original scheduling.
            if (m_Selected != "" && m_Source >= 4) { return; }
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
            m_Selected = m_Input.cells; m_PAOffset = m_Input.pa_offset % 11;
            if (m_Selected != "")
            {
                m_CellResults = new HCRayProbeCells;
                m_CellResults.selected = m_Selected; m_CellResults.pa_offset = m_Input.pa_offset;
                m_Touched = new map<int, bool>; m_CellCounts = new map<string, int>;
                m_PersistentRows = new array<int>; m_FirstTouch = new map<int, int>;
                m_Players = new array<Man>; m_Excluded = new array<Object>;
            }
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
    protected bool HCHasCell(string letter)
    {
        return m_Selected.Contains(letter);
    }
    protected void HCCellDone(string letter)
    {
        if (!HCHasCell(letter)) { return; }
        int samples = m_CellCounts.Get(letter);
        Print("[HC RayProbe] cell=" + letter + " done samples=" + samples.ToString());
    }
    protected void HCAdvanceExperiment(string letter)
    {
        HCCellDone(letter);
        if (HCHasCell(letter)) { HCWriteBegin(); }
        m_Experiment++; m_ExperimentRow = 0; m_ExperimentPhase = 0; m_Target = -1;
    }
    protected HCRayProbeSample HCSample(string letter, string variant, int rowIndex)
    {
        HCRayProbeSample sample = new HCRayProbeSample;
        sample.cell = letter; sample.variant = variant; sample.row = rowIndex;
        if (rowIndex >= 0)
        {
            sample.building_class = m_Rows[rowIndex].building_class;
            sample.position = m_Rows[rowIndex].position;
            sample.touched_before = m_Touched.Contains(rowIndex);
        }
        m_CellResults.samples.Insert(sample);
        return sample;
    }
    // Only this method executes experiment natives. Every branch brackets ONE call;
    // output inspection and row bookkeeping happen after both clocks have stopped.
    protected void HCMeasure(string letter, string variant, int rowIndex)
    {
        HCRayProbeSample sample = HCSample(letter, variant, rowIndex);
        HCRayProbeRow row = m_Rows[rowIndex];
        vector start; vector end;
        int segment;
        if (variant == "p4") { segment = 4; }
        HCSegment(segment, row, start, end);
        RaycastRVParams ray = new RaycastRVParams(start, end);
        ray.type = ObjIntersectGeom;
        if (segment == 4) { ray.flags = CollisionFlags.ALLOBJECTS; }
        if (variant == "p0_r0.1") { ray.radius = 0.1; }
        if (variant == "p0_r0.5") { ray.radius = 0.5; }
        m_Objects.Clear(); m_Cargos.Clear(); m_Hits.Clear();
        CGame game = GetGame();
        bool dualClock = HCHasCell("D");
        int started;
        bool contact;
        Object bulletObject;
        vector bulletPosition; vector bulletNormal;
        float bulletFraction;
        float surface;
        if (variant == "sphere_0.75")
        {
            if (dualClock) { sample.host_before = game.GetTickTime(); }
            started = TickCount(0);
            game.GetObjectsAtPosition3D(row.position, 0.75, m_Objects, m_Cargos);
            sample.ticks = TickCount(started);
            if (dualClock) { sample.host_after = game.GetTickTime(); }
        }
        else if (variant == "sphere_0.05")
        {
            if (dualClock) { sample.host_before = game.GetTickTime(); }
            started = TickCount(0);
            game.GetObjectsAtPosition3D(row.position, 0.05, m_Objects, m_Cargos);
            sample.ticks = TickCount(started);
            if (dualClock) { sample.host_after = game.GetTickTime(); }
        }
        else if (variant == "sphere_3")
        {
            if (dualClock) { sample.host_before = game.GetTickTime(); }
            started = TickCount(0);
            game.GetObjectsAtPosition3D(row.position, 3, m_Objects, m_Cargos);
            sample.ticks = TickCount(started);
            if (dualClock) { sample.host_after = game.GetTickTime(); }
        }
        else if (variant == "circle_0.05")
        {
            if (dualClock) { sample.host_before = game.GetTickTime(); }
            started = TickCount(0);
            game.GetObjectsAtPosition(row.position, 0.05, m_Objects, m_Cargos);
            sample.ticks = TickCount(started);
            if (dualClock) { sample.host_after = game.GetTickTime(); }
        }
        else if (variant == "circle_0.531")
        {
            if (dualClock) { sample.host_before = game.GetTickTime(); }
            started = TickCount(0);
            game.GetObjectsAtPosition(row.position, 0.531, m_Objects, m_Cargos);
            sample.ticks = TickCount(started);
            if (dualClock) { sample.host_after = game.GetTickTime(); }
        }
        else if (variant == "box_geom_0.1")
        {
            if (dualClock) { sample.host_before = game.GetTickTime(); }
            started = TickCount(0);
            contact = game.IsBoxCollidingGeometry(row.position, "0 0 0", "0.1 0.1 0.1", ObjIntersectGeom, ObjIntersectNone, m_Excluded, m_Objects, CollisionFlags.ONLYSTATIC);
            sample.ticks = TickCount(started);
            if (dualClock) { sample.host_after = game.GetTickTime(); }
        }
        else if (variant == "box_0.1")
        {
            if (dualClock) { sample.host_before = game.GetTickTime(); }
            started = TickCount(0);
            contact = game.IsBoxColliding(row.position, "0 0 0", "0.1 0.1 0.1", m_Excluded, m_Objects);
            sample.ticks = TickCount(started);
            if (dualClock) { sample.host_after = game.GetTickTime(); }
        }
        else if (variant == "bullet_BUILDING")
        {
            if (dualClock) { sample.host_before = game.GetTickTime(); }
            started = TickCount(0);
            contact = DayZPhysics.RayCastBullet(start, end, PhxInteractionLayers.BUILDING, null, bulletObject, bulletPosition, bulletNormal, bulletFraction);
            sample.ticks = TickCount(started);
            if (dualClock) { sample.host_after = game.GetTickTime(); }
        }
        else if (variant == "SurfaceY")
        {
            if (dualClock) { sample.host_before = game.GetTickTime(); }
            started = TickCount(0);
            surface = game.SurfaceY(row.position[0], row.position[2]);
            sample.ticks = TickCount(started);
            if (dualClock) { sample.host_after = game.GetTickTime(); }
        }
        else if (variant == "inspect_0.75_no_cargos")
        {
            if (dualClock) { sample.host_before = game.GetTickTime(); }
            started = TickCount(0);
            game.GetObjectsAtPosition3D(row.position, 0.75, m_Objects, null);
            sample.ticks = TickCount(started);
            if (dualClock) { sample.host_after = game.GetTickTime(); }
        }
        else
        {
            if (dualClock) { sample.host_before = game.GetTickTime(); }
            started = TickCount(0);
            contact = DayZPhysics.RaycastRVProxy(ray, m_Hits);
            sample.ticks = TickCount(started);
            if (dualClock) { sample.host_after = game.GetTickTime(); }
        }
        sample.host_clock = dualClock;
        sample.contact = contact;
        sample.hit_count = m_Hits.Count() + m_Objects.Count();
        if (HCMatches(bulletObject, row)) { sample.hit = true; }
        int stop = Math.Min(32, m_Hits.Count());
        for (int h = 0; h < stop; h++)
        {
            RaycastRVResult result = m_Hits[h];
            if (result && (HCMatches(result.obj, row) || HCMatches(result.parent, row))) { sample.hit = true; }
        }
        int objectStop = Math.Min(32, m_Objects.Count());
        for (int o = 0; o < objectStop; o++)
        {
            if (HCMatches(m_Objects[o], row)) { sample.hit = true; }
        }
        sample.surface_y = surface;
        sample.ticks_per_ms = 10000;
        m_Touched.Set(rowIndex, true);
        int measuredAt = game.GetTime();
        sample.time_ms = measuredAt;
        if (m_FirstTouch.Contains(rowIndex))
        {
            sample.since_touch_ms = measuredAt - m_FirstTouch.Get(rowIndex);
        }
        // The first sphere touch is the persistence epoch; later calls never reset it.
        if (variant == "sphere_0.75" && HCHasCell("C") && m_PersistentRows.Count() < 8 && !m_FirstTouch.Contains(rowIndex))
        {
            m_PersistentRows.Insert(rowIndex); m_FirstTouch.Set(rowIndex, measuredAt);
        }
        m_CellCounts.Set(letter, m_CellCounts.Get(letter) + 1);
        if (dualClock) { m_CellCounts.Set("D", m_CellCounts.Get("D") + 1); }
        m_Objects.Clear(); m_Cargos.Clear(); m_Hits.Clear();
    }
    // Planning examines one candidate per unit; execution returns to OnTick after
    // each unit, so even units_per_tick=256 cannot place two measured calls in a frame.
    // B,E,F reserve cold rows first; A rotates over ALL remaining untouched rows.
    protected void HCExperimentStep()
    {
        if (m_Experiment == 0) { HCRadiusStep(); return; }
        if (m_Experiment == 1) { HCInspectStep(); return; }
        if (m_Experiment == 2) { HCRayWarmStep(); return; }
        if (m_Experiment == 3) { HCCheaperStep(); return; }
        if (m_Experiment == 4) { HCPersistenceStep(); return; }
    }
    protected void HCRadiusStep()
    {
        if (!HCHasCell("B")) { HCAdvanceExperiment("B"); return; }
        if (m_Anchor < 0)
        {
            if (m_Rows.Count() == 0) { HCAdvanceExperiment("B"); return; }
            m_Anchor = 0; HCMeasure("B", "sphere_0.75", m_Anchor); return;
        }
        if (m_Ring >= 5) { HCAdvanceExperiment("B"); return; }
        array<float> rings = {25, 50, 100, 200, 400};
        float ring = rings[m_Ring];
        if (m_ExperimentRow < m_Rows.Count())
        {
            int index = m_ExperimentRow; m_ExperimentRow++;
            if (m_Touched.Contains(index)) { return; }
            vector offset = m_Rows[index].position - m_Rows[m_Anchor].position;
            offset[1] = 0;
            float distance = offset.Length();
            float error = Math.AbsFloat(distance - ring);
            if (error <= ring * 0.2 && (m_Target < 0 || error < m_RingError))
            {
                m_Target = index; m_RingError = error; m_RingDistance = distance;
            }
            return;
        }
        HCRayProbeSample sample;
        if (m_Target >= 0)
        {
            HCMeasure("B", "p0", m_Target);
            sample = m_CellResults.samples[m_CellResults.samples.Count() - 1];
            sample.distance_m = m_RingDistance;
        }
        else
        {
            sample = HCSample("B", "p0", -1); sample.reason = "ring_missing";
        }
        sample.ring_m = ring; sample.anchor_row = m_Anchor;
        m_Ring++; m_ExperimentRow = 0; m_Target = -1;
    }
    protected string HCInspectMatch(string buildingClass)
    {
        if (buildingClass.Contains("Office2")) { return "Office2"; }
        if (buildingClass.Contains("Mil_AircraftShelter")) { return "Mil_AircraftShelter"; }
        if (buildingClass.Contains("Tenement")) { return "Tenement"; }
        return "";
    }
    protected void HCInspectStep()
    {
        if (!HCHasCell("E")) { HCAdvanceExperiment("E"); return; }
        if (m_Target < 0)
        {
            if (m_ExperimentRow >= m_Rows.Count()) { HCAdvanceExperiment("E"); return; }
            int index = m_ExperimentRow; m_ExperimentRow++;
            if (!m_Touched.Contains(index) && HCInspectMatch(m_Rows[index].building_class) != "") { m_Target = index; }
            return;
        }
        string variant = "sphere_0.75";
        if (m_ExperimentPhase == 1) { variant = "inspect_0.75_no_cargos"; }
        // HCInteriorModule.c InspectProp uses r=0.75 with null proxy cargo output.
        // This is the native-cost control at the catalog origin, not a furnished slot.
        HCMeasure("E", variant, m_Target);
        HCRayProbeSample sample = m_CellResults.samples[m_CellResults.samples.Count() - 1];
        sample.matched_class = HCInspectMatch(m_Rows[m_Target].building_class);
        m_ExperimentPhase++;
        if (m_ExperimentPhase == 2) { m_Target = -1; m_ExperimentPhase = 0; }
    }
    protected void HCRayWarmStep()
    {
        if (!HCHasCell("F") || m_RayWarmRows >= 8 || (m_Target < 0 && m_ExperimentRow >= m_Rows.Count()))
        {
            HCAdvanceExperiment("F"); return;
        }
        if (m_Target < 0)
        {
            int index = m_ExperimentRow; m_ExperimentRow++;
            if (!m_Touched.Contains(index)) { m_Target = index; }
            return;
        }
        string variant = "p0";
        if (m_ExperimentPhase == 0 && m_RayWarmRows % 2 == 1) { variant = "p4"; }
        HCMeasure("F", variant, m_Target);
        HCRayProbeSample sample = m_CellResults.samples[m_CellResults.samples.Count() - 1];
        sample.phase = m_ExperimentPhase;
        m_ExperimentPhase++;
        if (m_ExperimentPhase == 2) { m_RayWarmRows++; m_ExperimentPhase = 0; m_Target = -1; }
    }
    protected void HCCheaperStep()
    {
        if (!HCHasCell("A")) { HCAdvanceExperiment("A"); return; }
        if (m_Target < 0)
        {
            if (m_ExperimentRow >= m_Rows.Count()) { HCAdvanceExperiment("A"); return; }
            int index = m_ExperimentRow; m_ExperimentRow++;
            if (!m_Touched.Contains(index)) { m_Target = index; }
            return;
        }
        array<string> variants = {"sphere_0.75", "sphere_0.05", "sphere_3", "circle_0.05", "circle_0.531", "box_geom_0.1", "box_0.1", "p0_r0.1", "p0_r0.5", "bullet_BUILDING", "SurfaceY"};
        int assignment = (m_CheaperRows + m_PAOffset) % 11;
        if (assignment < 0) { assignment += 11; }
        string variant = variants[assignment];
        if (m_ExperimentPhase == 1) { variant = "p0"; }
        if (m_ExperimentPhase == 2) { variant = "sphere_0.75"; }
        HCMeasure("A", variant, m_Target);
        HCRayProbeSample sample = m_CellResults.samples[m_CellResults.samples.Count() - 1];
        sample.phase = m_ExperimentPhase; sample.assignment = variants[assignment];
        m_ExperimentPhase++;
        if (m_ExperimentPhase == 3) { m_CheaperRows++; m_ExperimentPhase = 0; m_Target = -1; }
    }
    protected void HCPersistenceStep()
    {
        if (!HCHasCell("C")) { HCFinishExperiments(); return; }
        // C alone still needs initial sphere touches. Never borrow legacy matrix work:
        // running that matrix between intervals would refresh the geometry under test.
        if (!m_PersistenceSeeded)
        {
            if (m_PersistentRows.Count() < 8 && m_ExperimentRow < m_Rows.Count())
            {
                int index = m_ExperimentRow; m_ExperimentRow++;
                if (!m_Touched.Contains(index)) { HCMeasure("C", "sphere_0.75", index); }
                return;
            }
            m_PersistenceSeeded = true; m_ExperimentRow = 0;
        }
        if (m_Interval >= 3 || m_PersistentRows.Count() == 0)
        {
            HCCellDone("C"); HCFinishExperiments(); return;
        }
        array<int> delays = {300000, 900000, 1800000};
        int rowIndex = m_PersistentRows[m_ExperimentRow];
        int due = m_FirstTouch.Get(rowIndex) + delays[m_Interval];
        if (GetGame().GetTime() < due) { m_NextWake = due; return; }
        if (m_ExperimentPhase == 0)
        {
            m_Players.Clear(); GetGame().GetPlayers(m_Players);
            m_PlayerCursor = 0; m_ExperimentPhase = 1; return;
        }
        if (m_ExperimentPhase == 1)
        {
            if (m_PlayerCursor < m_Players.Count())
            {
                Man player = m_Players[m_PlayerCursor]; m_PlayerCursor++;
                if (player && vector.DistanceSq(player.GetPosition(), m_Rows[rowIndex].position) <= 90000)
                {
                    HCRayProbeSample skipped = HCSample("C", "p0+sphere_0.75", rowIndex);
                    skipped.reason = "skipped_player_near"; skipped.interval_ms = delays[m_Interval];
                    HCPersistenceNext();
                }
                return;
            }
            m_ExperimentPhase = 2; return;
        }
        string variant = "p0";
        if (m_ExperimentPhase == 3) { variant = "sphere_0.75"; }
        HCMeasure("C", variant, rowIndex);
        HCRayProbeSample sample = m_CellResults.samples[m_CellResults.samples.Count() - 1];
        sample.interval_ms = delays[m_Interval];
        if (m_ExperimentPhase == 3) { HCPersistenceNext(); }
        else { m_ExperimentPhase = 3; }
    }
    protected void HCPersistenceNext()
    {
        m_ExperimentPhase = 0; m_ExperimentRow++; m_Players.Clear();
        if (m_ExperimentRow >= m_PersistentRows.Count())
        {
            m_ExperimentRow = 0; m_Interval++; HCWriteBegin();
        }
    }
    protected void HCFinishExperiments()
    {
        m_Experiment = 5; HCCellDone("D"); HCWriteBegin();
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
        if (m_Selected == "" && m_Header.cold_first > 0 && row.truth_queries == 1)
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
            if (m_Selected != "" && m_LegacyTruthPhase == 1)
            {
                m_Objects.Clear(); m_Cargos.Clear();
                int secondStarted = TickCount(0);
                GetGame().GetObjectsAtPosition3D(row.position, 0.75, m_Objects, m_Cargos);
                row.sphere_ticks_second = TickCount(secondStarted);
                m_Objects.Clear(); m_Cargos.Clear(); m_LegacyTruthPhase = 0; m_Cell = 0; return;
            }
            HCTruth(row);
            if (m_Selected != "" && m_Header.cold_first > 0) { m_LegacyTruthPhase = 1; }
            else { m_Cell = 0; }
            return;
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
            if (m_Selected != "")
            {
                m_Text = "],\"cells\":{\"selected\":\"" + m_Selected + "\",\"pa_offset\":";
                m_Text += m_CellResults.pa_offset.ToString() + ",\"order\":\"B,E,F,A,C\",\"cold_scope\":\"probe_row_only_not_engine_residency\",\"samples\":[";
                m_WriteRow = 0; m_WriteStage = 5; return;
            }
            m_Text = "]}"; m_WriteStage = 4; return;
        }
        if (m_WriteStage == 5)
        {
            if (m_WriteRow < m_CellResults.samples.Count())
            {
                if (!JsonFileLoader<HCRayProbeSample>.MakeData(m_CellResults.samples[m_WriteRow], m_Text, error, false)) { HCWriteFailed(); return; }
                if (m_WriteRow > 0) { m_Text = "," + m_Text; }
                m_WriteRow++; return;
            }
            m_Text = "]}}"; m_WriteStage = 4; return;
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
            Print("[HC RayProbe] summary class=" + stats.building_class + " rows=" + stats.rows.ToString() + " current_misses=" + stats.current_misses.ToString() + " rescued=" + stats.rescued.ToString() + " cells=" + m_Selected);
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
