// Native 1.30.164289 evidence (source availability, runtime still pending):
// DayZAnimal.c:193/664 GetAIAgent/GetInputController, :175/722 command hook;
// AI/AIAgent.c:7 GetGroup; AIGroup.c:14 only GetBehaviour (no animal goal);
// AIGroupBehaviour.c:27 SetWaypoints applies ONLY to infected packs.
// DayZCreatureAIInputController.c:3/9/27 speed/heading/behaviour slot;
// DayZAnimalInputController.c:2-45 native calm/graze/drink/walk enums, :54
// OverrideBehaviourAction. We lease native locomotion inputs, never positions.
// AIWorld.c:98/110/122 path, raycast and sample; Global/World.c:28/116 date/AI;
// Game.c:1176/1180/1196/1197 surface height/type/sea/pond, :449/578/594/611
// config Names reads. EnConvert.c:153/210/353 Normalize/DistanceSq/angles.
// CentralEconomy.c:227-746 has no runtime territory-weight setter: CE respawn
// weighting is untouched. Infected drift below reuses the existing pack owner.
// Owned by the home: removing a home also drops its partial terrain sample.
class HCEcologyHerdSurvey
{
    vector Anchor;
    vector Point;
    int Phase;
    int Sample;
    int Stage;
    bool Shore;
}

class HCEcologyHerdHome
{
    AIGroup Group;
    vector Anchor;
    vector Food;
    vector Water;
    bool HasFood;
    bool HasWater;
    int Survey;
    int SurveyPhase = -1;
    ref HCEcologyHerdSurvey Cursor;
    float SurveyTick = -1;
    int Phase = -1;
    int LastSeen;
}

class HCEcologyCycle
{
    protected static ref HCEcologyCycle s_Active;
    protected ref HCEcologyCycleSettings m_Settings;
    protected ref HCEcologyCycleState m_State;
    protected ref HCEcologyCycleSaveJob m_Save;
    protected ref array<ref HCEcologyHerdHome> m_Herds = new array<ref HCEcologyHerdHome>;
    protected ref array<AnimalBase> m_Movers = new array<AnimalBase>;
    protected ref array<vector> m_Towns = new array<vector>;
    protected ref PGFilter m_Filter;
    protected ref HCWorkBudget m_Work = new HCWorkBudget;
    protected int m_ActorCursor;
    protected int m_NameCursor;
    protected int m_NameCount;
    protected int m_ReportUtc;
    protected int m_LastUtc;
    protected int m_TownPhase;
    protected int m_InfectedRequests;
    protected int m_InfectedAccepted;
    protected int m_PathTick = -1;
    protected string m_Names;
    protected bool m_Fault;
    protected bool m_SaveFailureReported;
    // One retained animal request; each admitted tick performs one native query.
    protected AnimalBase m_PathAnimal;
    protected vector m_PathGoal;
    protected vector m_PathFrom;
    protected vector m_PathNext;
    protected int m_PathStage;
    protected int m_PathUtc;
    protected int m_PathPhase;
    protected HCEcologyHerdHome m_PathHome;

    bool Open()
    {
        m_Settings = HCEcologyCycleStore.Settings();
        if (!m_Settings) { return false; }
        if (!m_Settings.Enabled) { return true; }
        int utc = HCGroupClock.Utc();
        m_Save = new HCEcologyCycleSaveJob;
        string world = HCBuildIdentity.CanonicalWorld(GetGame().GetWorldName());
        m_State = HCEcologyCycleStore.Open(m_Save, world, utc);
        if (!m_State) { return false; }
        HCSaveScheduler.HCRegister(m_Save);
        // Readiness follows verified cadence promotion: a first-ever save is staged (urgent job, driven
        // by the scheduler and Tick) and Ready() stays false until it commits; a recovered primary is
        // already committed. A failed staged save turns Healthy() false and is reported once in Tick.
        if (m_Save.Failed) { m_Fault = true; return false; }
        m_LastUtc = utc;
        m_Names = "CfgWorlds " + GetGame().GetWorldName() + " Names";
        m_NameCount = Math.Min(GetGame().ConfigGetChildrenCount(m_Names), 512);
        if (!m_Filter) { m_Filter = new PGFilter; }
        m_Filter.SetFlags(PGPolyFlags.WALK, PGPolyFlags.DISABLED | PGPolyFlags.UNREACHABLE | PGPolyFlags.SWIM | PGPolyFlags.SWIM_SEA | PGPolyFlags.DOOR | PGPolyFlags.INSIDE | PGPolyFlags.SPECIAL, PGPolyFlags.NONE);
        s_Active = this;
        Print("[HC Ecology] cycle=started animals=" + m_Settings.Animals.ToString() + " infected=" + m_Settings.Infected.ToString() + " native_inputs=leased ce_weights=unchanged runtime=PENDING");
        return true;
    }

    bool Healthy() { return !m_Fault && m_Settings && (!m_Settings.Enabled || (m_State && m_Save && !m_Save.Failed)); }
    bool NeedsMigration() { return m_Settings && m_Settings.Enabled && m_Settings.Infected && HCEcologyMigrationQualification.Admitted(); }
    static HCEcologyCycle Active() { return s_Active; }
    bool Ready() { return Healthy() && m_State && m_Save && m_Save.Committed; }

    void Close()
    {
        foreach (AnimalBase animal : m_Movers) { if (animal) { animal.HCEcologyRelease(); } }
        m_Movers.Clear();
        m_PathAnimal = null;
        m_PathHome = null;
        m_PathStage = 0;
        m_Filter = null;
        if (m_Save)
        {
            HCSaveScheduler.HCFlush(m_Save);
            HCSaveScheduler.HCUnregister(m_Save);
        }
        if (s_Active == this) { s_Active = null; }
    }

    // One path maximum across animal and infected callers in each core tick.
    // Owned slot ECOLOGY_PATH on the shared pool. A refused request resumes on a later core tick.
    bool TakePath()
    {
        int now = GetGame().GetTime();
        if (m_PathTick == now) { return false; }
        if (!HCServer.HCTickWork().HCTakeFor(HCUnitBudget.HC_WORK_ECOLOGY_PATH, 1)) { return false; }
        // One admitted native query consumes the remainder of this local slice.
        // Charge its fixed conservative cost after shared admission so a
        // 256-unit operation can run in the 32-unit pool. The slot's forced first item of a
        // starved tick still pays this charge, and m_PathTick keeps it to one path per tick.
        HCServer.HCTickWork().HCCharge(255);
        m_PathTick = now;
        return true;
    }

    void Tick()
    {
        if (m_Save && m_Save.Failed && !m_SaveFailureReported)
        {
            m_SaveFailureReported = true;
            Print("[HC Ecology] cycle=refused reason=startup_save_failed runtime=PENDING");
        }
        if (!m_Settings || !m_Settings.Enabled || !Healthy()) { return; }
        HCSaveScheduler.HCPumpFallback(m_Save);
        if (!Ready()) { return; }
        int utc = HCGroupClock.Utc();
        if (utc < m_LastUtc) { m_Fault = true; Close(); return; }
        m_LastUtc = utc;
        m_TownPhase = (utc - m_State.EpochUtc) / (m_Settings.TownShiftDays * 86400);
        // Names are inspected incrementally, one source row per tick. Only
        // settlement types qualify, never arbitrary hills or player positions.
        if (m_NameCursor < m_NameCount && HCServer.HCTickWork().HCTakeFor(HCUnitBudget.HC_WORK_ECOLOGY_TOWN, 1)) { ReadTown(); }
        int index = m_Movers.Count() - 1;
        while (index >= 0)
        {
            AnimalBase mover = m_Movers[index];
            if (!mover || !mover.HCEcologyLeased()) { m_Movers.RemoveOrdered(index); }
            index--;
        }
        m_Work.HCReset(HCPerfConfig.HCGet().EcologyRowsPerTick, HCPerfConfig.HCGet().SliceMs);
        // Resume before visiting another animal; no new request can replace it.
        if (m_PathStage > 0) { AdvancePath(utc); }
        int rows = 0;
        while (m_Settings.Animals && rows < HCPerfConfig.HCGet().EcologyRowsPerTick && m_Work.HCContinue())
        {
            if (!HCServer.HCTickWork().HCTakeFor(HCUnitBudget.HC_WORK_ECOLOGY_ANIMAL, 1)) { break; }
            AnimalBase animal = HCEcologyRuntime.HCCycleAnimal(m_ActorCursor);
            rows++;
            if (!animal) { break; }
            Visit(animal, utc);
        }
        if (utc >= m_ReportUtc)
        {
            int drinking = 0;
            int grazing = 0;
            foreach (AnimalBase active : m_Movers)
            {
                if (!active) { continue; }
                if (active.HCEcologyAction() == DayZAnimalBehaviourAction.DRINKING_INPUT) { drinking++; }
                if (active.HCEcologyAction() == DayZAnimalBehaviourAction.GRAZE_ON_SPOT_INPUT) { grazing++; }
            }
            Print("[HC Ecology] herds=" + m_Herds.Count().ToString() + " moving=" + (m_Movers.Count() - drinking - grazing).ToString() + " drinking=" + drinking.ToString() + " grazing=" + grazing.ToString() + " infected_town_shift=" + m_TownPhase.ToString() + " towns=" + m_Towns.Count().ToString() + " infected_requests=" + m_InfectedRequests.ToString() + " infected_accepted=" + m_InfectedAccepted.ToString() + " counts=leases runtime=PENDING");
            m_ReportUtc = utc + m_Settings.SummarySeconds;
        }
    }

    protected void ReadTown()
    {
        string child;
        int index = m_NameCursor;
        m_NameCursor++;
        if (!GetGame().ConfigGetChildName(m_Names, index, child)) { return; }
        string path = m_Names + " " + child;
        string type = HCConfigHelper.GetText(path + " type", "");
        if (type != "NameCityCapital" && type != "NameCity" && type != "NameVillage") { return; }
        array<float> xy = new array<float>;
        HCConfigHelper.GetFloatList(path + " position", xy);
        if (m_Towns.Count() >= 64 || xy.Count() != 2) { return; }
        vector point = Vector(xy[0], 0, xy[1]);
        if (!InWorld(point)) { return; }
        point[1] = GetGame().SurfaceY(point[0], point[2]);
        m_Towns.Insert(point);
    }

    protected bool InWorld(vector point)
    {
        int size = GetGame().GetWorld().GetWorldSize();
        return HCEcologyRuntimeRules.PositionValid(point) && point[0] > 0 && point[2] > 0 && point[0] < size && point[2] < size;
    }

    protected HCEcologyHerdHome Home(AnimalBase animal, int utc)
    {
        if (!animal.GetAIAgent()) { return null; }
        AIGroup group = animal.GetAIAgent().GetGroup();
        if (!group) { return null; }
        foreach (HCEcologyHerdHome home : m_Herds)
        {
            if (home.Group == group) { home.LastSeen = utc; return home; }
        }
        // Retire unseen identities, never move old bodies or restore handles.
        for (int i = m_Herds.Count() - 1; i >= 0; i--)
        {
            if (utc - m_Herds[i].LastSeen > 3600) { m_Herds.RemoveOrdered(i); }
        }
        if (m_Herds.Count() >= m_Settings.MaxHerds) { return null; }
        HCEcologyHerdHome fresh = new HCEcologyHerdHome;
        fresh.Group = group;
        fresh.Anchor = animal.GetPosition();
        fresh.LastSeen = utc;
        m_Herds.Insert(fresh);
        return fresh;
    }

    protected void Survey(HCEcologyHerdHome home, int utc)
    {
        int phase = (utc - m_State.EpochUtc) / (m_Settings.HerdDriftHours * 3600);
        float tick = GetGame().GetTickTime();
        if (home.SurveyTick == tick) { return; }
        home.SurveyTick = tick;
        int began = TickCount(0);
        HCEcologyHerdSurvey cursor = home.Cursor;
        // The orbit point is frozen for this sample. An external anchor/sample
        // change or a new drift phase invalidates it before any destination write.
        if (cursor && (cursor.Anchor != home.Anchor || cursor.Phase != phase || cursor.Sample != home.Survey))
        {
            home.Cursor = null;
            return;
        }
        if (!cursor)
        {
            cursor = new HCEcologyHerdSurvey;
            cursor.Anchor = home.Anchor;
            cursor.Phase = phase;
            if (home.SurveyPhase != phase) { home.SurveyPhase = phase; home.Survey = 0; }
            cursor.Sample = home.Survey;
            int sample = home.Survey % 256;
            float angle = ((float)(utc - m_State.EpochUtc) / (m_Settings.HerdDriftHours * 3600)) * Math.PI * 0.5;
            vector center = home.Anchor + Vector(Math.Sin(angle) * 240, 0, (Math.Cos(angle) - 1) * 240);
            int column = sample % 16;
            int ring = sample / 16;
            float bearing = column * Math.PI / 8;
            float radius = 16 + ring * 16;
            cursor.Point = center + Vector(Math.Sin(bearing) * radius, 0, Math.Cos(bearing) * radius);
            home.Cursor = cursor;
        }
        vector point = cursor.Point;
        if (cursor.Stage == 0)
        {
            bool invalid = !InWorld(point) || GetGame().SurfaceIsSea(point[0], point[2]) || GetGame().SurfaceIsPond(point[0], point[2]);
            if (!invalid) { cursor.Point[1] = GetGame().SurfaceY(point[0], point[2]); cursor.Stage = 1; }
            HCEcologySteps.Record(2, began, "herd_survey_water");
            if (invalid)
            {
                // Rejected points still advance the search, as before, but
                // never publish partially surveyed food/water destinations.
                home.Survey++;
                home.Cursor = null;
            }
            return;
        }
        if (cursor.Stage == 1)
        {
            if (!home.HasWater || home.Phase != phase)
            {
                cursor.Shore = GetGame().SurfaceIsPond(point[0] + 2, point[2]) || GetGame().SurfaceIsPond(point[0] - 2, point[2]) || GetGame().SurfaceIsPond(point[0], point[2] + 2) || GetGame().SurfaceIsPond(point[0], point[2] - 2);
            }
            cursor.Stage = 2;
            HCEcologySteps.Record(2, began, "herd_survey_shore");
            return;
        }
        string surface;
        GetGame().SurfaceGetType(point[0], point[2], surface);
        bool field = FieldSurface(surface);
        if (!field && ForestSurface(surface))
        {
            string edge;
            GetGame().SurfaceGetType(point[0] + 12, point[2], edge);
            field = FieldSurface(edge);
            if (!field)
            {
                GetGame().SurfaceGetType(point[0], point[2] + 12, edge);
                field = FieldSurface(edge);
            }
        }
        // Publish the completed sample together; no partial destination escapes.
        if (home.Phase != phase) { home.Phase = phase; home.HasFood = false; home.HasWater = false; }
        if (cursor.Shore && !home.HasWater) { home.Water = point; home.HasWater = true; }
        if (field && !home.HasFood) { home.Food = point; home.HasFood = true; }
        home.Survey++;
        home.Cursor = null;
        HCEcologySteps.Record(2, began, "herd_survey_surface");
    }

    protected bool FieldSurface(string surface)
    {
        if (surface.Length() > 128) { return false; }
        surface.ToLower();
        return surface.IndexOf("grass") >= 0;
    }

    protected bool ForestSurface(string surface)
    {
        if (surface.Length() > 128) { return false; }
        // Chernarus prefixes live in HCWorldProfile; other worlds have no reviewed forest surfaces yet.
        return HCWorldProfile.SurfaceIs(surface, "conifer") || HCWorldProfile.SurfaceIs(surface, "broadleaf");
    }

    protected void Visit(AnimalBase animal, int utc)
    {
        // Herbivore herds only: no wolves, bears, pets or ambient birds/rodents.
        string species = animal.GetType();
        bool herbivore = species.IndexOf("Animal_Cervus") == 0 || species.IndexOf("Animal_Capreolus") == 0 || species.IndexOf("Animal_Bos") == 0 || species.IndexOf("Animal_Ovis") == 0 || species.IndexOf("Animal_Capra") == 0 || species.IndexOf("Animal_Sus") == 0;
        if (!herbivore || !animal.IsAlive() || !animal.HCEcologyCalm()) { return; }
        HCEcologyHerdHome home = Home(animal, utc);
        if (!home) { return; }
        Survey(home, utc);
        int year; int month; int day; int hour; int minute;
        GetGame().GetWorld().GetDate(year, month, day, hour, minute);
        bool water = (hour >= 5 && hour < 8) || (hour >= 17 && hour < 20);
        if ((water && !home.HasWater) || (!water && !home.HasFood)) { return; }
        if (!animal.HCEcologyLeased() && m_Movers.Count() >= m_Settings.MaxMovers) { return; }
        vector goal = home.Food;
        int action = DayZAnimalBehaviourAction.GRAZE_ON_SPOT_INPUT;
        if (water) { goal = home.Water; action = DayZAnimalBehaviourAction.DRINKING_INPUT; }
        vector from = animal.GetPosition();
        float arrivalSq = 9;
        if (water) { arrivalSq = 2.25; }
        if (vector.DistanceSq(from, goal) <= arrivalSq)
        {
            Lease(animal, goal, action, 20);
            return;
        }
        if (m_PathStage > 0) { return; }
        vector direction = goal - from;
        direction[1] = 0;
        if (direction.Length() > 80) { direction.Normalize(); goal = from + direction * 80; }
        m_PathAnimal = animal;
        m_PathHome = home;
        m_PathPhase = home.Phase;
        m_PathGoal = goal;
        m_PathUtc = utc;
        m_PathStage = 1;
        AdvancePath(utc);
    }

    // Sampling, FindPath and the final short-segment ray each need a fresh
    // shared grant on a later tick. Atomic native latency remains unbounded.
    protected void AdvancePath(int utc)
    {
        AnimalBase animal = m_PathAnimal;
        HCEcologyHerdHome retainedHome = m_PathHome;
        bool expired = utc < m_PathUtc || utc - m_PathUtc > 10;
        int phase = (utc - m_State.EpochUtc) / (m_Settings.HerdDriftHours * 3600);
        if (!animal || !animal.IsAlive() || !animal.HCEcologyCalm() || expired || !m_PathHome || phase != m_PathPhase)
        {
            m_PathStage = 0;
            m_PathAnimal = null;
            m_PathHome = null;
            return;
        }
        if (!animal.HCEcologyLeased() && m_Movers.Count() >= m_Settings.MaxMovers) { return; }
        if (!TakePath()) { return; }
        AIWorld world = GetGame().GetWorld().GetAIWorld();
        if (!world) { m_PathStage = 0; m_PathAnimal = null; m_PathHome = null; return; }
        int stage = m_PathStage;
        // Clear before native work; only a successful intermediate stage rearms.
        m_PathStage = 0;
        m_PathAnimal = null;
        m_PathHome = null;
        if (stage == 1)
        {
            m_PathGoal[1] = GetGame().SurfaceY(m_PathGoal[0], m_PathGoal[2]);
            vector sampled;
            int sampleStart = TickCount(0);
            bool sampledOk = world.SampleNavmeshPosition(m_PathGoal, 3, m_Filter, sampled);
            HCEcologySteps.Record(3, sampleStart, "herd_navsample");
            if (!sampledOk) { return; }
            m_PathGoal = sampled;
            m_PathStage = 2;
        }
        else if (stage == 2)
        {
            m_PathFrom = animal.GetPosition();
            TVectorArray path = new TVectorArray;
            int pathStart = TickCount(0);
            bool pathOk = world.FindPath(m_PathFrom, m_PathGoal, m_Filter, path);
            HCEcologySteps.Record(4, pathStart, "herd_findpath");
            if (!pathOk || path.Count() < 2 || path.Count() > 32) { return; }
            m_PathNext = path[1];
            if (vector.DistanceSq(m_PathNext, m_PathFrom) < 0.25 && path.Count() > 2) { m_PathNext = path[2]; }
            m_PathStage = 3;
        }
        else if (stage == 3)
        {
            vector from = animal.GetPosition();
            // Discard stale geometry if the native animal moved since FindPath.
            if (vector.DistanceSq(from, m_PathFrom) > 1) { return; }
            vector delta = m_PathNext - from;
            if (delta.Length() < 0.5) { return; }
            delta.Normalize();
            vector step = from + delta * Math.Min(4, vector.Distance(from, m_PathNext));
            vector hit; vector normal;
            int rayStart = TickCount(0);
            bool blocked = world.RaycastNavMesh(from, step, m_Filter, hit, normal);
            HCEcologySteps.Record(5, rayStart, "herd_raycast");
            if (blocked) { return; }
            Lease(animal, step, DayZAnimalBehaviourAction.WALKING_INPUT, 1.25);
        }
        if (m_PathStage > 0)
        {
            m_PathAnimal = animal;
            m_PathHome = retainedHome;
        }
    }

    protected void Lease(AnimalBase animal, vector goal, int action, float seconds)
    {
        if (!animal.HCEcologyLeased() && m_Movers.Find(animal) < 0) { m_Movers.Insert(animal); }
        animal.HCEcologyLease(goal, action, GetGame().GetTickTime() + seconds);
    }

    // Environmental route goal, deliberately separate from sensory clues.
    // The same town phase survives restart. Pressure towns rotate over days;
    // one existing cohort takes at most one 80 m native step per 10 minutes.
    bool InfectedGoal(vector from, out vector goal)
    {
        if (!Ready() || !m_Settings.Infected || m_NameCursor < m_NameCount || m_Towns.Count() < 2) { return false; }
        // All cohorts share the same environmental pressure town for two UTC
        // days. Wait until the bounded catalog scan finishes so its changing
        // count cannot change a target during initial collection.
        int target = m_TownPhase % m_Towns.Count();
        vector delta = m_Towns[target] - from;
        delta[1] = 0;
        if (delta.Length() < 16) { return false; }
        delta.Normalize();
        goal = from + delta * 80;
        goal[1] = GetGame().SurfaceY(goal[0], goal[2]);
        return InWorld(goal);
    }
    int InfectedInterval() { return m_Settings.InfectedStepSeconds; }
    void InfectedRequested(int result)
    {
        if (m_InfectedRequests < 1000000000) { m_InfectedRequests++; }
        if (result == 2 && m_InfectedAccepted < 1000000000) { m_InfectedAccepted++; }
    }
}
