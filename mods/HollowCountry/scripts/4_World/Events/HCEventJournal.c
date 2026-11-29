// Fixed private profile directory, owned immutable triples, bounded enumeration.
// Readback does not promise fsync/power-loss atomicity. Incomplete highest
// revision can be discarded only after the immediately prior commit validates.
class HCEventJournalIO
{
    protected string m_Root = "$profile:HollowCountry/Events/state";
    protected string m_Refusal;
    // Names the directory in the refusal line; subclasses set their own (reward ledger).
    protected string m_Label = "journal directory";
    // Last directory refusal; the log line prints once per reason change (Names/Start are boot-time).
    string Refusal() { return m_Refusal; }
    bool HCRefuse(string reason)
    {
        if (m_Refusal != reason)
        {
            m_Refusal = reason;
            Print("[HC Events] " + m_Label + " refused reason=" + reason);
        }
        return false;
    }
    // Directory availability is probed until it succeeds (three FileExist/MakeDirectory
    // calls), then remembered. A failed probe is never cached: it retries at most once
    // per HC_PROBE_RETRY_SECONDS, so one transient failure cannot disable a journal
    // until restart and a persistent one cannot probe every call. A directory that
    // disappears later still fails the file operation that needs it, and the staged
    // journal save probes the same three directories again on every save.
    static const float HC_PROBE_RETRY_SECONDS = 30.0;
    protected bool m_Probed;
    protected float m_ProbeRetryAt;
    bool Ensure()
    {
        if (!m_Probed)
        {
            float now = GetGame().GetTickTime();
            if (now >= m_ProbeRetryAt)
            {
                if (HCProbeDirectories()) { m_Probed = true; }
                else { m_ProbeRetryAt = now + HC_PROBE_RETRY_SECONDS; }
            }
        }
        return m_Probed;
    }
    protected bool HCProbeDirectories()
    {
        if (!FileExist("$profile:HollowCountry") && !MakeDirectory("$profile:HollowCountry")) { return HCRefuse("profile_directory_unavailable"); }
        if (!FileExist("$profile:HollowCountry/Events") && !MakeDirectory("$profile:HollowCountry/Events")) { return HCRefuse("events_directory_unavailable"); }
        if (!FileExist(m_Root) && !MakeDirectory(m_Root)) { return HCRefuse("state_directory_unavailable"); }
        return true;
    }
    array<string> Names()
    {
        if (!Ensure()) return null;
        array<string> names = new array<string>();
        string name;
        FileAttr attributes;
        FindFileHandle handle = FindFile(m_Root + "/*", name, attributes, FindFileFlags.ALL);
        if (!handle) return names;
        bool more = name != "";
        while (more)
        {
            if (name != "." && name != "..")
            {
                if (attributes == FileAttr.DIRECTORY || names.Count() >= 27)
                {
                    CloseFindFile(handle);
                    return null;
                }
                names.Insert(name);
            }
            more = FindNextFile(handle, name, attributes);
        }
        CloseFindFile(handle);
        return names;
    }
    string HCPath(string name) { return m_Root + "/" + name; }
    bool Exists(string name) { return FileExist(m_Root + "/" + name); }
    protected int m_ReadCount;
    int HCReadCount() { return m_ReadCount; }
    string Read(string name, int limit)
    {
        string text;
        FileHandle handle = OpenFile(m_Root + "/" + name, FileMode.READ);
        m_ReadCount = -1;
        if (!handle) return "";
        int count = ReadFile(handle, text, limit + 1);
        m_ReadCount = count;
        CloseFile(handle);
        if (count < 1 || text.Length() != count || count > limit) return "";
        return text;
    }
    bool WriteNew(string name, string text, int limit)
    {
        if (Exists(name) || text.Length() < 1 || text.Length() > limit) return false;
        FileHandle handle = OpenFile(m_Root + "/" + name, FileMode.WRITE);
        if (!handle) return false;
        FPrint(handle, text);
        CloseFile(handle);
        return Read(name, limit) == text;
    }
    // Copy every surviving top-revision file before deleting any of them.
    // The torn set is the three immutable files of one revision. One directory
    // Events/torn/<revision>-<stamp> serves every attempt for that revision: the stamp
    // is persisted with the attempt counter (Events/torn/attempt-<revision>.txt, text
    // "<attempts> <stamp>"), so a failing boot never leaves a new directory behind and a
    // reused revision number's earlier crash still gets its own directory. A copy is
    // verified by byte count (the copy's ReadFile count equals the original's) and by
    // text only when the original read as a whole string: a torn file that holds NUL
    // bytes (zero-filled tail after power loss), a file over the read cap and an empty
    // file are all byte-count cases. Nothing is deleted until every present file is
    // verified as copied. While the attempt counter is below HC_TORN_ATTEMPTS a failed
    // copy leaves the files in place and the next boot retries. From the last attempt
    // on (or when the counter itself cannot be written) the journal repairs itself: a
    // verified copy is still kept when possible, and a file that failed to copy is
    // deleted only when the caller proved it already-torn data (provable[i] = 1: a
    // strict prefix of the intent, or an incomplete image of an uncommitted revision).
    // Files are removed commit first, then image, then intent, so a crash between two
    // removals always leaves a top revision without a commit, which Load treats as torn.
    // A file that cannot be removed at all (the host denies the delete) keeps the top
    // revision on disk; the journal save admission then refuses and the runtime start
    // names torn_preservation_failed. The files stay in place and the reason is logged.
    static const int HC_TORN_ATTEMPTS = 3;
    protected string m_TornDirectory;
    protected string m_TornReason;
    string HCTornDirectory() { return m_TornDirectory; }
    string HCTornReason() { return m_TornReason; }
    protected bool HCTornFail(string reason)
    {
        m_TornReason = reason;
        Print("[HC Events] torn preservation skipped reason=" + reason + " files=kept_in_place");
        return false;
    }
    protected string HCTornAttemptPath(int revision)
    {
        return "$profile:HollowCountry/Events/torn/attempt-" + revision.ToString() + ".txt";
    }
    // Attempts recorded for this revision (0 = none) and the stamp of its directory.
    // An unreadable or malformed record (a crash inside HCTornRecord, a zero-filled tail) leaves
    // one more copy attempt before the repair, so it can neither skip the grace nor hold it back.
    protected int HCTornAttempts(int revision, out string stamp)
    {
        stamp = "";
        string path = HCTornAttemptPath(revision);
        if (!FileExist(path)) { return 0; }
        FileHandle handle = OpenFile(path, FileMode.READ);
        if (!handle) { return HC_TORN_ATTEMPTS - 1; }
        string text;
        int count = ReadFile(handle, text, 64);
        CloseFile(handle);
        int space = text.IndexOf(" ");
        if (count < 3 || text.Length() != count || space < 1) { return HC_TORN_ATTEMPTS - 1; }
        string number = text.Substring(0, space);
        string tail = text.Substring(space + 1, text.Length() - space - 1);
        int attempts = number.ToInt();
        if (attempts < 1 || attempts.ToString() != number || tail.Length() < 1 || tail.Length() > 12 || tail.ToInt().ToString() != tail) { return HC_TORN_ATTEMPTS - 1; }
        stamp = tail;
        return attempts;
    }
    protected bool HCTornRecord(int revision, int attempts, string stamp)
    {
        string path = HCTornAttemptPath(revision);
        if (FileExist(path) && !DeleteFile(path)) { return false; }
        FileHandle handle = OpenFile(path, FileMode.WRITE);
        if (!handle) { return false; }
        FPrint(handle, attempts.ToString() + " " + stamp);
        CloseFile(handle);
        return FileExist(path);
    }
    // Copies one torn file and verifies it by byte count before the original may go.
    protected bool HCTornCopy(string name, string copy)
    {
        string original = Read(name, 4194304);
        int originalCount = HCReadCount();
        if (originalCount < 0) { return false; }
        // An earlier attempt's copy that already verifies is kept: a later retry never deletes the
        // only good copy before its own copy succeeds.
        if (FileExist(copy) && HCTornCopyMatches(copy, original, originalCount)) { return true; }
        if (FileExist(copy) && !DeleteFile(copy)) { return false; }
        if (!CopyFile(HCPath(name), copy) || !FileExist(copy)) { return false; }
        return HCTornCopyMatches(copy, original, originalCount);
    }
    protected bool HCTornCopyMatches(string copy, string original, int originalCount)
    {
        FileHandle handle = OpenFile(copy, FileMode.READ);
        if (!handle) { return false; }
        string actual;
        actual = "";
        int count = ReadFile(handle, actual, 4194305);
        CloseFile(handle);
        if (count != originalCount) { return false; }
        if (original.Length() == originalCount && actual != original) { return false; }
        return true;
    }
    bool PreserveTorn(array<string> names, int revision, array<int> provable)
    {
        m_TornDirectory = "";
        m_TornReason = "";
        if (!names || !provable || names.Count() > 3 || provable.Count() != names.Count()) { return HCTornFail("torn_copy_failed"); }
        string root = "$profile:HollowCountry/Events/torn";
        bool rootReady = FileExist(root) || MakeDirectory(root);
        string stamp;
        int before = 0;
        if (rootReady) { before = HCTornAttempts(revision, stamp); }
        bool exhausted = !rootReady || before >= HC_TORN_ATTEMPTS;
        if (stamp == "") { stamp = HCGroupClock.Utc().ToString(); }
        if (rootReady && !HCTornRecord(revision, before + 1, stamp)) { exhausted = true; }
        string leaf = revision.ToString() + "-" + stamp;
        string target = root + "/" + leaf;
        bool targetReady = rootReady && (FileExist(target) || MakeDirectory(target));
        // Per file: 0 = present and not copied, 1 = copied and verified, 2 = absent.
        array<int> status = new array<int>;
        int kept = 0;
        for (int index = 0; index < 3 && index < names.Count(); index++)
        {
            int state = 2;
            if (Exists(names[index]))
            {
                state = 0;
                if (targetReady && HCTornCopy(names[index], target + "/" + names[index]))
                {
                    state = 1;
                    kept = kept + 1;
                }
            }
            status.Insert(state);
        }
        string reason = "";
        bool discarded = false;
        for (int check = 0; check < status.Count(); check++)
        {
            if (status[check] != 0) { continue; }
            if (!exhausted) { reason = "torn_copy_failed"; }
            else if (provable[check] != 1) { reason = "torn_unpreservable_kept"; }
            else { discarded = true; }
        }
        if (reason != "") { return HCTornFail(reason); }
        // The record goes before the removals: a crash between them must not leave a
        // stale counter that a later torn revision of the same number would reuse.
        if (FileExist(HCTornAttemptPath(revision))) { DeleteFile(HCTornAttemptPath(revision)); }
        bool removeFailed = false;
        for (int last = status.Count() - 1; last >= 0 && !removeFailed; last--)
        {
            string obsolete = names[last];
            if (Exists(obsolete) && !Remove(obsolete)) { removeFailed = true; }
        }
        if (removeFailed)
        {
            HCTornRecord(revision, before + 1, stamp);
            return HCTornFail("torn_remove_failed");
        }
        if (kept > 0) { m_TornDirectory = "Events/torn/" + leaf; }
        else { m_TornDirectory = "none"; }
        if (exhausted && (discarded || kept < 1)) { m_TornReason = "self_repaired_after_" + before.ToString() + "_attempts"; }
        return true;
    }
    bool Remove(string name) { return DeleteFile(m_Root + "/" + name); }
}
class HCEventCodec
{
    string Encode(HCEventRuntimeState state)
    {
        string text;
        string error;
        if (!JsonFileLoader<HCEventRuntimeState>.MakeData(state, text, error, false)) return "";
        return text;
    }
    HCEventRuntimeState Decode(string text)
    {
        HCEventRuntimeState state;
        string error;
        if (!JsonFileLoader<HCEventRuntimeState>.LoadData(text, state, error)) return null;
        return state;
    }
    string EncodeReceipt(HCEventJournalReceipt receipt)
    {
        string text;
        string error;
        if (!JsonFileLoader<HCEventJournalReceipt>.MakeData(receipt, text, error, false)) return "";
        return text;
    }
    HCEventJournalReceipt Receipt(string text)
    {
        HCEventJournalReceipt receipt;
        string error;
        if (!JsonFileLoader<HCEventJournalReceipt>.LoadData(text, receipt, error)) return null;
        return receipt;
    }
    int Digest(string text) { return text.Hash(); }
}
// Immutable journal admission is staged too: the shared BeginNew otherwise
// probes both filenames in the caller's journal_write_intent stage. A fresh
// instance owns exactly one file; all streaming/readback stays in the core writer.
modded class HCStagedSaveImage
{
    // Scoped replacement stores stream the already-verified predecessor and
    // frozen candidate through a second core writer in CREATE mode. Each core
    // step opens, transfers <=4096 bytes, or closes one file. No whole-file copy.
    // These private targets are admitted by the outer writer: the backup may be
    // truncated only while primary + verified pending survive, and primary only
    // after backup readback. The pending name remains until outer verification.
    protected ref HCStagedSaveImage m_BoundedWriter;

    override int HCAbort()
    {
        m_Failed = true;
        return HCStepBoundedImage();
    }

    int HCStepBoundedImage()
    {
        if (m_BoundedWriter && (m_Failed || !Active() || !HCRecoveryGate.HCAllowWrite(m_Path)))
        {
            int aborted = m_BoundedWriter.HCAbort();
            if (aborted == HCSaveJob.STEP_MORE) { return aborted; }
            m_BoundedWriter = null;
            return HCFail();
        }
        if (m_Failed || m_CheckPrior || !Active() || !HCRecoveryGate.HCAllowWrite(m_Path)) { return HCStepImage(); }
        if (m_Phase == 2 && m_PriorUnchanged) { return HCStepImage(); }
        bool backupCopy = m_Phase == 2 && m_Backup && m_PrimaryKnown && m_PrimaryExists;
        if (backupCopy && m_BackupStage == 1 && !m_BackupExists)
        {
            m_BackupStage = 2;
            return HCSaveJob.STEP_MORE;
        }
        backupCopy = backupCopy && m_BackupStage == 2;
        bool primaryCopy = m_Phase == 3;
        if (!backupCopy && !primaryCopy) { return HCStepImage(); }
        if (!m_BoundedWriter)
        {
            string target = m_Path;
            string text = m_Text;
            if (backupCopy) { target += ".bak"; text = m_ExpectedPrior; }
            // All scoped replacement owners supply exact committed bytes.
            // Never rotate a backup from an unknown predecessor.
            if (text == "") { return HCFail(); }
            m_BoundedWriter = new HCStagedSaveImage;
            if (!m_BoundedWriter.HCPrepareJournal(target, text, m_Limit)) { m_BoundedWriter = null; return HCFail(); }
            return HCSaveJob.STEP_MORE;
        }
        int result = m_BoundedWriter.HCStepImage();
        if (result == HCSaveJob.STEP_FAILED) { m_BoundedWriter = null; return HCFail(); }
        if (result == HCSaveJob.STEP_MORE) { return result; }
        m_BoundedWriter = null;
        HCClose();
        // Child CREATE already verified these exact predecessor bytes. Skip
        // the duplicate outer read_backup; primary is still untouched here.
        if (backupCopy) { m_PriorChunks.Clear(); m_PriorBytes = 0; m_Phase = 3; }
        // CREATE already read back the primary: no duplicate outer readback.
        else { m_PrimaryExists = true; m_Phase = 5; }
        return HCSaveJob.STEP_MORE;
    }

    bool HCPrepareJournal(string path, string text, int limit)
    {
        if (Active() || m_Failed || limit < 1 || limit > HCGroupIO.HC_RAW_READ_CAP) { return false; }
        if (text.Length() < 1 || text.Length() > limit || !HCRecoveryGate.HCAllowWrite(path)) { return false; }
        m_Path = path;
        m_Temporary = path + ".tmp";
        m_Text = text;
        m_Limit = limit;
        m_Mode = HC_IMAGE_CREATE;
        m_CheckPrior = false;
        m_Backup = false;
        m_Phase = 0;
        m_TmpClosed = false;
        m_SettleDefers = 0;
        return true;
    }
}

class HCEventJournal : HCEventPersistence
{
    protected ref HCEventJournalIO m_IO;
    protected ref HCEventCodec m_Codec;
    protected ref HCEventSettings m_Settings;
    protected int m_Latest = 0;
    protected bool m_TornUnpreserved = false;
    protected string m_Image;
    protected string m_Receipt;
    protected string m_World;
    protected bool m_Fault = false;

    void HCEventJournal(HCEventSettings settings)
    {
        m_Settings = settings;
        m_IO = new HCEventJournalIO;
        m_Codec = new HCEventCodec;
    }
    // True when the last Load found a torn top revision and could not preserve it.
    bool HCTornUnpreserved() { return m_TornUnpreserved; }
    bool Fault()
    {
        m_Fault = true;
        Print("[HC Events] immutable journal fault; preserve files, explicit recovery required");
        return false;
    }
    string Name(string prefix, int revision)
    {
        return prefix + revision.ToString() + ".json";
    }
    int RevisionInName(string name, string prefix)
    {
        int start = prefix.Length();
        int count = name.Length() - start - 5;
        if (name.IndexOf(prefix) != 0 || count < 1 || count > 9)
        {
            return 0;
        }
        string number = name.Substring(start, count);
        int revision = number.ToInt();
        if (revision < 1 || revision >= 1000000000 || Name(prefix, revision) != name)
        {
            return 0;
        }
        return revision;
    }
    int Highest()
    {
        array<string> names = m_IO.Names();
        if (!names || names.Count() > 27)
        {
            Fault();
            return -1;
        }
        int highest = 0;
        foreach (string name : names)
        {
            int revision = RevisionInName(name, "intent-");
            if (revision == 0)
            {
                revision = RevisionInName(name, "image-");
            }
            if (revision == 0)
            {
                revision = RevisionInName(name, "commit-");
            }
            if (revision == 0)
            {
                Fault();
                return -1;
            }
            highest = Math.Max(highest, revision);
        }
        return highest;
    }
    override HCEventRuntimeState Load(string world)
    {
        if (m_Fault || !HCEventRuntimePolicy.SettingsValid(m_Settings) || !HCEventDirector.TextValid(world, 96))
        {
            return null;
        }
        m_World = world;
        m_TornUnpreserved = false;
        int latest = Highest();
        if (latest < 0)
        {
            return null;
        }
        m_Latest = latest;
        if (latest == 0)
        {
            m_Image = "";
            m_Receipt = "";
            HCEventRuntimeState fresh = new HCEventRuntimeState;
            fresh.Director = HCEventDirector.Initialize(world, "empty-journal");
            return fresh;
        }
        string intent = m_IO.Read(Name("intent-", latest), 2048);
        string commit = m_IO.Read(Name("commit-", latest), 2048);
        int commitCount = m_IO.HCReadCount();
        bool commitExists = m_IO.Exists(Name("commit-", latest));
        if (commitExists && (commitCount < 0 || commitCount > 2048)) { Fault(); return null; }
        // Only an absent commit or a strict prefix of its intent is torn. A prefix may hold NUL
        // bytes (a zero-filled tail after power loss): Read then returns a shorter string than
        // the byte count, which is the same torn commit, never a fault.
        // Present, complete but mismatched receipts/images must fault in HCLoadRevision.
        // A commit whose byte count reaches its intent's length is never a prefix: a complete but
        // zero-filled commit of a hash-valid revision faults instead of rolling back.
        bool torn = !commitExists;
        if (!torn && commitCount < intent.Length() && commit.Length() < intent.Length() && (commit == "" || intent.IndexOf(commit) == 0)) { torn = true; }
        if (!torn && commit.Length() != commitCount) { Fault(); return null; }
        int loaded = latest;
        if (torn) { loaded--; }
        if (loaded < 1) { Fault(); return null; }
        HCEventRuntimeState state = HCLoadRevision(loaded, world);
        if (!state) { Fault(); return null; }
        if (torn)
        {
            array<string> names = new array<string>;
            names.Insert(Name("intent-", latest));
            names.Insert(Name("image-", latest));
            names.Insert(Name("commit-", latest));
            // 1 = already-torn data that may be dropped when every copy attempt failed: the commit
            // (absent or a strict prefix of its intent), an intent with no image beside it, and an
            // image shorter than its receipt's length. A complete uncommitted candidate is never
            // provable and is only removed after a verified copy.
            array<int> provable = new array<int>;
            bool imagePresent = m_IO.Exists(Name("image-", latest));
            int intentProof = 0;
            if (!imagePresent) { intentProof = 1; }
            int imageProof = 0;
            if (imagePresent)
            {
                HCEventJournalReceipt tornReceipt = m_Codec.Receipt(intent);
                string tornImage = m_IO.Read(Name("image-", latest), m_Settings.MaxStoreBytes);
                int tornImageCount = m_IO.HCReadCount();
                if (tornReceipt && tornReceipt.Revision == latest && tornImageCount >= 0 && tornImageCount < tornReceipt.Length) { imageProof = 1; }
            }
            provable.Insert(intentProof);
            provable.Insert(imageProof);
            provable.Insert(1);
            if (m_IO.PreserveTorn(names, latest, provable))
            {
                string recoveredNote = "";
                if (m_IO.HCTornReason() != "") { recoveredNote = " reason=" + m_IO.HCTornReason(); }
                Print("[HC Events] journal recovered torn_revision=" + latest.ToString() + " loaded=" + loaded.ToString() + " preserved=" + m_IO.HCTornDirectory() + recoveredNote);
            }
            else
            {
                // Evidence stays in place; the journal still loads its committed revision,
                // but saves cannot pass the torn revision number: the runtime refuses to
                // start with reason=torn_preservation_failed. The attempt counter in
                // Events/torn moves the next boots toward the self-repair path.
                m_TornUnpreserved = true;
                Print("[HC Events] journal recovered torn_revision=" + latest.ToString() + " loaded=" + loaded.ToString() + " preserved=none reason=" + m_IO.HCTornReason());
            }
        }
        m_Latest = loaded;
        // Normalize legacy eight-revision journals too. Seven retained triples
        // plus all three new files = 24 entries, even before prune stages 10..12.
        // A crash during pruning only removes old files; it cannot raise this bound.
        array<string> retained = m_IO.Names();
        if (!retained) { Fault(); return null; }
        // Names() admits at most 27 entries, so three blocks of nine cover every
        // retained name; the nest is a constant bound, not a configured one.
        for (int block = 0; block < 3; block++)
        {
            for (int slot = 0; slot < 9; slot++)
            {
                int position = block * 9 + slot;
                if (position >= retained.Count()) { break; }
                string retainedName = retained[position];
                int revision = RevisionInName(retainedName, "intent-");
                if (revision == 0) { revision = RevisionInName(retainedName, "image-"); }
                if (revision == 0) { revision = RevisionInName(retainedName, "commit-"); }
                if (revision > 0 && revision <= loaded - 7 && !m_IO.Remove(retainedName)) { Fault(); return null; }
            }
        }
        return state;
    }
    // No recursive fallback: the predecessor must pass every original check.
    protected HCEventRuntimeState HCLoadRevision(int revision, string world)
    {
        string intent = m_IO.Read(Name("intent-", revision), 2048);
        string commit = m_IO.Read(Name("commit-", revision), 2048);
        if (intent == "" || intent != commit) { return null; }
        HCEventJournalReceipt receipt = m_Codec.Receipt(intent);
        if (!receipt || receipt.Version != 1 || receipt.Revision != revision || receipt.WorldName != world) { return null; }
        string image = m_IO.Read(Name("image-", revision), m_Settings.MaxStoreBytes);
        if (image == "" || receipt.Length != image.Length() || receipt.Hash != m_Codec.Digest(image)) { return null; }
        HCEventRuntimeState state = m_Codec.Decode(image);
        if (!HCEventRuntimePolicy.StateValid(state) || state.Revision != revision || state.Director.WorldName != world)
        {
            Print("[HC Events] journal schema/state admission failed; preserve image, no reset or fallback");
            return null;
        }
        m_Image = image;
        m_Receipt = intent;
        return state;
    }
    override HCEventRuntimeState Clone(HCEventRuntimeState state)
    {
        if (!state)
        {
            return null;
        }
        return m_Codec.Decode(m_Codec.Encode(state));
    }
    // Maintenance continuation: no revision becomes visible before commit readback.
    // Existing mutation/ingress barriers can drain this same continuation synchronously.
    protected ref HCEventRuntimeState m_Pending;
    protected ref HCStagedSaveImage m_Writer;
    protected int m_CreateAdmission;
    protected int m_SaveStage = -1;
    protected string m_NextImage;
    protected string m_NextReceipt;
    protected ref array<string> m_EncodePages = new array<string>;
    protected int m_EncodeBytes;
    protected int m_JoinCursor;
    protected ref HCStepTimer m_SaveTimer;
    void HCSetSaveTimer(HCStepTimer timer) { m_SaveTimer = timer; }
    protected void HCMeasured(string stage, int started)
    {
        if (m_SaveTimer) { m_SaveTimer.HCItem(stage, TickCount(started)); }
    }
    protected int m_EncodeCursor;
    protected int m_EncodePhase;
    protected bool m_CheckOpen;
    protected int m_CheckOffset;
    protected FileHandle m_CheckHandle;
    protected bool m_CheckFailed;
    protected bool m_CheckFinished;
    protected FindFileHandle m_InventoryHandle;
    protected int m_InventoryStage;
    protected int m_DirectoryStage;
    protected bool m_PruneChecked;
    protected int m_InventoryCount;
    protected int m_InventoryHighest;
    protected bool m_InventoryFailed;
    protected string m_InventoryName;
    protected FileAttr m_InventoryAttributes;
    protected string m_NativeOperation = "none";
    // The three directories were verified (or created) by this journal's earlier save. Cleared by
    // any stage failure and by an inventory that cannot open, so a directory that vanished is
    // probed and re-created again before the next enumeration.
    protected bool m_DirectoriesKnown;
    // Slowest single save step since the last [HC Events] journal_step_max line.
    static const float HC_STEP_MAX_PRINT_SECONDS = 300.0;
    protected int m_StepMaxMs;
    protected string m_StepMaxStage;
    protected string m_StepMaxOperation;
    protected int m_StepMaxRevision;
    protected float m_StepMaxPrintAt;
    protected float m_StepSlowPrintAt;
    int HCPendingRevision()
    {
        if (!m_Pending) { return m_Latest; }
        return m_Pending.Revision;
    }
    // Names the native operation of the slowest journal step: one line per boot first, then per five
    // minutes. The step is one native call (script cannot split it), so this is the attribution.
    // TickCount returns performance-counter ticks, not milliseconds. One shared validated rate
    // (HCWorkBudget.HCTicksPerMs) converts; an unusable rate yields 0 so no false slow step is printed.
    // A measured step is at least 1 ms so the once-per-boot attribution line still prints.
    static int HCTicksToMs(int ticks)
    {
        float rate = HCWorkBudget.HCTicksPerMs();
        if (ticks <= 0 || !(rate > 0)) { return 0; }
        float ms = Math.Round((float)ticks / rate);
        if (ms < 1) { return 1; }
        return (int)ms;
    }
    void HCNoteStep(string stage, int ms, int revision)
    {
        if (ms > m_StepMaxMs)
        {
            m_StepMaxMs = ms;
            m_StepMaxStage = stage;
            m_StepMaxOperation = m_NativeOperation;
            m_StepMaxRevision = revision;
        }
        float now = GetGame().GetTickTime();
        if (m_StepMaxPrintAt <= 0) { m_StepMaxPrintAt = now + HC_STEP_MAX_PRINT_SECONDS; }
        bool slow = m_StepMaxMs >= 20 && now >= m_StepSlowPrintAt;
        if ((now < m_StepMaxPrintAt && !slow) || m_StepMaxMs < 1) { return; }
        m_StepSlowPrintAt = now + 60.0;
        Print("[HC Events] journal_step_max stage=" + m_StepMaxStage + " op=" + m_StepMaxOperation + " ms=" + m_StepMaxMs.ToString() + " revision=" + m_StepMaxRevision.ToString());
        m_StepMaxMs = 0;
        m_StepMaxPrintAt = now + HC_STEP_MAX_PRINT_SECONDS;
    }
    // Completion bookkeeping and failure cleanup do not request an extra yield.
    // The runtime also requires >=1 ms measured cost; drains ignore this hint.
    bool HCYieldRequested()
    {
        return m_NativeOperation != "none" && m_NativeOperation.IndexOf("_done") < 0 && m_NativeOperation.IndexOf("failed_close_") != 0;
    }
    string HCNativeOperation() { return m_NativeOperation; }
    string HCStageName()
    {
        if (m_SaveStage == 0) { return "journal_validate"; }
        if (m_SaveStage == 1) { return "journal_inventory"; }
        if (m_SaveStage == 2) { return "journal_prior_image"; }
        if (m_SaveStage == 3) { return "journal_prior_intent"; }
        if (m_SaveStage == 4) { return "journal_prior_commit"; }
        if (m_SaveStage == 5) { return "journal_encode"; }
        if (m_SaveStage == 6) { return "journal_receipt"; }
        if (m_SaveStage == 7) { return "journal_write_intent"; }
        if (m_SaveStage == 8) { return "journal_write_image"; }
        if (m_SaveStage == 9) { return "journal_write_commit"; }
        if (m_SaveStage == 10) { return "journal_prune_intent"; }
        if (m_SaveStage == 11) { return "journal_prune_image"; }
        if (m_SaveStage == 12) { return "journal_prune_commit"; }
        return "journal_publish";
    }

    bool HCBeginSave(HCEventRuntimeState state)
    {
        if (m_Fault || m_SaveStage >= 0 || !state) { return false; }
        m_Pending = state;
        m_SaveStage = 0;
        m_InventoryStage = 0;
        m_EncodeCursor = 0;
        m_EncodePhase = 0;
        m_EncodePages.Clear();
        m_EncodeBytes = 0;
        m_JoinCursor = 0;
        m_NextImage = "";
        m_DirectoryStage = 0;
        if (m_DirectoriesKnown) { m_DirectoryStage = 6; }
        m_PruneChecked = false;
        m_InventoryCount = 0;
        m_InventoryHighest = 0;
        m_InventoryFailed = false;
        return true;
    }

    void ~HCEventJournal() { HCCloseHandles(); }

    protected void HCCloseHandles()
    {
        if (m_CheckOpen) { CloseFile(m_CheckHandle); m_CheckOpen = false; }
        if (m_InventoryStage == 1 || m_InventoryStage == 2)
        {
            CloseFindFile(m_InventoryHandle);
            m_InventoryStage = 3;
        }
    }

    protected int HCStageFault()
    {
        m_DirectoriesKnown = false;
        HCCloseHandles();
        m_EncodePages.Clear();
        m_Writer = null;
        m_Pending = null;
        m_SaveStage = -1;
        Fault();
        return HCSaveJob.STEP_FAILED;
    }

    // Preserve Ensure's parent/state recreation semantics before enumeration.
    // Probe and mkdir have separate steps so their native costs stay attributable.
    protected int HCCheckDirectory()
    {
        string directory = "$profile:HollowCountry";
        string reason = "profile_directory_unavailable";
        if (m_DirectoryStage >= 2) { directory = "$profile:HollowCountry/Events"; reason = "events_directory_unavailable"; }
        if (m_DirectoryStage >= 4) { directory = "$profile:HollowCountry/Events/state"; reason = "state_directory_unavailable"; }
        if (m_DirectoryStage % 2 == 0)
        {
            m_NativeOperation = "exist";
            if (FileExist(directory)) { m_DirectoryStage += 2; }
            else { m_DirectoryStage++; }
        }
        else
        {
            m_NativeOperation = "mkdir";
            if (!MakeDirectory(directory)) { m_IO.HCRefuse(reason); return HCSaveJob.STEP_FAILED; }
            m_DirectoryStage++;
        }
        return HCSaveJob.STEP_MORE;
    }

    // As in Names, an unavailable search is empty; prior checks/writes still
    // fail closed if committed files disappeared. Each enumeration call is a step.
    protected int HCCheckInventory()
    {
        if (m_DirectoryStage < 6) { return HCCheckDirectory(); }
        if (m_InventoryStage == 0)
        {
            m_NativeOperation = "find_open";
            m_InventoryHandle = FindFile(m_IO.HCPath("*"), m_InventoryName, m_InventoryAttributes, FindFileFlags.ALL);
            m_InventoryStage = 1;
            if (m_InventoryHandle) { m_DirectoriesKnown = true; }
            else
            {
                m_InventoryStage = 3;
                // A remembered directory that no longer opens is probed and re-created once
                // before the save fails.
                if (m_DirectoriesKnown)
                {
                    m_DirectoriesKnown = false;
                    m_DirectoryStage = 0;
                    m_InventoryStage = 0;
                }
            }
            return HCSaveJob.STEP_MORE;
        }
        if (m_InventoryStage == 1)
        {
            if (m_InventoryName != "" && m_InventoryName != "." && m_InventoryName != "..")
            {
                int revision = RevisionInName(m_InventoryName, "intent-");
                if (revision == 0) { revision = RevisionInName(m_InventoryName, "image-"); }
                if (revision == 0) { revision = RevisionInName(m_InventoryName, "commit-"); }
                m_InventoryCount++;
                if (m_InventoryAttributes == FileAttr.DIRECTORY || m_InventoryCount > 27 || revision == 0) { m_InventoryFailed = true; }
                m_InventoryHighest = Math.Max(m_InventoryHighest, revision);
            }
            if (m_InventoryFailed || m_InventoryName == "") { m_InventoryStage = 2; }
            else
            {
                m_NativeOperation = "find_next";
                if (!FindNextFile(m_InventoryHandle, m_InventoryName, m_InventoryAttributes)) { m_InventoryStage = 2; }
                return HCSaveJob.STEP_MORE;
            }
        }
        if (m_InventoryStage == 2)
        {
            m_NativeOperation = "find_close";
            CloseFindFile(m_InventoryHandle);
            m_InventoryStage = 3;
            return HCSaveJob.STEP_MORE;
        }
        if (m_InventoryFailed || m_InventoryHighest != m_Latest) { return HCSaveJob.STEP_FAILED; }
        return HCSaveJob.STEP_DONE;
    }

    // Open, each <=4096-byte read (including EOF), and close are separate
    // steps. Failed comparisons close on the next step before reporting failure.
    protected int HCCheckPrior(string name, string expected)
    {
        // Consumed on entry, as in HCStagedSaveImage.HCStepImage: a native open of a
        // just-committed file runs only as the first stage of a scheduler dispatch.
        int dispatchStage = HCSaveJob.HCDispatchStage;
        HCSaveJob.HCDispatchStage = 0;
        if (!m_CheckOpen)
        {
            if (dispatchStage > 1)
            {
                m_NativeOperation = "open_read_deferred";
                HCSaveJob.HCYieldDispatch = true;
                HCSaveJob.HCOpenDeferred = HCSaveJob.HCOpenDeferred + 1;
                return HCSaveJob.STEP_MORE;
            }
            m_NativeOperation = "open_read";
            m_CheckHandle = OpenFile(m_IO.HCPath(name), FileMode.READ);
            if (!m_CheckHandle) { return HCSaveJob.STEP_FAILED; }
            m_CheckOpen = true;
            m_CheckOffset = 0;
            m_CheckFailed = false;
            m_CheckFinished = false;
            return HCSaveJob.STEP_MORE;
        }
        if (m_CheckFinished)
        {
            m_NativeOperation = "close_read";
            CloseFile(m_CheckHandle);
            m_CheckOpen = false;
            if (m_CheckFailed) { return HCSaveJob.STEP_FAILED; }
            return HCSaveJob.STEP_DONE;
        }
        m_NativeOperation = "read";
        string piece;
        int count = ReadFile(m_CheckHandle, piece, HCStagedSaveImage.HC_CHUNK_BYTES);
        if (count < 0 || count != piece.Length() || m_CheckOffset + count > expected.Length()) { m_CheckFailed = true; }
        else if (count == 0)
        {
            if (m_CheckOffset != expected.Length() || m_CheckOffset < 1) { m_CheckFailed = true; }
            m_CheckFinished = true;
        }
        else
        {
            if (piece != expected.Substring(m_CheckOffset, count)) { m_CheckFailed = true; }
            m_CheckOffset += count;
        }
        if (m_CheckFailed) { m_CheckFinished = true; }
        return HCSaveJob.STEP_MORE;
    }

    // Encoding pages preserve the old object/array schema. StateValid bounds
    // records/runs to 32, participants to 6, sessions to 33 and tokens/run to 1.
    // Header <=33 strings of <=96 bytes (+ world/session); <=32768 encoded bytes.
    // Record <=6 participants + definition/session strings; <=8192 encoded bytes.
    // Run raw string sum <=2048, <=16384 encoded bytes (6x JSON escape + fields).
    // Check raw inputs BEFORE MakeData; oversized candidates never write files.
    // Balanced assembly/hash operate on <=819456 bytes, further limited by MaxStoreBytes.
    // Hash() has no incremental API: schema-1 receipts require the exact native
    // full-image hash. It stays a separate measured step; no <=5 ms claim until
    // the lead measures this cap. Native disk latency is likewise indivisible.
    protected int HCEncodePage()
    {
        int started = TickCount(0);
        int result = HCEncodePageInner();
        HCMeasured("journal_encode_page", started);
        return result;
    }

    // Native string.Join itself uses +=. Pairwise merge copies each byte at
    // most ceil(log2(67)) times instead of recopying the growing whole image
    // on every row. One pair (<=MaxStoreBytes) per assembly step; schema intact.
    protected int HCEncodePageInner()
    {
        string piece;
        string error;
        if (m_EncodePhase == 0)
        {
            HCEventState director = m_Pending.Director;
            HCEventJournalDirectorHeader header = new HCEventJournalDirectorHeader;
            header.Version = director.Version;
            header.WorldName = director.WorldName;
            header.Session = director.Session;
            header.LastNow = director.LastNow;
            header.NextId = director.NextId;
            header.PrunedThrough = director.PrunedThrough;
            header.SessionGeneration = director.SessionGeneration;
            header.Sessions = director.Sessions;
            if (!JsonFileLoader<HCEventJournalDirectorHeader>.MakeData(header, piece, error, false)) { return HCSaveJob.STEP_FAILED; }
            if (piece.Length() < 2 || piece.Length() > 32768) { return HCSaveJob.STEP_FAILED; }
            if (piece.Substring(piece.Length() - 1, 1) != "}") { return HCSaveJob.STEP_FAILED; }
            string prefix = "{\"Version\":" + m_Pending.Version.ToString() + ",\"Revision\":" + m_Pending.Revision.ToString() + ",\"Director\":";
            piece = prefix + piece.Substring(0, piece.Length() - 1) + ",\"Records\":[";
            m_EncodePhase = 1;
        }
        else if (m_EncodePhase == 1)
        {
            if (m_EncodeCursor < m_Pending.Director.Records.Count())
            {
                if (!JsonFileLoader<HCEventRecord>.MakeData(m_Pending.Director.Records[m_EncodeCursor], piece, error, false)) { return HCSaveJob.STEP_FAILED; }
                if (piece.Length() < 1 || piece.Length() > 8192) { return HCSaveJob.STEP_FAILED; }
                if (m_EncodeCursor > 0) { piece = "," + piece; }
                m_EncodeCursor++;
            }
            else
            {
                piece = "]},\"Runs\":[";
                m_EncodeCursor = 0;
                m_EncodePhase = 2;
            }
        }
        else if (m_EncodePhase == 2)
        {
            if (m_EncodeCursor < m_Pending.Runs.Count())
            {
                HCEventRun run = m_Pending.Runs[m_EncodeCursor];
                HCEventMission mission = run.Objective;
                // ItemClass can be irrelevant to some families, whose policy
                // does not bound it. Refuse a huge candidate without encoding it.
                int rawBytes = run.Lease.Length() + mission.Id.Length() + mission.SiteId.Length() + mission.WorldName.Length();
                rawBytes += mission.ItemClass.Length() + mission.ContainerClass.Length() + mission.AnchorClass.Length();
                if (run.Tokens.Count() > 0) { rawBytes += run.Tokens[0].Length(); }
                if (rawBytes > 2048) { return HCSaveJob.STEP_FAILED; }
                if (!JsonFileLoader<HCEventRun>.MakeData(run, piece, error, false)) { return HCSaveJob.STEP_FAILED; }
                if (piece.Length() < 1 || piece.Length() > 16384) { return HCSaveJob.STEP_FAILED; }
                if (m_EncodeCursor > 0) { piece = "," + piece; }
                m_EncodeCursor++;
            }
            else
            {
                piece = "]}";
                m_EncodePhase = 3;
            }
        }
        else
        {
            int pageCount = m_EncodePages.Count();
            if (pageCount == 1)
            {
                m_NextImage = m_EncodePages[0];
                m_EncodePages.Clear();
                return HCSaveJob.STEP_DONE;
            }
            int right = m_JoinCursor + 1;
            string joined = m_EncodePages[m_JoinCursor];
            if (right < pageCount) { joined = joined + m_EncodePages[right]; }
            m_EncodePages[m_JoinCursor / 2] = joined;
            m_JoinCursor += 2;
            if (m_JoinCursor >= pageCount)
            {
                m_EncodePages.Resize((pageCount + 1) / 2);
                m_JoinCursor = 0;
            }
            return HCSaveJob.STEP_MORE;
        }
        m_EncodeBytes += piece.Length();
        if (m_EncodeBytes > m_Settings.MaxStoreBytes) { return HCSaveJob.STEP_FAILED; }
        m_EncodePages.Insert(piece);
        return HCSaveJob.STEP_MORE;
    }

    int HCStepSave()
    {
        m_NativeOperation = "none";
        if (m_Fault || m_SaveStage < 0 || !m_Pending) { return HCStageFault(); }
        int result = HCSaveJob.STEP_DONE;
        if (m_SaveStage == 0)
        {
            if (!HCEventRuntimePolicy.StateValid(m_Pending) || m_Pending.Director.WorldName != m_World || m_Pending.Revision != m_Latest + 1) { return HCStageFault(); }
        }
        else if (m_SaveStage == 1)
        {
            result = HCCheckInventory();
        }
        else if (m_SaveStage >= 2 && m_SaveStage <= 4 && m_Latest > 0)
        {
            string prefix = "image-";
            string expected = m_Image;
            if (m_SaveStage == 3) { prefix = "intent-"; expected = m_Receipt; }
            if (m_SaveStage == 4) { prefix = "commit-"; expected = m_Receipt; }
            result = HCCheckPrior(Name(prefix, m_Latest), expected);
        }
        else if (m_SaveStage == 5)
        {
            result = HCEncodePage();
            if (result == HCSaveJob.STEP_FAILED || m_NextImage.Length() > m_Settings.MaxStoreBytes)
            {
                // No files written yet: refuse this candidate, retain the committed journal.
                m_EncodePages.Clear();
                m_NextImage = "";
                m_NextReceipt = "";
                m_Pending = null;
                m_SaveStage = -1;
                Print("[HC Events] journal candidate refused reason=encode_page_bound; committed revision retained");
                return HCSaveJob.STEP_FAILED;
            }
        }
        else if (m_SaveStage == 6)
        {
            HCEventJournalReceipt receipt = new HCEventJournalReceipt;
            receipt.Revision = m_Pending.Revision;
            receipt.WorldName = m_World;
            receipt.Length = m_NextImage.Length();
            int digestStarted = TickCount(0);
            receipt.Hash = m_Codec.Digest(m_NextImage);
            HCMeasured("journal_digest", digestStarted);
            m_NextReceipt = m_Codec.EncodeReceipt(receipt);
        }
        else if (m_SaveStage >= 7 && m_SaveStage <= 9)
        {
            if (!m_Writer)
            {
                string writePrefix = "intent-";
                string text = m_NextReceipt;
                int limit = 2048;
                if (m_SaveStage == 8) { writePrefix = "image-"; text = m_NextImage; limit = m_Settings.MaxStoreBytes; }
                if (m_SaveStage == 9) { writePrefix = "commit-"; }
                m_CreateAdmission = 0;
                m_Writer = new HCStagedSaveImage;
                if (!m_Writer.HCPrepareJournal(m_IO.HCPath(Name(writePrefix, m_Pending.Revision)), text, limit)) { return HCStageFault(); }
                return HCSaveJob.STEP_MORE;
            }
            if (m_CreateAdmission < 2)
            {
                string admissionPrefix = "intent-";
                if (m_SaveStage == 8) { admissionPrefix = "image-"; }
                if (m_SaveStage == 9) { admissionPrefix = "commit-"; }
                string admissionName = Name(admissionPrefix, m_Pending.Revision);
                m_NativeOperation = "check_target";
                if (m_CreateAdmission == 0) { admissionName += ".tmp"; m_NativeOperation = "check_temporary"; }
                m_CreateAdmission++;
                if (m_IO.Exists(admissionName)) { return HCStageFault(); }
                return HCSaveJob.STEP_MORE;
            }
            HCSaveJob.HCOperation = "none";
            result = m_Writer.HCStepImage();
            m_NativeOperation = HCSaveJob.HCOperation;
            if (result == HCSaveJob.STEP_DONE) { m_Writer = null; }
        }
        else if (m_SaveStage >= 10 && m_SaveStage <= 12)
        {
            int old = m_Pending.Revision - 7;
            if (old > 0)
            {
                string oldPrefix = "intent-";
                if (m_SaveStage == 11) { oldPrefix = "image-"; }
                if (m_SaveStage == 12) { oldPrefix = "commit-"; }
                string obsolete = Name(oldPrefix, old);
                if (!m_PruneChecked)
                {
                    m_NativeOperation = "exist";
                    if (m_IO.Exists(obsolete))
                    {
                        m_PruneChecked = true;
                        return HCSaveJob.STEP_MORE;
                    }
                }
                else
                {
                    m_NativeOperation = "delete";
                    if (!m_IO.Remove(obsolete)) { return HCStageFault(); }
                }
                m_PruneChecked = false;
            }
        }
        else if (m_SaveStage == 13)
        {
            m_Latest = m_Pending.Revision;
            m_Image = m_NextImage;
            m_Receipt = m_NextReceipt;
            m_NextImage = "";
            m_NextReceipt = "";
            m_Pending = null;
            m_SaveStage = -1;
            return HCSaveJob.STEP_DONE;
        }
        if (result == HCSaveJob.STEP_FAILED) { return HCStageFault(); }
        if (result == HCSaveJob.STEP_DONE) { m_SaveStage++; }
        return HCSaveJob.STEP_MORE;
    }

    override bool Save(HCEventRuntimeState state)
    {
        // Startup and ingress barriers drain the very same continuation; routine
        // maintenance calls HCStepSave through HCEventJournalSaveJob.
        if (!HCBeginSave(state)) { return false; }
        int result = HCSaveJob.STEP_MORE;
        int steps = 0;
        // Three immutable images, prior verification, inventory and prune stages.
        while (result == HCSaveJob.STEP_MORE && steps < 3 * HCStagedSaveImage.HC_MAX_STAGES + 128)
        {
            result = HCStepSave();
            steps++;
        }
        if (result == HCSaveJob.STEP_MORE) { HCStageFault(); }
        return result == HCSaveJob.STEP_DONE;
    }
}

// One scheduler stage per journal continuation step. The weak journal reference
// avoids a cycle; the runtime retains the journal until it consumes Result.
class HCEventJournalSaveJob : HCSaveJob
{
    HCEventJournal Journal;
    int Result = HCSaveJob.STEP_MORE;
    // The runtime builds one job per publish, and the scheduler prints its "[HC Save]"
    // line once per job instance (its peak starts at 0): 32 summaries in a 30 minute soak.
    // Keep the slowest stage per stage operation across instances (bounded to 64
    // operations, then one shared "other" row) so a summary prints only on a new
    // high-water mark for that operation: one slow boot stage never silences the
    // later lines of a different stage.
    static ref array<string> s_PeakOps;
    static ref array<int> s_PeakTicks;
    override void HCCommitted(float now)
    {
        super.HCCommitted(now);
        if (HCStatStageMax < 1) { return; }
        if (!s_PeakOps)
        {
            s_PeakOps = new array<string>;
            s_PeakTicks = new array<int>;
        }
        string key = HCStatStageMaxOperation;
        int row = s_PeakOps.Find(key);
        if (row < 0)
        {
            if (s_PeakOps.Count() >= 64)
            {
                key = "other";
                row = s_PeakOps.Find(key);
            }
            if (row < 0)
            {
                s_PeakOps.Insert(key);
                s_PeakTicks.Insert(0);
                row = s_PeakOps.Count() - 1;
            }
        }
        // The scheduler prints when HCStatStageMax exceeds HCPeakTicks, then stores it.
        HCPeakTicks = s_PeakTicks[row];
        if (HCStatStageMax > s_PeakTicks[row]) { s_PeakTicks[row] = HCStatStageMax; }
    }
    override string HCName() { return "EventJournal"; }
    override int HCStep()
    {
        if (Result != STEP_MORE) { return Result; }
        if (!Journal) { Result = STEP_FAILED; return Result; }
        string stage = Journal.HCStageName();
        int revision = Journal.HCPendingRevision();
        int stepStarted = TickCount(0);
        Result = Journal.HCStepSave();
        HCSaveJob.HCOperation = stage + ":" + Journal.HCNativeOperation();
        Journal.HCNoteStep(stage, HCEventJournal.HCTicksToMs(TickCount(stepStarted)), revision);
        return Result;
    }
}
