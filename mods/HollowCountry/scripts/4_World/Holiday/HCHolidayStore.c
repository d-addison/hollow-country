// Loot receipts are committed before continuation. Never replay continuations on load.
// Native 1.30.164423: EnSystem.c GetYearMonthDay, CopyFile, FileExist, DeleteFile.
class HCHolidayTreeRow
{
    string Site;
    int GiftDayYmd;
    int Offset; // Optional v1 field: old rows decode to the original point (0).
}
class HCHolidaySleighRow
{
    string Site;
    int CrashYmd;
    int CrashHour;
    bool DeerSpawned;
    bool GiftsPlaced;
}
class HCHolidayState
{
    int Version;
    string WorldName;
    int SeasonYear;
    ref array<ref HCHolidayTreeRow> Trees = new array<ref HCHolidayTreeRow>;
    ref array<ref HCHolidaySleighRow> Sleighs = new array<ref HCHolidaySleighRow>;
}
class HCHolidaySaveJob : HCSaveJob
{
    HCHolidayStore Owner;
    override string HCName() { return "Holiday"; }
    override float HCInterval() { return 0; }
    override int HCStep()
    {
        if (!Owner) { return STEP_FAILED; }
        return Owner.HCStepSave();
    }
}
class HCHolidayStore
{
    static const string PATH = "$profile:HollowCountry/holiday.json";
    protected ref HCHolidayState m_State;
    protected ref HCHolidaySaveJob m_Job;
    protected ref HCStagedSaveImage m_Writer;
    protected bool m_Allowed = true;
    protected int m_Revision;
    protected int m_Durable;
    protected int m_Saving;
    HCHolidayState HCState() { return m_State; }
    bool HCWritable() { return m_Allowed && m_Job && !m_Job.HCFaulted; }
    bool HCDurable() { return HCWritable() && m_Durable == m_Revision; }

    protected bool HCValid(HCHolidayState state, string image)
    {
        if (!state || state.Version != 1 || state.WorldName == "" || state.SeasonYear < 1 || state.SeasonYear > 9999) { return false; }
        if (!HCJsonFields.Has(image, "Trees") || !HCJsonFields.Has(image, "Sleighs")) { return false; }
        if (!state.Trees || !state.Sleighs || state.Trees.Count() > 12 || state.Sleighs.Count() > 64) { return false; }
        map<string, bool> seen = new map<string, bool>;
        foreach (HCHolidayTreeRow tree : state.Trees)
        {
            if (!tree || !HCWorldLimits.Token(tree.Site) || seen.Contains(tree.Site)) { return false; }
            if (tree.GiftDayYmd != 0 && !HCHolidayPolicy.HCValidDay(tree.GiftDayYmd)) { return false; }
            if (tree.Offset < 0 || tree.Offset > 4) { tree.Offset = 0; }
            seen.Set(tree.Site, true);
        }
        foreach (HCHolidaySleighRow sleigh : state.Sleighs)
        {
            if (!sleigh || !HCWorldLimits.Token(sleigh.Site) || !HCHolidayPolicy.HCValidDay(sleigh.CrashYmd)) { return false; }
            if (sleigh.CrashHour < 0 || sleigh.CrashHour > 23) { return false; }
        }
        return true;
    }
    protected bool HCCopyAside(string source, string suffix)
    {
        string destination = "$profile:HollowCountry/holiday." + suffix + ".json";
        // Same recovery contract as the director: one copy attempt per rejected
        // source, retaining the primary until its replacement commits.
        if (!CopyFile(source, destination)) { m_Allowed = false; }
        if (!m_Allowed) { Print("[HC Holiday] holiday_journal_copy_failed"); }
        return m_Allowed;
    }
    void HCOpen(int seasonYear)
    {
        string world = HCWorldProfile.WorldName();
        string image;
        string error;
        string suffix = "invalid";
        HCHolidayState loaded;
        bool valid;
        if (!FileExist("$profile:HollowCountry") && !MakeDirectory("$profile:HollowCountry")) { m_Allowed = false; }
        if (FileExist(PATH))
        {
            valid = HCGroupIO.Read(PATH, 32768, image) && JsonFileLoader<HCHolidayState>.LoadData(image, loaded, error);
            if (valid) { valid = HCValid(loaded, image); }
            if (loaded && loaded.Version > 1)
            {
                suffix = "v" + loaded.Version.ToString();
                Print("[HC Holiday] holiday_journal_future");
                valid = false;
            }
            else if (valid && (loaded.WorldName != world || loaded.SeasonYear != seasonYear))
            {
                suffix = "reset-" + loaded.SeasonYear.ToString();
                Print("[HC Holiday] holiday_journal_reset");
                valid = false;
            }
            else if (!valid) { Print("[HC Holiday] holiday_journal_invalid"); }
            if (valid) { m_State = loaded; }
            else { HCCopyAside(PATH, suffix); }
        }
        if (!m_State)
        {
            m_State = new HCHolidayState;
            m_State.Version = 1;
            m_State.WorldName = world;
            m_State.SeasonYear = seasonYear;
            Print("[HC Holiday] state=fresh");
        }
        // No effect is released before the primary commits. An interrupted intent
        // can be discarded, retaining its bytes first. Never recover an older .bak.
        string temporary = PATH + ".tmp";
        if (m_Allowed && FileExist(temporary))
        {
            if (HCCopyAside(temporary, "interrupted"))
            {
                if (!DeleteFile(temporary)) { m_Allowed = false; Print("[HC Holiday] holiday_journal_copy_failed"); }
            }
        }
        if (!m_Allowed) { return; }
        m_Job = new HCHolidaySaveJob;
        m_Job.Owner = this;
        HCSaveScheduler.HCRegister(m_Job);
    }
    void HCMark()
    {
        if (!HCWritable()) { return; }
        m_Revision++;
        m_Job.HCDirty = true;
        m_Job.HCUrgent = true;
    }
    void HCPump()
    {
        if (m_Job) { HCSaveScheduler.HCPumpFallback(m_Job); }
    }
    protected int m_ResetYear;
    protected int m_ResetStage;
    protected string m_ResetAside;
    void HCRequestYear(int year)
    {
        if (!HCDurable() || year < 1 || m_ResetYear != 0) { return; }
        m_ResetYear = year;
        m_ResetStage = 0;
        m_ResetAside = "$profile:HollowCountry/holiday.reset-" + m_State.SeasonYear.ToString() + ".json";
        HCMark();
    }
    protected int HCStepReset()
    {
        if (m_ResetStage == 0)
        {
            HCSaveJob.HCOperation = "holiday_reset_probe";
            m_ResetStage = 2;
            if (!FileExist(PATH)) { m_ResetStage = 3; }
            return HCSaveJob.STEP_MORE;
        }
        if (m_ResetStage == 2)
        {
            HCSaveJob.HCOperation = "holiday_reset_copy";
            if (!CopyFile(PATH, m_ResetAside))
            {
                m_Allowed = false;
                Print("[HC Holiday] holiday_journal_copy_failed");
                return HCSaveJob.STEP_FAILED;
            }
            m_ResetStage = 3;
            return HCSaveJob.STEP_MORE;
        }
        m_State.Trees.Clear();
        m_State.Sleighs.Clear();
        m_State.SeasonYear = m_ResetYear;
        m_ResetYear = 0;
        Print("[HC Holiday] holiday_journal_reset");
        return HCSaveJob.STEP_MORE;
    }
    int HCStepSave()
    {
        if (!m_Allowed) { return HCSaveJob.STEP_FAILED; }
        if (m_ResetYear != 0) { return HCStepReset(); }
        if (!m_Writer)
        {
            HCSaveJob.HCOperation = "holiday_encode";
            string image;
            string error;
            if (!JsonFileLoader<HCHolidayState>.MakeData(m_State, image, error)) { return HCSaveJob.STEP_FAILED; }
            m_Saving = m_Revision;
            m_Writer = new HCStagedSaveImage;
            if (!m_Writer.Begin(PATH, image, 32768, false, false)) { return HCSaveJob.STEP_FAILED; }
            return HCSaveJob.STEP_MORE;
        }
        int result = m_Writer.HCStepImage();
        if (result == HCSaveJob.STEP_DONE)
        {
            m_Durable = m_Saving;
            m_Writer = null;
        }
        return result;
    }
    void HCStop()
    {
        if (!m_Job) { return; }
        if (m_Job.HCDirty || m_Job.HCInFlight) { HCSaveScheduler.HCFlush(m_Job); }
        HCSaveScheduler.HCUnregister(m_Job);
        m_Job.Owner = null;
        m_Job = null;
    }
}
