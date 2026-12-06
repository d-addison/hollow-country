// W5 #122. Per core tick: at most ONE Describe (<=64 emitted points, <=8
// routes of <=64 vertices); cursor over <=24 contributors. Every configured interval begin
// a new cycle (default 300 s); captured rows encode/promote in cooperative
// TickCount slices (<=1024 points/128 routes, <=1MiB JSON).
// Off: no arrays, contributors, file I/O or Describe calls allocated by module.
// Native scripts-1.30.164289: 3_Game/Global/Game.c:914 GetTickTime, :931
// GetWorld, :1120 IsServer; world name via HCWorldProfile (3_Game); Global/World.c:28 GetDate.
// 1_Core/proto/EnSystem.c:397,525 FileExist/MakeDirectory;
// EnScript.c:380,407 Count/Insert; EnString.c:171,199 ToLower/Length;
// EnConvert.c:30 int.ToString; EnDebug.c:96 Print; gameplay.c:636 GetGame.
// Reuses HCGroupClock.CalendarUtc, HCRecoveryGate and HCGroupIO (shape-checked open):
// native JSON 3_Game/tools/JsonFileLoader.c:85 MakeData; native file sequence
// EnSystem.c:417,425,443,462,528,531 Open/Read/Close/FPrint/Delete/CopyFile.
// No installed rename API: verified temp/backup/copy is NOT atomic rename.
class HCDebugSnapshotModule : HCModule
{
    static const string PATH = "$profile:HollowCountry/debug/snapshot.json";
    static const int MAX_BYTES = 1048576;
    protected bool m_Running;
    protected string m_Refusal;
    protected ref HCOperationalStatus m_Operational = new HCOperationalStatus;
    protected bool m_AdmissionPrinted;
    protected bool m_Logged;
    protected float m_Elapsed;
    protected float m_LastLog;
    protected ref HCDebugSnapshot m_Snapshot;
    protected bool m_Captured;
    protected ref HCWorkBudget m_CaptureBudget = new HCWorkBudget;
    protected ref HCPerfSnapshotSave m_Save;
    protected ref HCPerfBootBudget m_SaveBudget = new HCPerfBootBudget;
    protected ref array<ref HCDebugContributor> m_Builtins;
    protected bool m_SaveScheduled;
    protected ref HCStepTimer m_Steps = new HCStepTimer("DebugSnapshot");
    protected int m_CaptureStep;
    protected int m_EncodeStep;
    protected int m_BeginStep;
    protected int m_IoStep;
    protected bool m_StepsDefined;

    override string GetName() { return "DebugSnapshot"; }

    // Wave 16: ready = contributors registered and the snapshot tick running; a world/date/store fault reports why.
    override HCOperationalStatus HCGetOperationalStatus()
    {
        HCModuleReadiness.HCDerive(m_Operational, m_Running, m_Refusal, "", "snapshot_contributors_registered");
        return m_Operational;
    }
    override bool IsEnabled(HCSettings settings) { return settings && settings.EnableDebugSnapshot; }

    override void OnStart(HCSettings settings)
    {
        if (!IsEnabled(settings) || m_Running) { return; }
        if (!GetGame() || !GetGame().IsServer()) { return; }
        m_Refusal = "";
        if (!m_StepsDefined)
        {
            m_CaptureStep = m_Steps.HCDefine("capture");
            m_EncodeStep = m_Steps.HCDefine("encode");
            m_BeginStep = m_Steps.HCDefine("image_begin");
            m_IoStep = m_Steps.HCDefine("image_io");
            m_StepsDefined = true;
        }
        if (!m_AdmissionPrinted)
        {
            Print(HCV2Admission.Line("DebugSnapshot", true, "W5-122", false));
            m_AdmissionPrinted = true;
            Print("[HC DebugSnapshot] reason=row_cursor action=bounded_capture source_rows_per_tick=4 spatial_rows_per_tick=16 target_ms=" + HCPerfConfig.HCGet().SliceMs.ToString() + " runtime=PENDING");
        }
        // Map-agnostic: the snapshot is world-neutral and labelled with HCWorldProfile.WorldName()
        // by HCPerfSnapshotSave; only an unresolved world refuses.
        string worldName = HCWorldProfile.WorldName();
        if (worldName == "") { HCRefuse(); return; }
        if (!HCOpenExport(PATH)) { HCRefuse(); return; }
        m_Builtins = new array<ref HCDebugContributor>;
        HCDebugPlayersContributor players = new HCDebugPlayersContributor;
        HCKeep(players);
        HCKeep(new HCDebugCampSitesContributor);
        HCKeep(new HCDebugDeadDropsContributor);
        HCKeep(new HCDebugSheltersContributor);
        HCKeep(new HCDebugEventsContributor);
        HCKeep(new HCDebugLeadsContributor(players));
        HCKeep(new HCDebugMaterializerCandidatesContributor);
        HCKeep(new HCDebugLeadLedgerContributor);
        HCKeep(new HCDebugScenesContributor);
        HCKeep(new HCDebugPickersContributor);
        HCKeep(new HCDebugGroupPinsContributor);
        HCKeep(new HCDebugProposalsContributor);
        HCConflictDebugContributor conflicts = new HCConflictDebugContributor;
        HCKeep(conflicts);
        m_Elapsed = 0;
        m_Running = true;
    }

    protected void HCKeep(HCDebugContributor contributor)
    {
        m_Builtins.Insert(contributor);
        HCDebugSnapshot.HCRegister(contributor);
    }

    // #322: snapshot.json is a write-only diagnostic export, rewritten every
    // cycle by the custom staged encoder, so it never round-trips through
    // JsonFileLoader<HCDebugDocument>. HCV2ThreatStore.CanOpen recovers by that
    // typed parse, refused whole .tmp/.bak images after a crash mid-write and
    // left the module refused for good. A shape check (HCGroupIO, the same
    // torn-file test the stores use) is enough here: promote a whole .tmp, else
    // a whole .bak, else let the next cycle regenerate. A torn primary is kept
    // as .torn; no gameplay state depends on this file.
    protected bool HCOpenExport(string path)
    {
        if (!HCRecoveryGate.HCAllowRead(path)) { return false; }
        if (!FileExist("$profile:HollowCountry") && !MakeDirectory("$profile:HollowCountry")) { return false; }
        string root = "$profile:HollowCountry/debug";
        if (!FileExist(root) && !MakeDirectory(root)) { return false; }
        string tmp = path + ".tmp";
        string bak = path + ".bak";
        bool hasTmp = FileExist(tmp);
        bool hasBak = FileExist(bak);
        bool primaryWhole = FileExist(path) && HCGroupIO.HCLooksWholeObject(path, MAX_BYTES);
        if (!hasTmp && (primaryWhole || !hasBak)) { return true; }
        string action = "dropped_unpromoted_tmp";
        if (!primaryWhole)
        {
            if (FileExist(path))
            {
                CopyFile(path, path + ".torn");
                if (!DeleteFile(path)) { return false; }
            }
            if (hasTmp && HCGroupIO.HCLooksWholeObject(tmp, MAX_BYTES) && CopyFile(tmp, path)) { action = "promoted_tmp"; }
            else if (hasBak && HCGroupIO.HCLooksWholeObject(bak, MAX_BYTES) && CopyFile(bak, path)) { action = "restored_bak"; }
            else
            {
                action = "regenerate";
                if (hasBak && !DeleteFile(bak)) { return false; }
            }
        }
        if (hasTmp && !DeleteFile(tmp)) { return false; }
        Print("[HC Store] crash_recovery file=snapshot.json action=" + action + " scope=debug_export runtime=PENDING");
        return true;
    }

    protected void HCRefuse(bool retrySnapshot = false)
    {
        if (retrySnapshot)
        {
            // The failed writer drained its handles, or registration failed before any image step.
            if (m_SaveScheduled) { HCSaveScheduler.HCUnregister(m_Save); }
            m_SaveScheduled = false;
            m_Save = null;
            m_Snapshot = null;
            m_Captured = false;
            Print("[HC DebugSnapshot] reason=snapshot_store_fault action=retry_next_cycle");
            return;
        }
        Print("[HollowCountry] debug snapshot disabled: world/date/store fault; preserve snapshot.json, .tmp and .bak");
        OnStop();
        m_Refusal = "world_date_or_store_fault";
    }

    protected int HCWorldTime()
    {
        int year;
        int month;
        int day;
        int hour;
        int minute;
        GetGame().GetWorld().GetDate(year, month, day, hour, minute);
        return HCGroupClock.CalendarUtc(year, month, day, hour, minute, 0);
    }

    override void OnTick(float deltaTime)
    {
        if (!m_Running || !(deltaTime > 0)) { return; }
        int started = TickCount(0);
        int step = m_CaptureStep;
        string label = "capture";
        if (m_Save)
        {
            step = m_EncodeStep;
            label = "encode";
            if (m_Save.HCPhase() == 4) { step = m_BeginStep; label = "image_begin"; }
            else if (m_Save.HCPhase() >= 5) { step = m_IoStep; label = "image_io"; }
        }
        bool scheduled = m_SaveScheduled;
        HCAdvance(deltaTime);
        // Registered image steps time their actual frame dispatch, rather than this poll.
        if (scheduled) { return; }
        int ticks = TickCount(started);
        m_Steps.HCAdd(step, ticks);
        m_Steps.HCItem(label, ticks);
        m_Steps.HCEndTick(ticks);
    }

    protected void HCAdvance(float deltaTime)
    {
        if (!m_Running || !(deltaTime > 0)) { return; }
        m_Elapsed += deltaTime;
        m_SaveBudget.HCFrame(deltaTime);
        // Keep cadence independent of capture/save duration; do not queue images.
        if (m_Elapsed >= HCPerfConfig.HCGet().DebugSnapshotIntervalSeconds && m_Snapshot)
        {
            m_Elapsed = 0;
            Print("[HC DebugSnapshot] reason=cadence_busy action=skip");
        }
        // Individual JSON rows and verified file phases resume under the shared
        // slice target. Native calls cannot be interrupted; acceptance is pending.
        if (m_Save)
        {
            if (m_SaveScheduled)
            {
                if (m_Save.HCFaulted) { HCSaveScheduler.HCUnregister(m_Save); m_Save = null; m_SaveScheduled = false; HCRefuse(true); return; }
                if (!m_Save.HCDirty && !m_Save.HCInFlight) { HCFinishSave(); }
                return;
            }
            // Registration happens on the tick AFTER Begin, even if WorldSaves ticks later.
            if (m_Save.HCPhase() >= 5 && m_Save.HCLargeImage())
            {
                HCSaveScheduler.HCRegister(m_Save);
                if (!HCPerfConfig.HCGet().EnableSharedSaves || !HCSaveScheduler.HCRegistered(m_Save))
                {
                    HCSaveScheduler.HCUnregister(m_Save);
                    HCRefuse(true);
                    return;
                }
                m_Save.HCFrameTiming(m_Steps, m_IoStep);
                m_SaveScheduled = true;
                return;
            }
            // Encoding keeps its existing row/time budget, but cannot cross into Begin.
            int result = HCSaveJob.STEP_MORE;
            if (m_Save.HCPhase() < 4)
            {
                m_SaveBudget.HCReset(HCDebugSnapshot.MAX_CONTRIBUTOR_POINTS, HCPerfConfig.HCGet().SliceMs);
                while (m_Save.HCPhase() < 4 && m_SaveBudget.HCContinue())
                {
                    result = m_Save.HCStep();
                    HCReached.Mark("debug_snapshot.save_step");
                    if (result != HCSaveJob.STEP_MORE) { break; }
                }
            }
            else
            {
                // Begin (phase 4) and each subsequent image stage take separate ticks.
                result = m_Save.HCStep();
                HCReached.Mark("debug_snapshot.save_step");
            }
            if (result == HCSaveJob.STEP_FAILED) { m_Save = null; HCRefuse(true); return; }
            if (result == HCSaveJob.STEP_DONE) { HCFinishSave(); }
            return;
        }
        // One capture-lifecycle step per tick, including creation and bind.
        // HCCaptureNext separately limits source rows to four and route vertices
        // to sixteen through HCWorkBudget; never loop over contributors here.
        m_CaptureBudget.HCReset(1, HCPerfConfig.HCGet().SliceMs);
        if (!m_CaptureBudget.HCContinue()) { return; }
        if (!m_Snapshot)
        {
            if (m_Elapsed < HCPerfConfig.HCGet().DebugSnapshotIntervalSeconds) { return; }
            m_Elapsed = 0;
            int worldTime = HCWorldTime();
            if (worldTime < 0) { HCRefuse(); return; }
            m_Snapshot = new HCDebugSnapshot(worldTime);
            m_Captured = false;
            return;
        }
        // Keep final capture rows separate from save allocation and HCBind.
        if (!m_Captured)
        {
            m_Captured = m_Snapshot.HCCaptureNext();
            return;
        }
        m_Save = new HCPerfSnapshotSave;
        m_Save.HCBind(PATH, m_Snapshot.HCDocument(), MAX_BYTES);
    }

    protected void HCFinishSave()
    {
        if (m_SaveScheduled) { HCSaveScheduler.HCUnregister(m_Save); }
        m_SaveScheduled = false;
        HCReportSaved(m_Save.HCBytes());
        m_Save = null;
        m_Snapshot = null;
    }

    protected void HCReportSaved(int bytes)
    {
        float now = GetGame().GetTickTime();
        if (!m_Logged || now - m_LastLog >= 600)
        {
            Print("[HollowCountry] debug snapshot points=" + m_Snapshot.HCPointCount().ToString() + " routes=" + m_Snapshot.HCRouteCount().ToString() + " bytes=" + bytes.ToString());
            HCModuleReadiness.HCUse("DebugSnapshot", "snapshot_saved");
            m_LastLog = now;
            m_Logged = true;
        }
    }

    override void OnStop()
    {
        m_Running = false;
        // Once intent exists, complete it before discarding the document. Before
        // intent, dropping this read-only diagnostic capture cannot lose world state.
        if (m_Save && m_Save.HCNeedsFlush() && !HCSaveScheduler.HCFlush(m_Save))
        {
            m_Refusal = "snapshot_shutdown_store_fault";
            Print("[HC PerfControl] DebugSnapshot shutdown save failed; preserve intent runtime=PENDING");
        }
        if (m_SaveScheduled) { HCSaveScheduler.HCUnregister(m_Save); }
        m_SaveScheduled = false;
        m_Save = null;
        m_Snapshot = null;
        m_Captured = false;
        if (m_Builtins)
        {
            for (int index = 0; index < m_Builtins.Count(); index++)
            {
                HCDebugSnapshot.HCUnregister(m_Builtins[index]);
            }
        }
        m_Builtins = null;
    }
}

modded class HCModuleRegistry
{
    override void RegisterModules()
    {
        super.RegisterModules();
        Register(new HCDebugSnapshotModule);
    }
}
