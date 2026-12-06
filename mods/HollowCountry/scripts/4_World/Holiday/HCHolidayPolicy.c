// Authoring coordinates are labels, not terrain/clearance acceptance.
class HCHolidaySite
{
    string Id;
    string Source;
    ref array<float> Position;
    // Runtime-only clearance cursor; one candidate scan per tick.
    bool Blocked;
    int Offset;
    bool Attempted;
    float RetryAfter;
    float CleanupAfter;
    int ClearanceAttempt;
    int PreferredOffset;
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
// Optional addons supply live-site admission without a base dependency.
class HCHolidaySiteQuery
{
    bool HCActiveSiteNear(vector point, float radius)
    {
        return false;
    }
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
    static vector HCOffsetPoint(HCHolidaySite site, int offset, float step)
    {
        vector point = site.HCPosition();
        if (offset == 1) { point[0] = point[0] + step; }
        if (offset == 2) { point[0] = point[0] - step; }
        if (offset == 3) { point[2] = point[2] + step; }
        if (offset == 4) { point[2] = point[2] - step; }
        point[1] = GetGame().SurfaceY(point[0], point[2]);
        return point;
    }
    // Presence and building clearance share this one bounded engine query.
    static Object HCClearance(vector point, float radius, typename kind, out bool blocked)
    {
        array<Object> objects = new array<Object>;
        array<CargoBase> cargo = new array<CargoBase>;
        GetGame().GetObjectsAtPosition(point, radius, objects, cargo);
        s_Crowded = objects.Count() > 128;
        blocked = s_Crowded;
        Object existing;
        if (s_Crowded) { return null; }
        for (int i = 0; i < objects.Count() && i < 128; i++)
        {
            Object object = objects[i];
            if (!object) { continue; }
            float distance = HCHolidayPolicy.HCDistanceSq(point, object.GetPosition());
            float presenceRadius = 2;
            if (kind == Wreck_SantasSleigh) { presenceRadius = 5; }
            if (object.IsInherited(kind) && distance <= presenceRadius * presenceRadius) { existing = object; }
            if (object.IsInherited(ChristmasTree) || object.IsInherited(Wreck_SantasSleigh)) { continue; }
            if (object.IsInherited(House) || object.IsInherited(BuildingBase)) { blocked = true; }
        }
        return existing;
    }
    static int HCGiftPick(HCHolidayGifts gifts, int day, int siteIndex, int boxIndex)
    {
        // Small modular generator: deterministic, with no signed-int overflow.
        int seed = day % 65521;
        seed = (seed + siteIndex * 131 + boxIndex * 977) % 65521;
        seed = (seed * 251 + 13849) % 65521;
        float total;
        for (int i = 0; i < gifts.Gifts.Count() && i < 32; i++)
        {
            if (gifts.Gifts[i] && gifts.Gifts[i].Weight > 0) { total += gifts.Gifts[i].Weight; }
        }
        if (total <= 0) { return seed % gifts.Gifts.Count(); }
        float ticket = total * seed / 65521;
        for (int j = 0; j < gifts.Gifts.Count() && j < 32; j++)
        {
            if (!gifts.Gifts[j] || gifts.Gifts[j].Weight <= 0) { continue; }
            ticket -= gifts.Gifts[j].Weight;
            if (ticket < 0) { return j; }
        }
        return 0;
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
    static bool HCConflict(HCHolidaySite site, HCHolidaySiteQuery query)
    {
        HCEventModule events = HCEventModule.Get();
        vector point = site.HCPosition();
        if (events && events.HCHolidayConflict(point)) { return true; }
        return query && query.HCActiveSiteNear(point, 150);
    }
}
// Only live event runs exclude a holiday site; idle anchors are harmless.
modded class HCEventModule
{
    bool HCHolidayConflict(vector point)
    {
        return m_Runtime && m_Runtime.HCHolidayConflict(point);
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
