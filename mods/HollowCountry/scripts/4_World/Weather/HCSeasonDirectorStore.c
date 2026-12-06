// Regenerable director snapshot, separate from the unchanged v1 uptime store.
// Native 1.30.164423 EnSystem.c:397/525/528/531 file probes, directory, delete, copy.
// SaveImage owns the native staged IO; no synchronous saves on the gameplay tick.
class HCSeasonDirectorState
{
    int Version;
    string WorldName;
    int ResolvedPhase;
    int Source;
    int HolidayActive;
    int CoverPermille;
    int LastCoverSlot;
    int LastChangeYmd;
}

class HCSeasonDirectorSaveJob : HCSaveJob
{
    HCSeasonDirectorStore Owner;
    int CheckpointSeconds = 120;
    override string HCName() { return "SeasonDirector"; }
    override float HCInterval() { return CheckpointSeconds; }
    override int HCStep()
    {
        if (!Owner) { return HCSaveJob.STEP_FAILED; }
        return Owner.HCStepCheckpoint();
    }
}

class HCSeasonDirectorStore
{
    static const string PATH = "$profile:HollowCountry/season-director.json";
    protected ref HCSeasonDirectorState m_State;
    protected ref HCSeasonDirectorState m_Snapshot;
    protected ref HCSeasonDirectorState m_Saved;
    protected ref HCSeasonDirectorSaveJob m_Job;
    protected ref HCStagedSaveImage m_Writer;
    protected bool m_SaveAllowed = true;
    protected bool m_RetryCleanup;
    protected float m_NextCheckpoint;
    protected string m_LoadState = "fresh";

    HCSeasonDirectorState HCState() { return m_State; }
    string HCLoadState() { return m_LoadState; }

    protected bool HCValid(HCSeasonDirectorState state, string image)
    {
        if (!state || state.Version != 1 || state.WorldName == "") { return false; }
        if (!HCJsonFields.Has(image, "ResolvedPhase") || !HCJsonFields.Has(image, "Source") || !HCJsonFields.Has(image, "HolidayActive")) { return false; }
        if (!HCJsonFields.Has(image, "CoverPermille") || !HCJsonFields.Has(image, "LastCoverSlot") || !HCJsonFields.Has(image, "LastChangeYmd")) { return false; }
        if (state.ResolvedPhase < -1 || state.ResolvedPhase > 3 || state.Source < 0 || state.Source > 4) { return false; }
        if (state.HolidayActive < 0 || state.HolidayActive > 1 || state.CoverPermille < 0 || state.CoverPermille > 1000) { return false; }
        if (state.HolidayActive == 1 && (state.Source != 2 || state.ResolvedPhase != 3)) { return false; }
        if (state.Source == 2 && state.HolidayActive != 1) { return false; }
        if (state.LastCoverSlot < -1 || state.LastChangeYmd < 0) { return false; }
        if (state.LastChangeYmd != 0)
        {
            int year = state.LastChangeYmd / 10000;
            int mmdd = state.LastChangeYmd % 10000;
            if (year < 1 || year > 9999 || !HCSeasonCalendar.HCValidMMDD(mmdd)) { return false; }
        }
        return true;
    }

    // Prevent a stored world token from becoming a path. World names are data, not literals.
    protected bool HCWorldToken(string token)
    {
        if (token.Length() < 1 || token.Length() > 64) { return false; }
        string alphabet = "abcdefghijklmnopqrstuvwxyz0123456789_-";
        for (int i = 0; i < token.Length(); i++)
        {
            if (alphabet.IndexOf(token.Substring(i, 1)) < 0) { return false; }
        }
        return true;
    }

    protected bool HCCopyAside(string source, string destination)
    {
        // Copy once at boot; retain the source until a new staged image commits.
        if (FileExist(destination)) { Print("[HC Seasons] season_director_aside_kept"); return true; }
        if (CopyFile(source, destination)) { return true; }
        m_SaveAllowed = false;
        Print("[HC Seasons] director_store_copy_failed");
        return false;
    }

    void HCOpen()
    {
        string world = HCWorldProfile.WorldName();
        string image;
        string error;
        string aside = "$profile:HollowCountry/season-director.invalid.json";
        HCSeasonDirectorState loaded;
        bool valid;
        bool profileAdmitted = HCWorldProfile.ProfileAdmitted();
        if (!profileAdmitted)
        {
            m_SaveAllowed = false;
            Print("[HC Seasons] season_director_read_refused reason=profile_not_admitted");
        }
        if (profileAdmitted && !FileExist("$profile:HollowCountry") && !MakeDirectory("$profile:HollowCountry"))
        {
            m_SaveAllowed = false;
            Print("[HC Seasons] season_director_dir_failed");
        }
        if (profileAdmitted && FileExist(PATH))
        {
            bool read = HCGroupIO.Read(PATH, 2048, image);
            bool whole;
            if (read) { whole = HCGroupIO.HCLooksWholeObject(PATH, 2048); }
            valid = whole && JsonFileLoader<HCSeasonDirectorState>.LoadData(image, loaded, error);
            if (valid) { valid = HCValid(loaded, image); }
            if (loaded && loaded.Version > 1)
            {
                aside = "$profile:HollowCountry/season-director.v" + loaded.Version.ToString() + ".json";
                Print("[HC Seasons] season_director_state_future");
                valid = false;
            }
            else if (valid && loaded.WorldName != world)
            {
                if (HCWorldToken(loaded.WorldName)) { aside = "$profile:HollowCountry/season-director." + loaded.WorldName + ".json"; }
                Print("[HC Seasons] world_data_mismatch");
                valid = false;
            }
            else if (!valid) { Print("[HC Seasons] director_store_invalid"); }
            if (valid) { m_State = loaded; m_LoadState = "loaded"; }
            else { HCCopyAside(PATH, aside); m_LoadState = "recovered"; }
        }
        else if (profileAdmitted) { Print("[HC Seasons] director_store=fresh"); }
        // Primary wins: a director decision is re-derived, never replayed from a torn intent.
        string temporary = PATH + ".tmp";
        if (m_SaveAllowed && FileExist(temporary))
        {
            string interrupted = "$profile:HollowCountry/season-director.interrupted.json";
            if (HCCopyAside(temporary, interrupted))
            {
                if (!DeleteFile(temporary)) { m_SaveAllowed = false; Print("[HC Seasons] director_store_copy_failed"); }
            }
        }
        if (!m_State)
        {
            m_State = new HCSeasonDirectorState;
            m_State.Version = 1;
            m_State.WorldName = world;
            m_State.ResolvedPhase = -1;
            m_State.Source = 3;
            m_State.LastCoverSlot = -1;
        }
        if (m_LoadState == "loaded") { m_Saved = HCCopy(m_State); }
        if (!m_SaveAllowed) { return; }
        m_Job = new HCSeasonDirectorSaveJob;
        m_Job.Owner = this;
        HCSaveScheduler.HCRegister(m_Job);
    }

    protected HCSeasonDirectorState HCCopy(HCSeasonDirectorState state)
    {
        HCSeasonDirectorState copy = new HCSeasonDirectorState;
        copy.Version = state.Version;
        copy.WorldName = state.WorldName;
        copy.ResolvedPhase = state.ResolvedPhase;
        copy.Source = state.Source;
        copy.HolidayActive = state.HolidayActive;
        copy.CoverPermille = state.CoverPermille;
        copy.LastCoverSlot = state.LastCoverSlot;
        copy.LastChangeYmd = state.LastChangeYmd;
        return copy;
    }

    protected bool HCDirty()
    {
        if (!m_Saved) { return true; }
        if (m_State.ResolvedPhase != m_Saved.ResolvedPhase || m_State.Source != m_Saved.Source || m_State.HolidayActive != m_Saved.HolidayActive) { return true; }
        int difference = m_State.CoverPermille - m_Saved.CoverPermille;
        return difference >= 5 || difference <= -5;
    }

    void HCQueueCheckpoint(float now, int checkpointSeconds)
    {
        if (!m_SaveAllowed || !m_Job || now < m_NextCheckpoint || m_Job.HCInFlight) { return; }
        if (!HCDirty()) { return; }
        // Shared scheduler quarantines STEP_FAILED. Retry this regenerable snapshot at the
        // next checkpoint, keeping its memory state and clearing only our failed intent.
        if (m_Job.HCFaulted)
        {
            m_Job.HCFaulted = false;
            m_RetryCleanup = true;
            m_Writer = null;
            m_Snapshot = null;
            HCSaveScheduler.HCRegister(m_Job);
        }
        m_Job.CheckpointSeconds = checkpointSeconds;
        m_Job.HCDirty = true;
        m_NextCheckpoint = now + checkpointSeconds;
    }

    int HCStepCheckpoint()
    {
        if (!m_SaveAllowed) { return HCSaveJob.STEP_FAILED; }
        if (m_RetryCleanup)
        {
            HCSaveJob.HCOperation = "director_retry_probe";
            m_RetryCleanup = false;
            string temporary = PATH + ".tmp";
            if (FileExist(temporary)) { m_RetryDelete = true; }
            return HCSaveJob.STEP_MORE;
        }
        if (m_RetryDelete)
        {
            HCSaveJob.HCOperation = "director_retry_clear";
            m_RetryDelete = false;
            m_RetryCleanup = false;
            string failedTemporary = PATH + ".tmp";
            if (!DeleteFile(failedTemporary)) { return HCSaveJob.STEP_FAILED; }
            return HCSaveJob.STEP_MORE;
        }
        if (!m_Snapshot)
        {
            HCSaveJob.HCOperation = "snapshot";
            m_Snapshot = HCCopy(m_State);
            m_Writer = new HCStagedSaveImage;
            return HCSaveJob.STEP_MORE;
        }
        if (!m_Writer.Active())
        {
            HCSaveJob.HCOperation = "encode";
            string image;
            string error;
            if (!JsonFileLoader<HCSeasonDirectorState>.MakeData(m_Snapshot, image, error)) { return HCSaveJob.STEP_FAILED; }
            // Rejected primaries are already copied aside. No backup parser may veto recovery.
            if (!m_Writer.Begin(PATH, image, 2048, false, false)) { return HCSaveJob.STEP_FAILED; }
            return HCSaveJob.STEP_MORE;
        }
        int result = m_Writer.HCStepImage();
        if (result == HCSaveJob.STEP_DONE)
        {
            m_Saved = m_Snapshot;
            m_Snapshot = null;
        }
        return result;
    }
    protected bool m_RetryDelete;

    void HCStop()
    {
        if (!m_Job) { return; }
        if (m_Job.HCInFlight) { HCSaveScheduler.HCFlush(m_Job); }
        HCSaveScheduler.HCUnregister(m_Job);
        m_Job.Owner = null;
        m_Job = null;
    }
}
