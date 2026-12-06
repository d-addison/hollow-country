// Native 1.30.164423: Game.c:703/705/923/1176 creation/deletion/presence/surface;
// Inventory.c:877 cargo; ChristmasTree.c:35; GiftBox_Base.c:14-26/74-76;
// CrashBase.c:21; Wreck_SantasSleigh.c:47. E5-E8 remain native experiments.
class HCHolidayModule : HCModule
{
    protected ref HCSeasonDirectorConfig m_Config;
    protected ref HCHolidaySites m_Sites;
    protected ref HCHolidayGifts m_Gifts;
    protected ref HCHolidayStore m_Store;
    protected ref HCOperationalStatus m_Status = new HCOperationalStatus;
    protected ref map<string, ref HCHolidaySite> m_ById = new map<string, ref HCHolidaySite>;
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
    protected Wreck_SantasSleigh m_Sleigh;
    protected HCHolidaySite m_PendingSite;
    protected int m_Pending; // 1 gifts, 2 committed deer continuation
    protected int m_GiftsLeft;
    protected int m_GiftCursor;
    protected int m_Notices;
    protected int m_SpawnFailures;
    protected float m_FailureWindow;
    protected ref HCNativeIncidentSource m_IncidentSource = new HCNativeIncidentSource;

    override string GetName() { return "Holiday"; }
    override bool IsEnabled(HCSettings settings) { return HCSeasonDirectorConfig.HCGet().HolidayContent; }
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
        m_Config = HCSeasonDirectorConfig.HCGet();
        string path = HCWorldProfile.MissionData("holiday/sites.json");
        m_Status.HCPublish("ready", "world_data_missing");
        if (path == "" || !FileExist(path)) { HCNote("world_data_missing"); return; }
        m_Status.HCPublish("degraded", "world_data_invalid");
        if (!HCGroupJson<HCHolidaySites>.Load(path, 8192, m_Sites) || !m_Sites) { m_Sites = null; HCNote("world_data_invalid"); return; }
        if (m_Sites.SchemaVersion != 1 || m_Sites.WorldName != HCWorldProfile.WorldName()) { m_Sites = null; HCNote("world_data_invalid"); return; }
        if (!HCHolidayPolicy.HCValidSites(m_Sites.Trees, 12) || !HCHolidayPolicy.HCValidSites(m_Sites.Sleighs, 16)) { m_Sites = null; HCNote("world_data_invalid"); return; }
        HCHolidayAICatalog ai;
        string aiPath = HCWorldProfile.MissionData("ai/sites.json");
        if (aiPath != "") { HCGroupJson<HCHolidayAICatalog>.Load(aiPath, 524288, ai); }
        if (ai && ai.WorldName != m_Sites.WorldName) { ai = null; }
        HCHolidayPolicy.HCCheckAI(m_Sites.Trees, ai);
        HCHolidayPolicy.HCCheckAI(m_Sites.Sleighs, ai);
        HCHolidayCECatalog ce;
        string cePath = HCWorldProfile.MissionData("ce/hc-event-sites.json");
        if (cePath != "") { HCGroupJson<HCHolidayCECatalog>.Load(cePath, 131072, ce); }
        HCHolidayPolicy.HCCheckCE(m_Sites.Trees, ce);
        HCHolidayPolicy.HCCheckCE(m_Sites.Sleighs, ce);
        for (int treeIndex = 0; treeIndex < m_Sites.Trees.Count() && treeIndex < 12; treeIndex++)
        {
            HCHolidaySite tree = m_Sites.Trees[treeIndex];
            m_ById.Set(tree.Id, tree);
            if (treeIndex < m_Config.HolidayMaxTrees) { m_SelectedTrees.Set(tree.Id, true); }
        }
        foreach (HCHolidaySite sleigh : m_Sites.Sleighs) { m_ById.Set(sleigh.Id, sleigh); }
        string giftsPath = "$mission:hollow-country/holiday/gifts.json";
        if (!HCGroupJson<HCHolidayGifts>.Load(giftsPath, 8192, m_Gifts) || !m_Gifts || m_Gifts.SchemaVersion != 1 || !m_Gifts.Gifts || m_Gifts.Gifts.Count() < 1 || m_Gifts.Gifts.Count() > 32)
        {
            m_Sites = null;
            m_Status.HCPublish("degraded", "holiday_gift_class_refused");
            return;
        }
        m_Store = new HCHolidayStore;
        int seasonYear = HCHolidayPolicy.HCYear(m_Config);
        m_Store.HCOpen(seasonYear);
        HCIndexJournal();
        m_Open = HCSeasonDirector.HCHolidayActiveNow();
        if (m_Open) { Print("[HC Holiday] window=open"); m_Status.HCPublish("ready", "holiday_window_open"); }
        else { m_Status.HCPublish("ready", "holiday_window_closed"); }
        if (!m_Store.HCWritable()) { m_Status.HCPublish("degraded", "holiday_journal_copy_failed"); }
    }
    protected vector HCGround(HCHolidaySite site)
    {
        vector point = site.HCPosition();
        point[1] = GetGame().SurfaceY(point[0], point[2]);
        return point;
    }
    protected bool HCAllowed(HCHolidaySite site, float now)
    {
        if (now < site.RetryAfter) { return false; }
        if (m_SpawnFailures >= 3 && now < m_FailureWindow) { return false; }
        if (HCHolidayPolicy.HCConflict(site))
        {
            site.RetryAfter = now + 600;
            HCNote("holiday_site_conflict");
            return false;
        }
        return true;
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
        vector point = HCGround(site);
        Object existing = HCHolidayPolicy.HCPresence(point, 3, GiftBox_Base);
        if (existing || HCHolidayPolicy.HCCrowded()) { return; }
        int index = m_GiftCursor % m_Gifts.Gifts.Count();
        m_GiftCursor++;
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
        vector point = HCGround(site);
        HCHolidayTreeRow row;
        m_TreeRows.Find(site.Id, row);
        HCHolidayState journal = m_Store.HCState();
        if (!row && journal.Trees.Count() >= 12) { return; }
        if (!m_Confirmed.Contains(site.Id))
        {
            Object existing = HCHolidayPolicy.HCPresence(point, 2, ChristmasTree);
            if (HCHolidayPolicy.HCCrowded()) { return; }
            if (!existing)
            {
                Object placed = GetGame().CreateObjectEx("ChristmasTree_Green", point, ECE_SETUP | ECE_CREATEPHYSICS);
                if (!placed) { HCSpawnFailed(site, now); return; }
                HCModuleReadiness.HCUseGuarded("Holiday", "tree_placed", placed);
            }
            m_Confirmed.Set(site.Id, true);
            if (!row)
            {
                row = new HCHolidayTreeRow;
                row.Site = site.Id;
                HCHolidayState state = m_Store.HCState();
                if (state.Trees.Count() >= 12) { return; }
                state.Trees.Insert(row);
                m_TreeRows.Set(site.Id, row);
                m_Store.HCMark();
            }
            return;
        }
        int today = HCHolidayPolicy.HCDay();
        if (!row || today == 0 || row.GiftDayYmd == today || m_Config.HolidayGiftsPerTree < 1) { return; }
        Object gift = HCHolidayPolicy.HCPresence(point, 3, GiftBox_Base);
        if (gift || HCHolidayPolicy.HCCrowded()) { return; }
        // Consume the whole day's allowance before releasing its first box.
        // A crash may lose gifts; a restart can never mint the allowance twice.
        row.GiftDayYmd = today;
        m_Store.HCMark();
        m_PendingSite = site;
        m_GiftsLeft = m_Config.HolidayGiftsPerTree;
        m_Pending = 1;
    }
    // Lowering the configured tree cap must also retire surviving prior-boot
    // trees. Keep their gift tombstones; delete no box or other object.
    protected bool HCTrimTrees()
    {
        HCHolidayState state = m_Store.HCState();
        if (m_TrimCursor >= state.Trees.Count()) { return false; }
        HCHolidayTreeRow row = state.Trees[m_TrimCursor];
        HCHolidaySite site;
        if (!m_SelectedTrees.Contains(row.Site) && m_ById.Find(row.Site, site))
        {
            vector point = HCGround(site);
            Object tree = HCHolidayPolicy.HCPresence(point, 2, ChristmasTree);
            if (HCHolidayPolicy.HCCrowded()) { return true; }
            if (tree) { GetGame().ObjectDelete(tree); return true; }
        }
        m_TrimCursor++;
        return true;
    }
    protected bool HCRestoreSleigh(float now)
    {
        if (m_RestoreCursor >= m_Sites.Sleighs.Count()) { return false; }
        HCHolidaySite site = m_Sites.Sleighs[m_RestoreCursor];
        m_RestoreCursor++;
        vector point = HCGround(site);
        Object existing = HCHolidayPolicy.HCPresence(point, 3, Wreck_SantasSleigh);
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
        HCHolidaySite site = m_Sites.Sleighs[m_SleighCursor];
        m_SleighCursor++;
        if (m_SleighCursor >= m_Sites.Sleighs.Count())
        {
            m_SleighCursor = 0;
            m_NextCrash = now + m_Config.HolidaySleighHours * 3600;
        }
        if (!HCAllowed(site, now)) { return; }
        vector point = HCGround(site);
        if (HCHolidayPolicy.HCPlayersNear(point, 300)) { return; }
        Object existing = HCHolidayPolicy.HCPresence(point, 3, Wreck_SantasSleigh);
        if (HCHolidayPolicy.HCCrowded()) { return; }
        if (existing) { m_Sleigh = Wreck_SantasSleigh.Cast(existing); m_RemoveAt = now; return; }
        m_Sleigh = Wreck_SantasSleigh.Cast(GetGame().CreateObjectEx("Wreck_SantasSleigh", point, ECE_SETUP | ECE_CREATEPHYSICS));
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
        m_PendingSite = site;
        m_GiftsLeft = m_Config.HolidayGiftsPerTree;
        m_Pending = 2;
    }
    protected void HCCleanup()
    {
        HCHolidayState state = m_Store.HCState();
        if (m_CleanupCursor >= state.Trees.Count())
        {
            if (!m_ClosePrinted)
            {
                Print("[HC Holiday] window=closed trees_removed=" + m_Removed.ToString());
                m_ClosePrinted = true;
            }
            return;
        }
        HCHolidaySite site;
        HCHolidayTreeRow row = state.Trees[m_CleanupCursor];
        if (m_ById.Find(row.Site, site))
        {
            vector point = HCGround(site);
            Object tree = HCHolidayPolicy.HCPresence(point, 2, ChristmasTree);
            if (HCHolidayPolicy.HCCrowded()) { return; }
            if (tree) { GetGame().ObjectDelete(tree); m_Removed++; return; }
        }
        m_CleanupCursor++;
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
        if (!m_Joined) { return; }
        bool open = HCSeasonDirector.HCHolidayActiveNow();
        if (open != m_Open)
        {
            m_Open = open;
            m_Confirmed.Clear();
            m_CleanupCursor = 0;
            m_Removed = 0;
            m_ClosePrinted = false;
            if (open) { Print("[HC Holiday] window=open"); m_Status.HCPublish("ready", "holiday_window_open"); }
            else { m_Pending = 0; m_Status.HCPublish("ready", "holiday_window_closed"); }
            HCReadyLate(m_Status);
        }
        m_Work.HCReset(1, 2);
        if (!m_Work.HCContinue()) { return; }
        if (HCRemoveSleigh(now)) { return; }
        if (HCRestoreSleigh(now)) { return; }
        if (!m_Open) { HCCleanup(); return; }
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
    protected bool m_SleighTurn;
    protected bool m_YearReset;
    protected ref HCWorkBudget m_Work = new HCWorkBudget;
    override void OnStop()
    {
        m_Pending = 0;
        if (m_Store) { m_Store.HCStop(); }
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
