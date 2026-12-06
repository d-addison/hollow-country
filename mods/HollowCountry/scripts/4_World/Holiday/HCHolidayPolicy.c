// Authoring coordinates are labels, not terrain/clearance acceptance.
class HCHolidaySite
{
    string Id;
    string Source;
    ref array<float> Position;
    // Runtime-only, conservative exclusion of every configured AI route, active or idle.
    bool Conflict;
    float RetryAfter;
    vector HCPosition() { return Vector(Position[0], Position[1], Position[2]); }
}
class HCHolidaySites
{
    int SchemaVersion;
    string WorldName;
    ref array<ref HCHolidaySite> Trees;
    ref array<ref HCHolidaySite> Sleighs;
}
class HCHolidayGift
{
    string Box;
    ref array<string> Items;
    int Weight;
}
class HCHolidayGifts
{
    int SchemaVersion;
    ref array<ref HCHolidayGift> Gifts;
}
// Minimal projection of the installed HC AI catalog; no dependency calls.
class HCHolidayAIRoute
{
    ref array<vector> Waypoints;
}
class HCHolidayAICatalog
{
    string WorldName;
    ref array<ref HCHolidayAIRoute> Sites;
}
class HCHolidayCEPosition
{
    string x;
    string z;
}
class HCHolidayCEEntry
{
    ref HCHolidayCEPosition authored_position;
}
class HCHolidayCECatalog
{
    int schema;
    ref array<ref HCHolidayCEEntry> sites;
}
class HCHolidayPolicy
{
    static float HCDistanceSq(vector left, vector right)
    {
        float dx = left[0] - right[0];
        float dz = left[2] - right[2];
        return dx * dx + dz * dz;
    }
    static bool HCValidDay(int ymd)
    {
        int year = ymd / 10000;
        int mmdd = ymd % 10000;
        return year > 0 && year <= 9999 && HCSeasonCalendar.HCValidMMDD(mmdd);
    }
    static int HCDay()
    {
        int year;
        int month;
        int day;
        GetYearMonthDay(year, month, day);
        int ymd = year * 10000 + month * 100 + day;
        if (!HCValidDay(ymd)) { return 0; }
        return ymd;
    }
    static int HCYear(HCSeasonDirectorConfig config)
    {
        int ymd = HCDay();
        int year = ymd / 10000;
        int mmdd = ymd % 10000;
        if (config.HolidayStartMMDD > config.HolidayEndMMDD && mmdd <= config.HolidayEndMMDD) { year--; }
        return year;
    }
    static bool HCClass(string name)
    {
        if (name == "" || name.Length() > 96) { return false; }
        string vehicle = "CfgVehicles " + name;
        string weapon = "CfgWeapons " + name;
        return GetGame().ConfigIsExisting(vehicle) && !GetGame().ConfigIsExisting(weapon);
    }
    static bool HCValidSites(array<ref HCHolidaySite> rows, int cap)
    {
        if (!rows || rows.Count() < 1 || rows.Count() > cap) { return false; }
        map<string, bool> seen = new map<string, bool>;
        foreach (HCHolidaySite row : rows)
        {
            if (!row || !HCWorldLimits.Token(row.Id) || seen.Contains(row.Id) || row.Source == "") { return false; }
            if (!row.Position || row.Position.Count() != 3 || row.Position[1] != 0) { return false; }
            vector point = row.HCPosition();
            if (!HCWorldProfile.InBounds(point)) { return false; }
            seen.Set(row.Id, true);
        }
        return true;
    }
    // Boot-only bounded projection. A nearby idle authored route is refused too:
    // activating later must not turn an admitted site into an AI overlap.
    static void HCCheckAI(array<ref HCHolidaySite> rows, HCHolidayAICatalog catalog)
    {
        foreach (HCHolidaySite holiday : rows)
        {
            holiday.Conflict = true;
            if (!catalog || !catalog.Sites || catalog.Sites.Count() > 1024) { continue; }
            holiday.Conflict = false;
            vector place = holiday.HCPosition();
            foreach (HCHolidayAIRoute route : catalog.Sites)
            {
                if (!route || !route.Waypoints || route.Waypoints.Count() > 32) { holiday.Conflict = true; break; }
                foreach (vector point : route.Waypoints)
                {
                    if (HCHolidayPolicy.HCDistanceSq(place, point) < 22500) { holiday.Conflict = true; break; }
                }
                if (holiday.Conflict) { break; }
            }
        }
    }
    static void HCCheckCE(array<ref HCHolidaySite> rows, HCHolidayCECatalog catalog)
    {
        foreach (HCHolidaySite holiday : rows)
        {
            if (!catalog || catalog.schema != 2 || !catalog.sites || catalog.sites.Count() > 512) { holiday.Conflict = true; continue; }
            vector place = holiday.HCPosition();
            foreach (HCHolidayCEEntry entry : catalog.sites)
            {
                if (!entry || !entry.authored_position) { holiday.Conflict = true; break; }
                vector point = Vector(entry.authored_position.x.ToFloat(), 0, entry.authored_position.z.ToFloat());
                if (HCHolidayPolicy.HCDistanceSq(place, point) < 22500) { holiday.Conflict = true; break; }
            }
        }
    }
    static bool HCPlayersNear(vector place, float radius)
    {
        array<Man> players = HCPerfPlayers.HCGet();
        // Fail closed at an unexpectedly large population; never truncate proximity.
        if (players.Count() > 64) { return true; }
        for (int i = 0; i < players.Count() && i < 64; i++)
        {
            if (players[i] && HCHolidayPolicy.HCDistanceSq(place, players[i].GetPosition()) < radius * radius) { return true; }
        }
        return false;
    }
    protected static bool s_Crowded;
    static bool HCCrowded() { return s_Crowded; }
    static Object HCPresence(vector place, float radius, typename kind)
    {
        array<Object> objects = new array<Object>;
        array<CargoBase> cargo = new array<CargoBase>;
        GetGame().GetObjectsAtPosition(place, radius, objects, cargo);
        // Overflow refuses placement, rather than interpreting a truncated scan as absence.
        s_Crowded = objects.Count() > 128;
        if (s_Crowded) { return null; }
        for (int i = 0; i < objects.Count() && i < 128; i++)
        {
            if (objects[i] && objects[i].IsInherited(kind)) { return objects[i]; }
        }
        return null;
    }
    static bool HCConflict(HCHolidaySite site)
    {
        if (site.Conflict) { return true; }
        HCEventModule events = HCEventModule.Get();
        vector point = site.HCPosition();
        return events && events.HCHolidayConflict(point);
    }
}
// Read-only extension in this owned file; no event-owner mutation. Conservatively
// exclude configured event anchors even before announcement (at most eight).
modded class HCEventModule
{
    bool HCHolidayConflict(vector point)
    {
        if (m_Runtime && m_Runtime.HCHolidayConflict(point)) { return true; }
        if (!m_Config || !m_Config.Sites) { return false; }
        if (m_Config.Sites.Count() > 8) { return true; }
        for (int i = 0; i < m_Config.Sites.Count() && i < 8; i++)
        {
            HCEventSite site = m_Config.Sites[i];
            if (site && (HCHolidayPolicy.HCDistanceSq(point, site.Position) < 22500 || HCHolidayPolicy.HCDistanceSq(point, site.Destination) < 22500)) { return true; }
        }
        return false;
    }
}

// Inspect bounded live HC runs directly; never clone the event journal on a tick.
modded class HCEventRuntime
{
    protected ref HCWorkBudget m_HolidayWork = new HCWorkBudget;
    bool HCHolidayConflict(vector point)
    {
        if (!m_State || !m_State.Runs) { return false; }
        if (m_State.Runs.Count() > 32) { return true; }
        m_HolidayWork.HCReset(32, 1);
        for (int i = 0; i < m_State.Runs.Count() && i < 32; i++)
        {
            if (!m_HolidayWork.HCContinue()) { return true; }
            HCEventRun run = m_State.Runs[i];
            if (!run || !run.Objective || run.Phase == HCEventRunPhase.CLOSED) { continue; }
            if (HCHolidayPolicy.HCDistanceSq(point, run.Objective.Source) < 22500 || HCHolidayPolicy.HCDistanceSq(point, run.Objective.Destination) < 22500) { return true; }
        }
        return false;
    }
}
