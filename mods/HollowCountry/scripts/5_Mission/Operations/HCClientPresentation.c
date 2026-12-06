// HC-27: sole owner of HC presentation clients, including HC-51 seasons. Mission lifecycle
// is wired in HCClientPresentationMission.c; no parallel scheduler/gameplay RPC.
// Native evidence, scripts-1.30.164289 (relative paths):
// 3_Game/Global/Game.c:287,301,306 Get/SetProfileString, SaveProfile;
// :944,1118,1125 GetPlayer, IsMultiplayer, IsDedicatedServer; 3_Game/DayZGame.c:991,3144 Event_OnRPC;
// 2_GameLib/tools.c:120,122 ScriptInvoker.Insert/Remove;
// 1_Core/proto/Serializer.c:58 Read; 1_Core/proto/EnDebug.c:96 Print;
// 1_Core/proto/EnConvert.c:30 int.ToString;
// 3_Game/Entities/Object.c:517 IsAlive; PlayerBase.c:3925 IsUnconscious
// (under 4_World/Entities/ManBase). Cleanup APIs remain with their existing owners.
// HCClientPresentationServer caches/replicates operator settings; mission owns
// this coordinator. HCLightingClient consumes the same effective GRADE bit.
// Radio/cellar presentation remains under its respective owner, never purged.
// No new distances. Fixed three-slot retained cursor uses HCUnitBudget and
// HCWorkBudget. Mandatory off/death cleanup never waits for a budget slice.
// No peer/player enumeration: one local viewer guard per active frame; existing
// bounded signs-of-life query remains its owner's responsibility. Runtime=PENDING.
class HCClientPresentation
{
    static const string SNOW_PROFILE_KEY = "HollowCountrySnowLookV1";
    static const string PROFILE_KEY = "HollowCountryPresentationMaskV1";
    static const float SEASON_START_RETRY_SECONDS = 5.0;
    static const int SEASON_START_MAX_ATTEMPTS = 12;
    protected static ref HCClientPresentation s_Current;
    protected ref HCClientPresentationSettings m_Settings = new HCClientPresentationSettings;
    protected ref HCOperationalStatus m_Status = new HCOperationalStatus;
    protected ref HCUnitBudget m_Units = new HCUnitBudget;
    protected ref HCWorkBudget m_Work = new HCWorkBudget;
    // Settings and holdout RPCs are bounded control traffic, not idle feature
    // callbacks. The latter has no effect handles and no update method.
    protected ref HCSignsOfLifeSnapshotClient m_Holdouts;
    protected ref HCHints m_Hints;
    protected ref HCGradeSettingsClient m_Grade;
    protected ref HCSignsOfLifeClient m_Signs;
    protected ref HCSeasonVisualClient m_Seasons;
    protected ref HCLightingClient m_Lighting;
    protected ref HCEnvSound m_Sound;
    protected int m_LocalMask = HCClientPresentationSettings.ALL;
    protected int m_EffectiveMask;
    protected int m_Next;
    protected float m_HintElapsed;
    protected float m_SignsElapsed;
    protected float m_SoundElapsed;
    protected float m_SeasonStartElapsed;
    protected float m_SeasonUpdateElapsed;
    protected int m_SeasonStartAttempts;
    protected bool m_Stopped = true;
    protected bool m_Alive;
    protected bool m_SnowPreference = true;
    protected bool m_SnowUsed;
    protected int m_LastSnowReason = -1;
    protected string m_LastRefusal;

    // Local callers may use HCGet().HCSetPreference(key, enabled). No menu is
    // required; exact profile mask 0..15 is also supported between sessions.
    static HCClientPresentation HCGet() { return s_Current; }
    HCOperationalStatus HCGetOperationalStatus() { return m_Status; }
    int HCGetEffectiveMask() { return m_EffectiveMask; }

    void HCStart()
    {
        if (!m_Stopped || !GetGame() || GetGame().IsDedicatedServer()) { return; }
        m_Stopped = false;
        m_SeasonUpdateElapsed = 0.0;
        m_SnowUsed = false;
        m_LastSnowReason = -1;
        s_Current = this;
        HCSeasonVisualClient.HCReset();
        HCSnowLook.HCReset();
        m_Settings = new HCClientPresentationSettings;
        m_LocalMask = HCClientPresentationSettings.ALL;
        string saved;
        if (GetGame().GetProfileString(PROFILE_KEY, saved))
        {
            // Exact decimal mask only; malformed profile data fails closed.
            m_LocalMask = 0;
            bool found = false;
            int candidate = 0;
            while (candidate <= HCClientPresentationSettings.ALL)
            {
                if (saved == candidate.ToString()) { m_LocalMask = candidate; found = true; }
                candidate = candidate + 1;
            }
            if (!found) { HCRefuse("invalid_local_mask"); }
        }
        string snowSaved;
        m_SnowPreference = true;
        if (GetGame().GetProfileString(SNOW_PROFILE_KEY, snowSaved) && snowSaved == "0") { m_SnowPreference = false; }
        m_Holdouts = new HCSignsOfLifeSnapshotClient;
        DayZGame.Event_OnRPC.Insert(HCReceive);
        Print(HCV2Admission.Line("ClientPresentation", true, "HC-27", false));
        HCReport("off", "awaiting_server_settings");
        // Offline DayZDiag is a server process with a local presentation client.
        if (!GetGame().IsMultiplayer())
        {
            HCApplyServer(HCClientPresentationSettings.VERSION, 1, HCClientPresentationSettings.ALL);
        }
    }

    void HCReceive(PlayerIdentity sender, Object target, int rpcType, ParamsReadContext ctx)
    {
        if (m_Stopped || GetGame().IsDedicatedServer() || sender || target) { return; }
        if (rpcType == HCSeasonSnapshotRPC.RPC_SEASON || rpcType == HCSeasonSnapshotRPC.RPC_SEASON_V2)
        {
            HCReceiveSeason(ctx, rpcType);
            return;
        }
        if (rpcType != HCClientPresentationSettings.RPC_SETTINGS) { return; }
        int version;
        int revision;
        int mask;
        if (!ctx || !ctx.Read(version) || !ctx.Read(revision) || !ctx.Read(mask))
        {
            m_Settings.HCInvalidate();
            HCReconcile();
            HCRefuse("malformed_settings_rpc");
            return;
        }
        HCApplyServer(version, revision, mask);
    }

    protected void HCReceiveSeason(ParamsReadContext ctx, int rpcType)
    {
        if (!m_Seasons) { return; }
        int version;
        int revision;
        int phaseCode;
        bool v2 = rpcType == HCSeasonSnapshotRPC.RPC_SEASON_V2;
        if (!ctx || !ctx.Read(version) || !ctx.Read(revision) || !ctx.Read(phaseCode))
        {
            m_Seasons.HCRejectSnapshot(v2);
            return;
        }
        // A wrong v1 version keeps the old path: HCApplyServer refuses it as before.
        if (v2 && version != HCSeasonVisualPolicy.VERSION_V2)
        {
            m_Seasons.HCRejectSnapshot(true);
            return;
        }
        if (v2)
        {
            int source;
            int cover;
            int holiday;
            if (!ctx.Read(source) || !ctx.Read(cover) || !ctx.Read(holiday))
            {
                m_Seasons.HCRejectSnapshot(true);
                return;
            }
            m_Seasons.HCAcceptV2(version, revision, phaseCode, source, cover, holiday);
            return;
        }
        // Cache validates schema/revision, -1..3 bounds and conflicting repeats;
        // it logs one refusal per reason. No client requests or extrapolation.
        HCSeasonVisualClient.HCApplyServer(version, revision, phaseCode);
    }

    protected void HCStartSeasonPresentation()
    {
        if (!GetGame() || GetGame().IsDedicatedServer()) { return; }
        if (m_Seasons && m_Lighting) { return; }
        if (m_SeasonStartAttempts >= SEASON_START_MAX_ATTEMPTS) { return; }
        m_SeasonStartAttempts = m_SeasonStartAttempts + 1;
        m_SeasonStartElapsed = 0;
        Mission mission = GetGame().GetMission();
        if (mission)
        {
            if (!m_Seasons)
            {
                m_Seasons = new HCSeasonVisualClient;
                m_Seasons.HCStart();
            }
            if (!m_Lighting)
            {
                // Native 3_Game/gameplay.c:747 Mission.GetWorldLighting.
                // Never retain an inert client constructed with a null handle.
                WorldLighting lighting = mission.GetWorldLighting();
                if (lighting)
                {
                    m_Lighting = new HCLightingClient(lighting);
                    m_Lighting.Start();
                }
            }
        }
        if ((!m_Seasons || !m_Lighting) && m_SeasonStartAttempts == SEASON_START_MAX_ATTEMPTS)
        {
            Print("[HC Plan] HC-51 lighting=refused reason=LIGHTING_START_UNAVAILABLE attempts=" + SEASON_START_MAX_ATTEMPTS.ToString() + " runtime=PENDING");
        }
    }

    void HCApplyServer(int version, int revision, int mask)
    {
        if (m_Stopped) { return; }
        int result = m_Settings.HCAccept(version, revision, mask);
        if (result == 0) { return; }
        if (result > 0) { m_LastRefusal = ""; }
        HCReconcile();
        if (result < 0) { HCRefuse("unknown_or_conflicting_settings"); }
    }

    bool HCSetPreference(string key, bool enabled)
    {
        if (m_Stopped) { return false; }
        if (key == "snow_look")
        {
            m_LastRefusal = "";
            m_SnowPreference = enabled;
            HCSnowLook.HCPresentation((m_EffectiveMask & HCClientPresentationSettings.GRADE) != 0, m_SnowPreference, m_Alive);
            HCReportSnow();
            string savedSnow = "0";
            if (enabled) { savedSnow = "1"; }
            GetGame().SetProfileString(SNOW_PROFILE_KEY, savedSnow);
            GetGame().SaveProfile();
            return true;
        }
        int bit = HCClientPresentationSettings.HCBit(key);
        if (bit < 0) { HCRefuse("unknown_setting"); return false; }
        m_LastRefusal = "";
        int previous = m_LocalMask;
        m_LocalMask = m_LocalMask & (HCClientPresentationSettings.ALL - bit);
        if (enabled) { m_LocalMask = m_LocalMask | bit; }
        if (m_LocalMask == previous) { return true; }
        // Disable effects before synchronous native profile persistence.
        HCReconcile();
        GetGame().SetProfileString(PROFILE_KEY, m_LocalMask.ToString());
        GetGame().SaveProfile();
        return true;
    }

    protected void HCReconcile()
    {
        int desired = m_Settings.HCEffective(m_LocalMask);
        if (m_Stopped) { desired = 0; }
        // Four fixed owners, no world scan. Stop before releasing every owner.
        if ((desired & HCClientPresentationSettings.HINTS) == 0)
        {
            if (m_Hints) { m_Hints.Stop(); m_Hints = null; }
        }
        else if (!m_Hints) { m_Hints = new HCHints; }
        if ((desired & HCClientPresentationSettings.GRADE) == 0)
        {
            if (m_Grade) { m_Grade.Stop(); m_Grade = null; }
            if (m_Lighting) { m_Lighting.Stop(); m_Lighting = null; }
            if (m_Seasons) { m_Seasons.HCStop(); m_Seasons = null; }
            m_SeasonStartAttempts = 0;
            m_SeasonStartElapsed = 0;
        }
        else
        {
            if (!m_Grade) { m_Grade = new HCGradeSettingsClient; m_Grade.Start(); }
            HCStartSeasonPresentation();
        }
        if ((desired & HCClientPresentationSettings.SIGNS) == 0)
        {
            if (m_Signs) { m_Signs.Stop(); m_Signs = null; }
        }
        else if (!m_Signs) { m_Signs = new HCSignsOfLifeClient; }
        if ((desired & HCClientPresentationSettings.AMBIENT) == 0)
        {
            if (m_Sound) { m_Sound.Stop(); m_Sound = null; }
        }
        else if (!m_Sound) { m_Sound = new HCEnvSound; }
        m_EffectiveMask = desired;
        HCSnowLook.HCPresentation((desired & HCClientPresentationSettings.GRADE) != 0, m_SnowPreference, m_Alive);
        HCReportSnow();
        m_Next = 0;
        m_HintElapsed = 0;
        m_SignsElapsed = 0;
        m_SoundElapsed = 0;
        string state = "off";
        if (desired != 0) { state = "on"; }
        HCReport(state, "effective_settings");
    }

    void HCUpdate(float timeslice, bool allowInput)
    {
        // No owner callbacks, native queries, clock reads, saves or scans off.
        if (m_Stopped) { return; }
        if (m_Seasons && timeslice > 0.0)
        {
            m_SeasonUpdateElapsed = m_SeasonUpdateElapsed + timeslice;
            if (m_SeasonUpdateElapsed >= 1.0)
            {
                m_SeasonUpdateElapsed = 0.0;
                m_Seasons.HCUpdate();
            }
        }
        HCReportSnow();
        if (m_EffectiveMask == 0) { return; }
        if ((m_EffectiveMask & HCClientPresentationSettings.GRADE) != 0 && (!m_Seasons || !m_Lighting) && m_SeasonStartAttempts < SEASON_START_MAX_ATTEMPTS)
        {
            if (timeslice > 0.0 && timeslice <= SEASON_START_RETRY_SECONDS)
            {
                m_SeasonStartElapsed = m_SeasonStartElapsed + timeslice;
                if (m_SeasonStartElapsed >= SEASON_START_RETRY_SECONDS) { HCStartSeasonPresentation(); }
            }
        }
        PlayerBase viewer = PlayerBase.Cast(GetGame().GetPlayer());
        if (!viewer || !viewer.IsAlive() || viewer.IsUnconscious())
        {
            if (m_Alive)
            {
                if (m_Grade) { m_Grade.Stop(); }
                if (m_Signs) { m_Signs.Clear(); }
                if (m_Sound) { m_Sound.StopSound(); }
            }
            m_Alive = false;
            HCSnowLook.HCPresentation((m_EffectiveMask & HCClientPresentationSettings.GRADE) != 0, m_SnowPreference, false);
            HCReportSnow();
            m_HintElapsed = 0;
            m_SignsElapsed = 0;
            m_SoundElapsed = 0;
            return;
        }
        m_Alive = true;
        HCSnowLook.HCPresentation((m_EffectiveMask & HCClientPresentationSettings.GRADE) != 0, m_SnowPreference, true);
        HCReportSnow();
        if (!m_SnowUsed && HCSnowLook.HCApplied())
        {
            m_SnowUsed = true;
            HCModuleReadiness.HCUse("ClientUI", "snow_look_applied");
        }
        // Preserve each active owner's elapsed time when its lane yields.
        if (m_Hints) { m_HintElapsed = m_HintElapsed + timeslice; }
        if (m_Signs) { m_SignsElapsed = m_SignsElapsed + timeslice; }
        if (m_Sound) { m_SoundElapsed = m_SoundElapsed + timeslice; }
        // LocalPress is an edge: sample grade every live frame before any lane
        // can yield on the cooperative 4 ms budget.
        if (m_Grade) { m_Grade.Update(timeslice, allowInput); }
        m_Units.HCReset(3);
        m_Work.HCReset(3, 4);
        int examined = 0;
        while (examined < 3 && m_Units.HCTake(1) && m_Work.HCContinue())
        {
            int lane = m_Next;
            m_Next = m_Next + 1;
            if (m_Next >= 3) { m_Next = 0; }
            examined = examined + 1;
            if (lane == 0 && m_Hints) { m_Hints.Update(m_HintElapsed); m_HintElapsed = 0; }
            if (lane == 1 && m_Signs) { m_Signs.HCTickEffects(m_SignsElapsed); m_SignsElapsed = 0; }
            if (lane == 2 && m_Sound) { m_Sound.Update(m_SoundElapsed); m_SoundElapsed = 0; }
        }
    }

    protected void HCReportSnow()
    {
        int reason = HCSnowLook.HCReason();
        if (reason == m_LastSnowReason) { return; }
        m_LastSnowReason = reason;
        string code = "stopped";
        if (reason == 1) { code = "dead"; }
        if (reason == 2) { code = "grade_off"; }
        if (reason == 3) { code = "pref_off"; }
        if (reason == 4) { code = "snapshot_v1"; }
        if (reason == 5) { code = "snapshot_expired"; }
        if (reason == 6) { code = "not_winter"; }
        if (reason == 7) { code = "no_snowfall"; }
        if (reason == 8) { code = "active"; }
        string state = "off";
        if (reason == 8) { state = "on"; }
        Print("[HC Seasons] client_snow_look=" + state + " reason=" + code);
    }

    int HCHandleCount()
    {
        int count = 0;
        if (m_Grade) { count = count + m_Grade.HCHandleCount(); }
        if (m_Signs) { count = count + m_Signs.HCHandleCount(); }
        if (m_Sound) { count = count + m_Sound.HCHandleCount(); }
        return count;
    }

    protected void HCReport(string state, string reason)
    {
        string health = state;
        if (state == "on") { health = "ready"; }
        m_Status.HCPublish(health, reason);
        int handles = HCHandleCount();
        string line = "[HC Plan] HC-27 presentation=" + state + " handles=" + handles.ToString() + " off_callbacks=0";
        Print(line + " reason=" + reason + " runtime=PENDING");
    }

    protected void HCRefuse(string reason)
    {
        m_Status.HCPublish("refused", reason);
        if (reason == m_LastRefusal) { return; }
        m_LastRefusal = reason;
        HCReport("refused", reason);
    }

    void HCStop()
    {
        if (m_Stopped) { return; }
        m_Stopped = true;
        DayZGame.Event_OnRPC.Remove(HCReceive);
        HCReconcile();
        if (m_Holdouts) { m_Holdouts.Stop(); m_Holdouts = null; }
        HCSeasonVisualClient.HCReset();
        HCSnowLook.HCReset();
        HCReportSnow();
        m_Alive = false;
        m_Settings = new HCClientPresentationSettings;
        if (s_Current == this) { s_Current = null; }
    }
}
