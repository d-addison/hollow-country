// HC-51: bounded server-phase cache; no weather writes, effects, timers or IO.
// HC-27's mission control transport calls HCApplyServer ONLY after its
// server-origin/target checks. V1 has version/revision/phase; v2 adds resolved
// source, cover permille and holiday. No request or local season clock.
// Repeat the same revision/phase as a heartbeat at <=30 seconds; expire at 90.
// New revision required after conflict. Revisions never wrap within a mission.
// Client preferences/effect cleanup remain HC-27 + HCLightingClient's GRADE.
// GRADE off releases the cache; re-enable awaits a fresh server heartbeat.
// Native scripts-1.30.164289, relative paths:
// 3_Game/Global/Game.c:909-914 GetTickTime, :1125 IsDedicatedServer;
// 3_Game/gameplay.c:636 GetGame; 1_Core/proto/EnDebug.c:96 Print;
// 1_Core/proto/EnConvert.c:30 int.ToString;
// 5_Mission/mission/missionGameplay.c:102 OnInit, :266 OnMissionFinish.
// Snow look chains native WorldData.c:195-214, capped at vanilla scale 1.25.
// Runtime=PENDING: native compile and one-client/old-client transport/presentation.
class HCSeasonVisualClient
{
    protected static ref HCSeasonVisualClient s_Current;
    protected ref HCOperationalStatus m_Status = new HCOperationalStatus;
    protected int m_Revision;
    protected int m_Phase = -1;
    protected float m_ReceivedAt;
    protected bool m_Conflict;
    protected string m_LastReceipt;
    protected string m_LastSnapshot;
    protected bool m_HasV2;
    protected bool m_SeenV2;
    protected bool m_V1Pending;
    protected float m_V1At;
    protected static bool s_UsedV2;
    protected int m_TailRevision;
    protected int m_Source = -1;
    protected float m_TailAt;

    HCOperationalStatus HCGetOperationalStatus() { return m_Status; }

    // HCClientPresentation owns this cache only under the effective GRADE gate.
    void HCStart()
    {
        if (!GetGame() || GetGame().IsDedicatedServer()) { return; }
        HCSeasonVisualClient.s_Current = this;
        HCReport("off", "awaiting_server_snapshot");
    }

    void HCRejectSnapshot(bool v2 = false)
    {
        if (v2)
        {
            // Refuse only the tail; never set m_Conflict or discard v1 phase.
            m_HasV2 = false;
            m_Source = -1;
            HCPushSnow();
            HCReport("refused", "snapshot_v2_malformed");
            return;
        }
        HCRefuse("malformed_season_rpc");
    }

    void HCAcceptV2(int version, int revision, int phaseCode, int source, int cover, int holiday)
    {
        if (version != HCSeasonVisualPolicy.VERSION_V2 || revision < 1 || revision > 2000000000 || phaseCode < -1 || phaseCode > 3 || source < -1 || source > 4 || cover < 0 || cover > 1000 || holiday < 0 || holiday > 1)
        {
            HCRejectSnapshot(true);
            return;
        }
        float now = GetGame().GetTickTime();
        bool accepted = HCAccept(HCSeasonVisualPolicy.VERSION, revision, phaseCode, now, true);
        if (!accepted) { return; }
        m_SeenV2 = true;
        m_V1Pending = false;
        m_HasV2 = true;
        m_Source = source;
        m_TailRevision = revision;
        m_TailAt = now;
        HCPushSnow();
        string line = "[HC Seasons] client_snapshot=v2 phase=" + phaseCode.ToString() + " source=" + source.ToString();
        line = line + " cover=" + cover.ToString() + " holiday=" + holiday.ToString();
        HCLogSnapshot(line);
        if (!s_UsedV2)
        {
            s_UsedV2 = true;
            HCModuleReadiness.HCUse("ClientUI", "season_snapshot_v2");
        }
    }

    protected void HCLogSnapshot(string line)
    {
        if (line == m_LastSnapshot) { return; }
        m_LastSnapshot = line;
        Print("" + line);
    }

    // Called by the existing presentation update at most once per second.
    void HCUpdate()
    {
        float now = GetGame().GetTickTime();
        if (m_V1Pending && !m_SeenV2 && now - m_V1At >= 10.0)
        {
            m_V1Pending = false;
            HCLogSnapshot("[HC Seasons] client_snapshot=v1");
        }
        HCPushSnow();
    }

    void HCPushSnow()
    {
        float now = GetGame().GetTickTime();
        bool valid = m_HasV2 && !m_Conflict && m_TailRevision == m_Revision;
        if (now < m_TailAt || now - m_TailAt >= HCSeasonVisualPolicy.SNAPSHOT_TTL_SECONDS) { valid = false; }
        int source = -1;
        if (valid) { source = m_Source; }
        HCSnowLook.HCSnapshot(m_Phase, source, m_HasV2, valid);
    }

    static void HCApplyServer(int version, int revision, int phaseCode)
    {
        if (!GetGame() || GetGame().IsDedicatedServer()) { return; }
        if (!s_Current) { return; }
        s_Current.HCAccept(version, revision, phaseCode, GetGame().GetTickTime());
    }

    static string HCGetPhase()
    {
        if (!s_Current || !GetGame()) { return "unavailable"; }
        return s_Current.HCPhase(GetGame().GetTickTime());
    }

    static void HCReset()
    {
        if (s_Current) { s_Current.HCStop(); }
        s_Current = null;
        s_UsedV2 = false;
    }

    // Explicit 'now' port keeps acceptance/expiry decisions executable offline.
    // No untrusted wall clock/calendar or persisted uptime is accepted.
    bool HCAccept(int version, int revision, int phaseCode, float now, bool v2 = false)
    {
        if (version != HCSeasonVisualPolicy.VERSION || revision < 1 || revision > 2000000000)
        {
            HCRefuse("snapshot_version_revision");
            return false;
        }
        if (phaseCode < -1 || phaseCode > 3 || !(now >= 0) || !(now <= 2000000000))
        {
            HCRefuse("snapshot_bounds");
            return false;
        }
        if (revision < m_Revision) { return false; }
        if (revision == m_Revision)
        {
            if (m_Conflict) { return false; }
            if (phaseCode != m_Phase)
            {
                HCRefuse("snapshot_conflict");
                return false;
            }
            if (now < m_ReceivedAt)
            {
                HCRefuse("snapshot_clock_rollback");
                return false;
            }
        }
        m_Revision = revision;
        m_Phase = phaseCode;
        m_ReceivedAt = now;
        m_Conflict = false;
        if (phaseCode == -1) { HCReport("off", "server_off"); }
        else { HCReport("ready", "server_snapshot"); }
        HCPushSnow();
        // Preserve the first accepted v1 uptime across heartbeats. A paired
        // v2 tail cancels this evidence line before the update can emit it.
        if (!v2 && !m_SeenV2 && !m_V1Pending && m_LastSnapshot == "")
        {
            m_V1Pending = true;
            m_V1At = now;
        }
        return true;
    }

    string HCPhase(float now)
    {
        if (m_Revision == 0 || m_Conflict || m_Phase == -1) { return "unavailable"; }
        if (!(now >= m_ReceivedAt) || !(now <= 2000000000))
        {
            HCRefuse("snapshot_clock_rollback");
            return "unavailable";
        }
        if (now - m_ReceivedAt >= HCSeasonVisualPolicy.SNAPSHOT_TTL_SECONDS)
        {
            // Keep revision/phase for an identical server heartbeat to revive;
            // getters cannot start a loop or invent a new server phase.
            HCReport("off", "snapshot_expired");
            return "unavailable";
        }
        return HCSeasonVisualPolicy.HCPhaseName(m_Phase);
    }

    protected void HCRefuse(string reason)
    {
        m_Conflict = true;
        HCPushSnow();
        HCReport("refused", reason);
    }

    protected void HCReport(string state, string reason)
    {
        m_Status.HCPublish(state, reason);
        string receipt = state + ":" + reason + ":" + m_Phase.ToString();
        if (receipt == m_LastReceipt) { return; }
        m_LastReceipt = receipt;
        string phase = "unavailable";
        int count = 0;
        if (state == "ready")
        {
            phase = HCSeasonVisualPolicy.HCPhaseName(m_Phase);
            count = 1;
        }
        string line = "[HC Plan] HC-51 client_phase=" + phase + " state=" + state + " reason=" + reason;
        Print(line + " count=" + count.ToString() + " handles=0 runtime=PENDING");
    }

    void HCStop()
    {
        m_SeenV2 = false;
        m_V1Pending = false;
        m_V1At = 0.0;
        m_HasV2 = false;
        m_Source = -1;
        HCSnowLook.HCSnapshot(-1, -1, false, false);
        m_Revision = 0;
        m_Phase = -1;
        m_ReceivedAt = 0.0;
        m_Conflict = false;
        HCReport("off", "mission_stop");
        if (HCSeasonVisualClient.s_Current == this) { HCSeasonVisualClient.s_Current = null; }
    }
}
