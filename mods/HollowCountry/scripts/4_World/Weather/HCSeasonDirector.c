// Server resolver: no weather writes, new timer, entity scan or uptime-store migration.
// Native 1.30.164423: EnSystem.c:52/100 date; Weather.c:192/38 snowfall actual;
// WorldData.c:217 base temperature; Global/World.c:28 game date for slot identity.
class HCSeasonDirector
{
    protected ref HCSeasonDirectorStore m_Store;
    protected ref HCSeasonDirectorConfig m_Config;
    protected float m_NextResolve;
    protected bool m_DateReported;
    protected HCVisualSeasons m_Owner;
    protected bool m_Resolved;
    protected bool m_UsedResolve;
    protected bool m_UsedCover;
    protected bool m_CoverIntegrated;

    static string HCPhaseName(int phase)
    {
        if (phase == 0) { return "spring"; }
        if (phase == 1) { return "summer"; }
        if (phase == 2) { return "autumn"; }
        if (phase == 3) { return "winter"; }
        return "unavailable";
    }
    static string HCSourceName(int source)
    {
        if (source == 0) { return "uptime_legacy"; }
        if (source == 1) { return "pin"; }
        if (source == 2) { return "holiday"; }
        if (source == 3) { return "calendar"; }
        if (source == 4) { return "uptime"; }
        return "unavailable";
    }
    static bool HCHolidayActiveNow()
    {
        HCVisualSeasons owner = auditseason_Phase.HCReadOwner();
        if (!owner) { return false; }
        return owner.HCHolidayActive();
    }

    void HCStart(HCVisualSeasons owner, bool enabled)
    {
        m_Owner = owner;
        m_Config = HCSeasonDirectorConfig.HCGet();
        HCSeasonWorldProfile world = HCSeasonDirectorConfig.HCWorld();
        m_Store = new HCSeasonDirectorStore;
        m_Store.HCOpen();
        HCResolve(owner, enabled);
        HCSeasonDirectorState initial = m_Store.HCState();
        if (!enabled || !m_Config.Enabled || !m_Config.CoverEnabled || !world || world.Snow == "none") { initial.CoverPermille = 0; }
        string mode = "calendar";
        if (m_Config.Mode == 0 || !m_Config.Enabled) { mode = "uptime"; }
        HCSeasonDirectorState state = m_Store.HCState();
        string line = "[HC Seasons] state=" + m_Store.HCLoadState() + " phase=" + HCPhaseName(state.ResolvedPhase);
        line += " source=" + HCSourceName(state.Source) + " mode=" + mode + " holiday=" + state.HolidayActive.ToString();
        if (m_Config.Enabled) { Print("" + line); }
    }

    int HCPhase()
    {
        if (!m_Store) { return -1; }
        HCSeasonDirectorState state = m_Store.HCState();
        if (state.Source == 0 || state.Source == 4)
        {
            if (!m_Owner || !m_Owner.HCValidClock()) { return -1; }
            return m_Owner.HCPhase();
        }
        return state.ResolvedPhase;
    }
    int HCSource()
    {
        if (!m_Store) { return -1; }
        return m_Store.HCState().Source;
    }
    bool HCHoliday()
    {
        if (!m_Store) { return false; }
        return m_Store.HCState().HolidayActive == 1;
    }
    int HCCover()
    {
        if (!m_Store) { return 0; }
        return m_Store.HCState().CoverPermille;
    }

    protected string HCTwoDigits(int number)
    {
        if (number < 10) { return "0" + number.ToString(); }
        return number.ToString();
    }

    void HCResolve(HCVisualSeasons owner, bool enabled)
    {
        m_NextResolve = GetGame().GetTickTime() + 60;
        int year;
        int month;
        int day;
        int mmdd;
        // Pin and legacy uptime never depend on a valid civil date.
        if (enabled && m_Config.Enabled && m_Config.PinPhase < 0 && (m_Config.HolidayEnabled || m_Config.Mode == 1))
        {
            if (m_Config.UseUtcDate) { GetYearMonthDayUTC(year, month, day); }
            else { GetYearMonthDay(year, month, day); }
            mmdd = month * 100 + day;
            if (year < 1 || year > 9999 || !HCSeasonCalendar.HCValidMMDD(mmdd))
            {
                if (!m_DateReported) { Print("[HC Seasons] season_date_invalid"); m_DateReported = true; }
                return;
            }
        }
        HCSeasonDirectorState state = m_Store.HCState();
        int phase = -1;
        int source = 0;
        int holiday;
        if (!enabled) { phase = -1; }
        else if (!m_Config.Enabled)
        {
            if (owner.HCValidClock()) { phase = owner.HCPhase(); }
        }
        else if (m_Config.PinPhase >= 0) { phase = m_Config.PinPhase; source = 1; }
        else if (m_Config.HolidayEnabled && HCSeasonCalendar.HCInWindow(mmdd, m_Config.HolidayStartMMDD, m_Config.HolidayEndMMDD))
        {
            phase = 3;
            source = 2;
            holiday = 1;
        }
        else if (m_Config.Mode == 1)
        {
            phase = HCSeasonCalendar.HCPhaseForMMDD(mmdd, m_Config.SpringStartMMDD, m_Config.SummerStartMMDD, m_Config.AutumnStartMMDD, m_Config.WinterStartMMDD);
            source = 3;
        }
        else
        {
            source = 4;
            if (owner.HCValidClock()) { phase = owner.HCPhase(); }
        }
        if (state.ResolvedPhase != phase)
        {
            string previous = HCPhaseName(state.ResolvedPhase);
            string date = year.ToString() + "-" + HCTwoDigits(month) + "-" + HCTwoDigits(day);
            string line = "[HC Seasons] phase=" + HCPhaseName(phase) + " source=" + HCSourceName(source);
            line += " prev=" + previous + " date=" + date;
            if (m_Config.Enabled) { Print("" + line); }
            state.LastChangeYmd = year * 10000 + mmdd;
        }
        state.ResolvedPhase = phase;
        state.Source = source;
        state.HolidayActive = holiday;
        m_Resolved = true;
    }

    protected bool HCIntegrateCover()
    {
        HCSeasonDirectorState state = m_Store.HCState();
        int year;
        int month;
        int day;
        int hour;
        int minute;
        World world = GetGame().GetWorld();
        if (!world) { return false; }
        world.GetDate(year, month, day, hour, minute);
        if (year < 1 || year > 9999 || month < 1 || month > 12 || day < 1 || day > 31 || hour < 0 || hour > 23 || minute < 0 || minute > 59) { return false; }
        // Persist a bounded game-calendar day key, distinct across months and years.
        int dayKey = (year * 12 + month) * 32 + day;
        int slot = dayKey * 96 + hour * 4 + (int)(minute / 15);
        if (slot == state.LastCoverSlot) { return false; }
        HCSeasonWorldProfile profile = HCSeasonDirectorConfig.HCWorld();
        if (!m_Config.Enabled || !m_Config.CoverEnabled || !profile || profile.Snow == "none")
        {
            state.CoverPermille = 0;
            state.LastCoverSlot = slot;
            return false;
        }
        Mission mission = GetGame().GetMission();
        Weather weather = GetGame().GetWeather();
        if (!mission || !weather) { return false; }
        WorldData data = mission.GetWorldData();
        Snowfall snowfall = weather.GetSnowfall();
        if (!data || !snowfall) { return false; }
        float actual = snowfall.GetActual();
        float temperature = data.GetBaseEnvTemperature();
        if (!(actual >= 0 && actual <= 1) || !(temperature >= -100 && temperature <= 100)) { return false; }
        float cover = state.CoverPermille + actual * m_Config.CoverGainPerSlot * 1000;
        if (temperature > 0) { cover -= m_Config.CoverMeltPerSlot * 1000 * Math.Min(1, temperature / 5); }
        state.CoverPermille = (int)Math.Round(Math.Clamp(cover, 0, 1000));
        state.LastCoverSlot = slot;
        return true;
    }

    void HCTick(HCVisualSeasons owner, bool enabled, int checkpointSeconds)
    {
        float now = GetGame().GetTickTime();
        if (now >= m_NextResolve) { HCResolve(owner, enabled); }
        // Consume the startup resolve only from the real module tick.
        if (m_Config.Enabled && m_Resolved && !m_UsedResolve) { m_UsedResolve = HCModuleReadiness.HCUseGuarded("WeatherDays", "season_resolved", this); }
        if (HCIntegrateCover()) { m_CoverIntegrated = true; }
        if (m_CoverIntegrated && !m_UsedCover) { m_UsedCover = HCModuleReadiness.HCUseGuarded("WeatherDays", "cover_slot", this); }
        m_Store.HCQueueCheckpoint(now, checkpointSeconds);
    }
    void HCStop()
    {
        if (m_Store) { m_Store.HCStop(); }
        m_Owner = null;
    }
}
