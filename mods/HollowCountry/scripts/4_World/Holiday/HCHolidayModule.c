// Native 1.30.164423: Game.c:703/705/923/1176 creation/deletion/presence/surface;
// Inventory.c:877 cargo; ChristmasTree.c:35; GiftBox_Base.c:14-26/74-76;
// CrashBase.c:21; Wreck_SantasSleigh.c:47. E5-E8 remain native experiments.
class HCHolidayModule : HCModule
{
    protected ref HCSeasonDirectorConfig m_Config;
    protected ref HCHolidaySites m_Sites;
    protected ref HCHolidaySiteQuery m_SiteQuery;
    protected ref HCHolidayGifts m_Gifts;
    protected ref HCHolidayStore m_Store;
    protected ref HCOperationalStatus m_Status = new HCOperationalStatus;
    protected ref map<string, ref HCHolidayTreeRow> m_TreeRows = new map<string, ref HCHolidayTreeRow>;
    protected ref map<string, bool> m_Confirmed = new map<string, bool>;
    protected ref map<string, bool> m_SelectedTrees = new map<string, bool>;
    protected int m_TrimCursor;
    protected float m_NextTick;
    protected float m_NextCrash;
    protected float m_RemoveAt;
    protected float m_RemoveRetry;
    protected bool m_Joined;
    protected bool m_Open;
    protected bool m_ClosePrinted;
    protected int m_TreeCursor;
    protected int m_SleighCursor;
    protected int m_RestoreCursor;
    protected int m_CleanupCursor;
    protected int m_Removed;
    protected int m_SleighsRemoved;
    protected bool m_WasOpen;
    protected int m_CleanupPoint;
    protected float m_CleanupRetry;
    protected vector m_GiftPoint;
    protected int m_GiftDay;
    protected int m_GiftSiteIndex;
    protected int m_BoxIndex;
    protected Wreck_SantasSleigh m_Sleigh;
    protected HCHolidaySite m_PendingSite;
    protected int m_Pending; // 1 gifts, 2 committed deer continuation
    protected int m_GiftsLeft;

    protected int m_Notices;
    protected int m_SpawnFailures;
    protected float m_FailureWindow;
    protected ref HCNativeIncidentSource m_IncidentSource = new HCNativeIncidentSource;

    override string GetName() { return "Holiday"; }
    override bool IsEnabled(HCSettings settings)
    {
        // Keep lifecycle/readiness and legacy-object cleanup alive when content is off.
        return true;
    }
    override bool RequiresSharedSaves() { return true; }
    override void RegisterUses()
    {
        HCModuleReadiness.HCRegisterUse("Holiday", "tree_placed");
        HCModuleReadiness.HCRegisterUse("Holiday", "gift_placed");
        HCModuleReadiness.HCRegisterUse("Holiday", "sleigh_crashed");
    }
    override HCOperationalStatus HCGetOperationalStatus() { return m_Status; }
    protected void HCNote(string reason)
    {
        if (m_Notices >= 32) { return; }
        m_Notices++;
        Print("[HC Holiday] " + reason);
    }
    protected void HCIndexJournal()
    {
        m_TreeRows.Clear();
        HCHolidayState state = m_Store.HCState();
        foreach (HCHolidayTreeRow row : state.Trees) { m_TreeRows.Set(row.Site, row); }
    }
    override void OnStart(HCSettings settings)
    {
        if (s_StopCleanup) { s_StopCleanup.HCDetachStopCleanup(); }
        m_SiteQuery = new HCHolidaySiteQuery;
        m_Config = HCSeasonDirectorConfig.HCGet();
        string path = HCWorldProfile.MissionData("holiday/sites.json");
        m_Status.HCPublish("ready", "world_data_missing");
        if (path == "" || !FileExist(path)) { HCNote("world_data_missing"); return; }
        m_Status.HCPublish("degraded", "world_data_invalid");
        if (!HCGroupJson<HCHolidaySites>.Load(path, 8192, m_Sites) || !m_Sites) { m_Sites = null; HCNote("world_data_invalid"); return; }
        if (m_Sites.SchemaVersion != 1 || m_Sites.WorldName != HCWorldProfile.WorldName()) { m_Sites = null; HCNote("world_data_invalid"); return; }
        if (!HCHolidayPolicy.HCValidSites(m_Sites.Trees, 12) || !HCHolidayPolicy.HCValidSites(m_Sites.Sleighs, 16)) { m_Sites = null; HCNote("world_data_invalid"); return; }
        for (int treeIndex = 0; treeIndex < m_Sites.Trees.Count() && treeIndex < 12; treeIndex++)
        {
            HCHolidaySite tree = m_Sites.Trees[treeIndex];
            if (treeIndex < m_Config.HolidayMaxTrees) { m_SelectedTrees.Set(tree.Id, true); }
        }
        m_Store = new HCHolidayStore;
        int seasonYear = HCHolidayPolicy.HCYear(m_Config);
        m_Store.HCOpen(seasonYear);
        HCIndexJournal();
        m_Open = m_Config.HolidayContent && HCSeasonDirector.HCHolidayActiveNow();
        m_WasOpen = m_Open;
        if (m_Open) { Print("[HC Holiday] window=open"); m_Status.HCPublish("ready", "holiday_window_open"); }
        else if (!m_Config.HolidayContent) { m_Status.HCPublish("ready", "holiday_content_disabled"); }
        else { m_Status.HCPublish("ready", "holiday_window_closed"); }
        string giftsPath = "$mission:hollow-country/holiday/gifts.json";
        if (!HCGroupJson<HCHolidayGifts>.Load(giftsPath, 8192, m_Gifts) || !m_Gifts || m_Gifts.SchemaVersion != 1 || !m_Gifts.Gifts || m_Gifts.Gifts.Count() < 1 || m_Gifts.Gifts.Count() > 32)
        {
            if (m_Open) { m_Status.HCPublish("degraded", "holiday_gift_class_refused"); }
            m_Gifts = null;
        }
        if (m_Open && !m_Store.HCWritable()) { m_Status.HCPublish("degraded", "holiday_journal_copy_failed"); }
    }
    protected vector HCGround(HCHolidaySite site)
    {
        return HCHolidayPolicy.HCOffsetPoint(site, site.Offset, 6);
    }
    protected bool HCAllowed(HCHolidaySite site, float now)
    {
        if (site.Blocked) { return false; }
        if (now < site.RetryAfter) { return false; }
        if (m_SpawnFailures >= 3 && now < m_FailureWindow) { return false; }
        if (HCHolidayPolicy.HCConflict(site, m_SiteQuery))
        {
            site.RetryAfter = now + 600;
            HCNote("holiday_site_conflict");
            return false;
        }
        return true;
    }
    protected void HCBlocked(HCHolidaySite site)
    {
        site.ClearanceAttempt++;
        if (site.ClearanceAttempt < 5)
        {
            site.Offset = site.ClearanceAttempt - 1;
            if (site.Offset >= site.PreferredOffset) { site.Offset++; }
            return;
        }
        site.Blocked = true;
        Print("[HC Holiday] holiday_site_blocked site=" + site.Id);
    }
    protected void HCSpawnFailed(HCHolidaySite site, float now)
    {
        if (now >= m_FailureWindow) { m_FailureWindow = now + 3600; m_SpawnFailures = 0; }
        m_SpawnFailures++;
        site.RetryAfter = now + 600;
        HCNote("holiday_spawn_failed");
    }
    protected void HCPlaceGift(HCHolidaySite site, float now)
    {
        int boxIndex = m_BoxIndex;
        m_BoxIndex++;
        int ringCount = m_Config.HolidayGiftsPerTree;
        if (ringCount < 1) { ringCount = 1; }
        float angle = boxIndex * 6.283185307 / ringCount;
        vector point = m_GiftPoint;
        point[0] = point[0] + 1.5 * Math.Cos(angle);
        point[2] = point[2] + 1.5 * Math.Sin(angle);
        point[1] = GetGame().SurfaceY(point[0], point[2]);
        Object existing = HCHolidayPolicy.HCPresence(point, 0.6, GiftBox_Base);
        if (existing || HCHolidayPolicy.HCCrowded()) { return; }
        int index = HCHolidayPolicy.HCGiftPick(m_Gifts, m_GiftDay, m_GiftSiteIndex, boxIndex);
        HCHolidayGift gift = m_Gifts.Gifts[index];
        if (!gift || !gift.Items || gift.Items.Count() < 1 || gift.Items.Count() > 3) { HCNote("holiday_gift_class_refused"); return; }
        if (gift.Box != "GiftBox_Small" && gift.Box != "GiftBox_Medium" && gift.Box != "GiftBox_Large") { HCNote("holiday_gift_class_refused"); return; }
        if (!HCHolidayPolicy.HCClass(gift.Box)) { HCNote("holiday_gift_class_refused"); return; }
        // At most three authored contents; validate before creating any object.
        for (int i = 0; i < gift.Items.Count() && i < 3; i++)
        {
            if (!HCHolidayPolicy.HCClass(gift.Items[i])) { HCNote("holiday_gift_class_refused"); return; }
        }
        GiftBox_Base box = GiftBox_Base.Cast(GetGame().CreateObjectEx(gift.Box, point, ECE_SETUP | ECE_CREATEPHYSICS));
        if (!box) { HCSpawnFailed(site, now); return; }
        int filled;
        GameInventory inventory = box.GetInventory();
        if (inventory)
        {
            for (int itemIndex = 0; itemIndex < gift.Items.Count() && itemIndex < 3; itemIndex++)
            {
                EntityAI item = inventory.CreateInInventory(gift.Items[itemIndex]);
                if (item) { filled++; }
            }
        }
        if (filled > 0) { HCModuleReadiness.HCUseGuarded("Holiday", "gift_placed", box); }
    }
    protected bool HCContinuation(float now)
    {
        if (m_Pending == 0) { return false; }
        if (!m_Store.HCDurable()) { return true; }
        if (m_Pending == 2)
        {
            if (m_Sleigh)
            {
                m_Sleigh.SpawnRandomDeerLater();
                m_Pending = 1;
            }
            else { m_Pending = 0; }
            return true;
        }
        if (m_GiftsLeft <= 0) { m_Pending = 0; return true; }
        m_GiftsLeft--;
        if (HCAllowed(m_PendingSite, now)) { HCPlaceGift(m_PendingSite, now); }
        return true;
    }
    protected void HCTree(float now)
    {
        int count = Math.Min(m_Config.HolidayMaxTrees, m_Sites.Trees.Count());
        if (count < 1) { return; }
        int index = m_TreeCursor % count;
        m_TreeCursor++;
        HCHolidaySite site = m_Sites.Trees[index];
        if (!HCAllowed(site, now)) { return; }
        HCHolidayTreeRow row;
        m_TreeRows.Find(site.Id, row);
        if (row && !site.Attempted) { site.Offset = row.Offset; site.PreferredOffset = row.Offset; }
        site.Attempted = true;
        vector point = HCGround(site);
        HCHolidayState journal = m_Store.HCState();
        if (!row && journal.Trees.Count() >= 12) { return; }
        if (!m_Confirmed.Contains(site.Id))
        {
            bool blocked;
            Object existing = HCHolidayPolicy.HCClearance(point, 4, ChristmasTree, blocked);
            if (HCHolidayPolicy.HCCrowded()) { return; }
            if (!existing && blocked)
            {
                HCBlocked(site);
                return;
            }
            if (!existing)
            {
                Object placed = GetGame().CreateObjectEx("ChristmasTree_Green", point, ECE_SETUP | ECE_CREATEPHYSICS | ECE_NOPERSISTENCY_WORLD);
                if (!placed) { HCSpawnFailed(site, now); return; }
                HCModuleReadiness.HCUseGuarded("Holiday", "tree_placed", placed);
            }
            m_Confirmed.Set(site.Id, true);
            if (!row)
            {
                row = new HCHolidayTreeRow;
                row.Site = site.Id;
                row.Offset = site.Offset;
                HCHolidayState state = m_Store.HCState();
                if (state.Trees.Count() >= 12) { return; }
                state.Trees.Insert(row);
                m_TreeRows.Set(site.Id, row);
                m_Store.HCMark();
            }
            if (row.Offset != site.Offset) { row.Offset = site.Offset; m_Store.HCMark(); }
            return;
        }
        int today = HCHolidayPolicy.HCDay();
        if (!row || today == 0 || row.GiftDayYmd == today || m_Config.HolidayGiftsPerTree < 1) { return; }
        // Consume the whole day's allowance before releasing its first box.
        // A crash may lose gifts; a restart can never mint the allowance twice.
        row.GiftDayYmd = today;
        m_Store.HCMark();
        m_GiftPoint = point;
        m_GiftDay = today;
        m_GiftSiteIndex = index;
        m_BoxIndex = 0;
        m_PendingSite = site;
        m_GiftsLeft = m_Config.HolidayGiftsPerTree;
        m_Pending = 1;
    }
    // Lowering the configured tree cap must also retire surviving prior-boot
    // trees. Keep their gift tombstones; delete no box or other object.
    protected bool HCTrimTrees()
    {
        if (m_TrimCursor >= m_Sites.Trees.Count()) { return false; }
        HCHolidaySite site = m_Sites.Trees[m_TrimCursor];
        if (m_SelectedTrees.Contains(site.Id)) { m_TrimCursor++; return true; }
        return HCCleanupSite(site, false, true);
    }
    protected bool HCRestoreSleigh(float now)
    {
        if (m_RestoreCursor >= m_Sites.Sleighs.Count()) { return false; }
        HCHolidaySite site = m_Sites.Sleighs[m_RestoreCursor];
        m_RestoreCursor++;
        vector point = HCGround(site);
        Object existing = HCHolidayPolicy.HCPresence(point, 5, Wreck_SantasSleigh);
        Wreck_SantasSleigh found = Wreck_SantasSleigh.Cast(existing);
        if (found)
        {
            m_Sleigh = found;
            // Prior-boot age cannot be proved by uptime. Retire on recovery,
            // respecting the same player exclusion; never repeat deer or gifts.
            m_RemoveAt = now;
        }
        return true;
    }
    protected bool HCRemoveSleigh(float now)
    {
        if (!m_Sleigh || (m_Open && now < m_RemoveAt)) { return false; }
        if (now < m_RemoveRetry) { return false; }
        vector point = m_Sleigh.GetPosition();
        if (HCHolidayPolicy.HCPlayersNear(point, 100))
        {
            m_RemoveRetry = now + 60;
            HCNote("sleigh_removal_deferred");
            return false;
        }
        GetGame().ObjectDelete(m_Sleigh);
        m_Sleigh = null;
        m_SleighsRemoved++;
        return true;
    }
    protected bool HCSleighSpent(int today, int hour)
    {
        HCHolidayState state = m_Store.HCState();
        // Bounded boot-sized journal, max 64. Compare wall-clock periods too,
        // so restarts cannot reset this period's crash allowance.
        for (int i = 0; i < state.Sleighs.Count() && i < 64; i++)
        {
            HCHolidaySleighRow row = state.Sleighs[i];
            if (row.CrashYmd == today && row.CrashHour / m_Config.HolidaySleighHours == hour / m_Config.HolidaySleighHours) { return true; }
        }
        return false;
    }
    protected void HCSleigh(float now)
    {
        if (m_Sleigh || now < m_NextCrash) { return; }
        int today = HCHolidayPolicy.HCDay();
        int hour;
        int minute;
        int second;
        GetHourMinuteSecond(hour, minute, second);
        if (today == 0 || HCSleighSpent(today, hour)) { m_NextCrash = now + m_Config.HolidaySleighHours * 3600; return; }
        int siteIndex = m_SleighCursor;
        HCHolidaySite site = m_Sites.Sleighs[siteIndex];
        m_SleighCursor++;
        if (m_SleighCursor >= m_Sites.Sleighs.Count())
        {
            m_SleighCursor = 0;
            m_NextCrash = now + m_Config.HolidaySleighHours * 3600;
        }
        if (!HCAllowed(site, now)) { return; }
        vector point = HCHolidayPolicy.HCOffsetPoint(site, site.Offset, 12);
        if (HCHolidayPolicy.HCPlayersNear(point, 300)) { return; }
        bool blocked;
        Object existing = HCHolidayPolicy.HCClearance(point, 8, Wreck_SantasSleigh, blocked);
        if (HCHolidayPolicy.HCCrowded()) { return; }
        if (existing) { m_Sleigh = Wreck_SantasSleigh.Cast(existing); m_RemoveAt = now; return; }
        if (blocked)
        {
            HCBlocked(site);
            if (!site.Blocked)
            {
                m_SleighCursor--;
                if (m_SleighCursor < 0) { m_SleighCursor = m_Sites.Sleighs.Count() - 1; }
                m_NextCrash = now;
            }
            return;
        }
        m_Sleigh = Wreck_SantasSleigh.Cast(GetGame().CreateObjectEx("Wreck_SantasSleigh", point, ECE_SETUP | ECE_CREATEPHYSICS | ECE_NOPERSISTENCY_WORLD));
        if (!m_Sleigh) { HCSpawnFailed(site, now); m_NextCrash = now + 600; return; }
        m_RemoveAt = now + 7200;
        m_RemoveRetry = 0;
        m_NextCrash = now + m_Config.HolidaySleighHours * 3600;
        m_Sleigh.RequestSoundEvent();
        HCNativeIncidentSource.HCRegister(m_Sleigh);
        if (m_IncidentSource.HCPresent(m_Sleigh)) { HCModuleReadiness.HCUseGuarded("Holiday", "sleigh_crashed", m_Sleigh); }
        HCHolidaySleighRow row = new HCHolidaySleighRow;
        row.Site = site.Id;
        row.CrashYmd = today;
        row.CrashHour = hour;
        row.DeerSpawned = true;
        row.GiftsPlaced = true;
        HCHolidayState state = m_Store.HCState();
        if (state.Sleighs.Count() >= 64) { state.Sleighs.RemoveOrdered(0); }
        state.Sleighs.Insert(row);
        m_Store.HCMark();
        m_GiftPoint = point;
        m_GiftDay = today;
        m_GiftSiteIndex = m_Sites.Trees.Count() + siteIndex;
        m_BoxIndex = 0;
        m_PendingSite = site;
        m_GiftsLeft = m_Config.HolidayGiftsPerTree;
        m_Pending = 2;
    }
    // Site-driven, including legacy objects whose journal was reset/lost.
    // A separate visit handles the recorded/runtime offset and the authored centre.
    protected bool HCCleanupSite(HCHolidaySite site, bool sleigh, bool trim)
    {
        float now = GetGame().GetTickTime();
        if (now < site.CleanupAfter) { return true; }
        int offset = site.Offset;
        float step = 6;
        float radius = 2;
        typename kind = ChristmasTree;
        HCHolidayTreeRow row;
        if (sleigh) { step = 12; radius = 5; kind = Wreck_SantasSleigh; }
        else if (m_TreeRows.Find(site.Id, row)) { offset = row.Offset; }
        if (m_CleanupPoint == 1) { offset = 0; }
        vector point = HCHolidayPolicy.HCOffsetPoint(site, offset, step);
        Object object = HCHolidayPolicy.HCPresence(point, radius, kind);
        if (HCHolidayPolicy.HCCrowded()) { return true; }
        if (object)
        {
            if (sleigh && HCHolidayPolicy.HCPlayersNear(point, 100))
            {
                site.CleanupAfter = now + 60;
                HCNote("sleigh_removal_deferred");
                // Continue other sites while this one waits for its retry.
                m_CleanupCursor++;
                m_CleanupPoint = 0;
                m_CleanupRetry = now + 60;
                return true;
            }
            GetGame().ObjectDelete(object);
            if (sleigh) { m_SleighsRemoved++; }
            else { m_Removed++; }
            return true;
        }
        if (m_CleanupPoint == 0 && offset != 0) { m_CleanupPoint = 1; return true; }
        m_CleanupPoint = 0;
        if (trim) { m_TrimCursor++; }
        else { m_CleanupCursor++; }
        return true;
    }
    protected void HCCleanup()
    {
        int trees = m_Sites.Trees.Count();
        int total = trees + m_Sites.Sleighs.Count();
        if (m_CleanupCursor < trees)
        {
            HCCleanupSite(m_Sites.Trees[m_CleanupCursor], false, false);
            return;
        }
        if (m_CleanupCursor < total)
        {
            HCCleanupSite(m_Sites.Sleighs[m_CleanupCursor - trees], true, false);
            return;
        }
        if (m_CleanupRetry > 0)
        {
            if (GetGame().GetTickTime() < m_CleanupRetry) { return; }
            m_CleanupCursor = trees;
            m_CleanupRetry = 0;
            return;
        }
        if (!m_ClosePrinted && (m_WasOpen || m_Removed + m_SleighsRemoved > 0))
        {
            Print("[HC Holiday] window=closed trees_removed=" + m_Removed.ToString() + " sleighs_removed=" + m_SleighsRemoved.ToString());
            m_ClosePrinted = true;
        }
    }
    override void OnTick(float deltaTime)
    {
        if (!m_Sites || !m_Store) { return; }
        m_Store.HCPump();
        float now = GetGame().GetTickTime();
        if (now < m_NextTick) { return; }
        m_NextTick = now + 5;
        array<Man> players = HCPerfPlayers.HCGet();
        if (players.Count() > 0) { m_Joined = true; }
        bool open = m_Config.HolidayContent && HCSeasonDirector.HCHolidayActiveNow();
        if (open != m_Open)
        {
            m_Open = open;
            m_Confirmed.Clear();
            m_CleanupCursor = 0;
            m_Removed = 0;
            m_SleighsRemoved = 0;
            m_CleanupPoint = 0;
            m_CleanupRetry = 0;
            m_ClosePrinted = false;
            if (open) { m_WasOpen = true; Print("[HC Holiday] window=open"); m_Status.HCPublish("ready", "holiday_window_open"); }
            else
            {
                m_Pending = 0;
                if (!m_Config.HolidayContent) { m_Status.HCPublish("ready", "holiday_content_disabled"); }
                else { m_Status.HCPublish("ready", "holiday_window_closed"); }
            }
            HCReadyLate(m_Status);
        }
        m_Work.HCReset(1, 2);
        if (!m_Work.HCContinue()) { return; }
        if (!m_Open) { HCCleanup(); return; }
        if (!m_Joined || !m_Gifts) { return; }
        if (HCRemoveSleigh(now)) { return; }
        if (HCRestoreSleigh(now)) { return; }
        if (!m_Store.HCWritable()) { m_Status.HCPublish("degraded", "holiday_journal_unavailable"); return; }
        if (!m_Store.HCDurable()) { return; }
        int seasonYear = HCHolidayPolicy.HCYear(m_Config);
        if (m_Store.HCState().SeasonYear != seasonYear)
        {
            if (!m_YearReset)
            {
                m_Store.HCRequestYear(seasonYear);
                m_YearReset = true;
            }
            return;
        }
        if (m_YearReset)
        {
            HCIndexJournal();
            m_Confirmed.Clear();
            m_RestoreCursor = 0;
            m_YearReset = false;
            return;
        }
        if (HCTrimTrees()) { return; }
        if (HCContinuation(now)) { return; }
        // Alternate work lanes so gifts and trees cannot starve the sleigh.
        if (m_SleighTurn) { HCSleigh(now); }
        else { HCTree(now); }
        m_SleighTurn = !m_SleighTurn;
    }
    // Live stop uses the existing SYSTEM update invoker, with the same five-second
    // cadence and site cursor. No timer and no placement continuation survives stop.
    protected static ref HCHolidayModule s_StopCleanup;
    protected void HCDetachStopCleanup()
    {
        GetGame().GetUpdateQueue(CALL_CATEGORY_SYSTEM).Remove(HCStopCleanupTick);
        s_StopCleanup = null;
    }
    protected void HCStopCleanupTick(float deltaTime)
    {
        if (HCServer.HCMissionFinishing()) { HCDetachStopCleanup(); return; }
        float now = GetGame().GetTickTime();
        if (now < m_NextTick) { return; }
        m_NextTick = now + 5;
        HCCleanup();
        int total = m_Sites.Trees.Count() + m_Sites.Sleighs.Count();
        if (m_CleanupCursor >= total && m_CleanupRetry == 0)
        {
            HCCleanup(); // Completion/log only: no second presence scan.
            HCDetachStopCleanup();
        }
    }
    protected bool m_SleighTurn;
    protected bool m_YearReset;
    protected ref HCWorkBudget m_Work = new HCWorkBudget;
    override void OnStop()
    {
        m_Pending = 0;
        if (m_Store) { m_Store.HCStop(); }
        if (!m_Sites || !GetGame()) { return; }
        int total = m_Sites.Trees.Count() + m_Sites.Sleighs.Count();
        if (!m_Open && m_CleanupCursor >= total && m_CleanupRetry == 0) { return; }
        m_Open = false;
        m_CleanupCursor = 0;
        m_CleanupPoint = 0;
        m_CleanupRetry = 0;
        m_ClosePrinted = false;
        // At mission destruction there are no future ticks; new objects cannot be
        // persisted. Legacy objects are also swept from configured sites on boot.
        if (HCServer.HCMissionFinishing()) { return; }
        s_StopCleanup = this;
        GetGame().GetUpdateQueue(CALL_CATEGORY_SYSTEM).Insert(HCStopCleanupTick);
    }
}
modded class HCModuleRegistry
{
    override void RegisterModules()
    {
        super.RegisterModules();
        Register(new HCHolidayModule);
    }
}
