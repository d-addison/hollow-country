// Native 1.30.164423 EnSystem.c:397 FileExist. Bounded read, compiled defaults.
class HCSeasonDirectorConfig
{
    bool Enabled = true;
    int Mode = 1;
    int PinPhase = -1;
    bool UseUtcDate = false;
    int SpringStartMMDD = 301;
    int SummerStartMMDD = 601;
    int AutumnStartMMDD = 901;
    int WinterStartMMDD = 1201;
    bool HolidayEnabled = true;
    int HolidayStartMMDD = 1215;
    int HolidayEndMMDD = 106;
    bool ColdEnabled = true;
    float ColdScale = 1.0;
    bool SnowVariety = true;
    bool NightSnow = true;
    bool CalmSnow = true;
    bool CoverEnabled = true;
    float CoverGainPerSlot = 0.08;
    float CoverMeltPerSlot = 0.04;
    bool FogGating = true;
    float FogEpsilon = 0.01;
    bool HolidayContent = true;
    int HolidayMaxTrees = 6;
    int HolidayGiftsPerTree = 2;
    int HolidaySleighHours = 4;
    bool AtmosphereProfiles = true;
    bool AtmosphereHeavyEvents = false;
    protected static ref HCSeasonDirectorConfig s_Config;
    protected static bool s_WorldLoaded;
    protected static ref HCSeasonWorldProfile s_World;

    static HCSeasonDirectorConfig HCGet() { HCLoad(); return s_Config; }
    static void HCLoad()
    {
        if (s_Config) { return; }
        HCOperatorSettingsRegistry.HCSeasonsInit();
        s_Config = new HCSeasonDirectorConfig;
        string path = "$profile:HollowCountry/season-director-settings.json";
        if (!FileExist(path)) { path = "$mission:hollow-country/seasons/director.json"; }
        string image;
        string error;
        HCSeasonDirectorConfig decoded;
        if (!HCGroupIO.Read(path, 8192, image) || !JsonFileLoader<HCSeasonDirectorConfig>.LoadData(image, decoded, error) || !decoded)
        {
            Print("[HC Seasons] season_director_settings_refused");
            return;
        }
        s_Config.HCApply(decoded, image);
    }

    void HCApply(HCSeasonDirectorConfig decoded, string image)
    {
        if (HCJsonFields.Has(image, "SpringStartMMDD") && !HCSeasonCalendar.HCValidMMDD(decoded.SpringStartMMDD)) { Print("[HC Seasons] season_mmdd_invalid key=SpringStartMMDD"); }
        if (HCJsonFields.Has(image, "SummerStartMMDD") && !HCSeasonCalendar.HCValidMMDD(decoded.SummerStartMMDD)) { Print("[HC Seasons] season_mmdd_invalid key=SummerStartMMDD"); }
        if (HCJsonFields.Has(image, "AutumnStartMMDD") && !HCSeasonCalendar.HCValidMMDD(decoded.AutumnStartMMDD)) { Print("[HC Seasons] season_mmdd_invalid key=AutumnStartMMDD"); }
        if (HCJsonFields.Has(image, "WinterStartMMDD") && !HCSeasonCalendar.HCValidMMDD(decoded.WinterStartMMDD)) { Print("[HC Seasons] season_mmdd_invalid key=WinterStartMMDD"); }
        if (HCJsonFields.Has(image, "HolidayStartMMDD") && !HCSeasonCalendar.HCValidMMDD(decoded.HolidayStartMMDD)) { Print("[HC Seasons] season_mmdd_invalid key=HolidayStartMMDD"); }
        if (HCJsonFields.Has(image, "HolidayEndMMDD") && !HCSeasonCalendar.HCValidMMDD(decoded.HolidayEndMMDD)) { Print("[HC Seasons] season_mmdd_invalid key=HolidayEndMMDD"); }
        if (HCJsonFields.Has(image, "Enabled") && HCOperatorSettingsRegistry.HCValid("Seasons.Enabled", decoded.Enabled)) { Enabled = decoded.Enabled; }
        if (HCJsonFields.Has(image, "Mode") && HCOperatorSettingsRegistry.HCValid("Seasons.Mode", decoded.Mode)) { Mode = decoded.Mode; }
        if (HCJsonFields.Has(image, "PinPhase") && HCOperatorSettingsRegistry.HCValid("Seasons.PinPhase", decoded.PinPhase)) { PinPhase = decoded.PinPhase; }
        if (HCJsonFields.Has(image, "UseUtcDate") && HCOperatorSettingsRegistry.HCValid("Seasons.UseUtcDate", decoded.UseUtcDate)) { UseUtcDate = decoded.UseUtcDate; }
        if (HCJsonFields.Has(image, "SpringStartMMDD") && HCOperatorSettingsRegistry.HCValid("Seasons.SpringStartMMDD", decoded.SpringStartMMDD)) { SpringStartMMDD = decoded.SpringStartMMDD; }
        if (HCJsonFields.Has(image, "SummerStartMMDD") && HCOperatorSettingsRegistry.HCValid("Seasons.SummerStartMMDD", decoded.SummerStartMMDD)) { SummerStartMMDD = decoded.SummerStartMMDD; }
        if (HCJsonFields.Has(image, "AutumnStartMMDD") && HCOperatorSettingsRegistry.HCValid("Seasons.AutumnStartMMDD", decoded.AutumnStartMMDD)) { AutumnStartMMDD = decoded.AutumnStartMMDD; }
        if (HCJsonFields.Has(image, "WinterStartMMDD") && HCOperatorSettingsRegistry.HCValid("Seasons.WinterStartMMDD", decoded.WinterStartMMDD)) { WinterStartMMDD = decoded.WinterStartMMDD; }
        if (HCJsonFields.Has(image, "HolidayEnabled") && HCOperatorSettingsRegistry.HCValid("Seasons.HolidayEnabled", decoded.HolidayEnabled)) { HolidayEnabled = decoded.HolidayEnabled; }
        if (HCJsonFields.Has(image, "HolidayStartMMDD") && HCOperatorSettingsRegistry.HCValid("Seasons.HolidayStartMMDD", decoded.HolidayStartMMDD)) { HolidayStartMMDD = decoded.HolidayStartMMDD; }
        if (HCJsonFields.Has(image, "HolidayEndMMDD") && HCOperatorSettingsRegistry.HCValid("Seasons.HolidayEndMMDD", decoded.HolidayEndMMDD)) { HolidayEndMMDD = decoded.HolidayEndMMDD; }
        if (HCJsonFields.Has(image, "ColdEnabled") && HCOperatorSettingsRegistry.HCValid("Seasons.ColdEnabled", decoded.ColdEnabled)) { ColdEnabled = decoded.ColdEnabled; }
        if (HCJsonFields.Has(image, "ColdScale") && HCOperatorSettingsRegistry.HCValid("Seasons.ColdScale", decoded.ColdScale)) { ColdScale = decoded.ColdScale; }
        if (HCJsonFields.Has(image, "SnowVariety") && HCOperatorSettingsRegistry.HCValid("Seasons.SnowVariety", decoded.SnowVariety)) { SnowVariety = decoded.SnowVariety; }
        if (HCJsonFields.Has(image, "NightSnow") && HCOperatorSettingsRegistry.HCValid("Seasons.NightSnow", decoded.NightSnow)) { NightSnow = decoded.NightSnow; }
        if (HCJsonFields.Has(image, "CalmSnow") && HCOperatorSettingsRegistry.HCValid("Seasons.CalmSnow", decoded.CalmSnow)) { CalmSnow = decoded.CalmSnow; }
        if (HCJsonFields.Has(image, "CoverEnabled") && HCOperatorSettingsRegistry.HCValid("Seasons.CoverEnabled", decoded.CoverEnabled)) { CoverEnabled = decoded.CoverEnabled; }
        if (HCJsonFields.Has(image, "CoverGainPerSlot") && HCOperatorSettingsRegistry.HCValid("Seasons.CoverGainPerSlot", decoded.CoverGainPerSlot)) { CoverGainPerSlot = decoded.CoverGainPerSlot; }
        if (HCJsonFields.Has(image, "CoverMeltPerSlot") && HCOperatorSettingsRegistry.HCValid("Seasons.CoverMeltPerSlot", decoded.CoverMeltPerSlot)) { CoverMeltPerSlot = decoded.CoverMeltPerSlot; }
        if (HCJsonFields.Has(image, "FogGating") && HCOperatorSettingsRegistry.HCValid("Seasons.FogGating", decoded.FogGating)) { FogGating = decoded.FogGating; }
        if (HCJsonFields.Has(image, "FogEpsilon") && HCOperatorSettingsRegistry.HCValid("Seasons.FogEpsilon", decoded.FogEpsilon)) { FogEpsilon = decoded.FogEpsilon; }
        if (HCJsonFields.Has(image, "HolidayContent") && HCOperatorSettingsRegistry.HCValid("Seasons.HolidayContent", decoded.HolidayContent)) { HolidayContent = decoded.HolidayContent; }
        if (HCJsonFields.Has(image, "HolidayMaxTrees") && HCOperatorSettingsRegistry.HCValid("Seasons.HolidayMaxTrees", decoded.HolidayMaxTrees)) { HolidayMaxTrees = decoded.HolidayMaxTrees; }
        if (HCJsonFields.Has(image, "HolidayGiftsPerTree") && HCOperatorSettingsRegistry.HCValid("Seasons.HolidayGiftsPerTree", decoded.HolidayGiftsPerTree)) { HolidayGiftsPerTree = decoded.HolidayGiftsPerTree; }
        if (HCJsonFields.Has(image, "HolidaySleighHours") && HCOperatorSettingsRegistry.HCValid("Seasons.HolidaySleighHours", decoded.HolidaySleighHours)) { HolidaySleighHours = decoded.HolidaySleighHours; }
        if (HCJsonFields.Has(image, "AtmosphereProfiles") && HCOperatorSettingsRegistry.HCValid("Seasons.AtmosphereProfiles", decoded.AtmosphereProfiles)) { AtmosphereProfiles = decoded.AtmosphereProfiles; }
        if (HCJsonFields.Has(image, "AtmosphereHeavyEvents") && HCOperatorSettingsRegistry.HCValid("Seasons.AtmosphereHeavyEvents", decoded.AtmosphereHeavyEvents)) { AtmosphereHeavyEvents = decoded.AtmosphereHeavyEvents; }
        SpringStartMMDD = HCMMDD(SpringStartMMDD, 301);
        SummerStartMMDD = HCMMDD(SummerStartMMDD, 601);
        AutumnStartMMDD = HCMMDD(AutumnStartMMDD, 901);
        WinterStartMMDD = HCMMDD(WinterStartMMDD, 1201);
        HolidayStartMMDD = HCMMDD(HolidayStartMMDD, 1215);
        HolidayEndMMDD = HCMMDD(HolidayEndMMDD, 106);
        if (SpringStartMMDD >= SummerStartMMDD || SummerStartMMDD >= AutumnStartMMDD || AutumnStartMMDD >= WinterStartMMDD)
        {
            SpringStartMMDD = 301;
            SummerStartMMDD = 601;
            AutumnStartMMDD = 901;
            WinterStartMMDD = 1201;
            Print("[HC Seasons] season_calendar_invalid");
        }
    }

    protected int HCMMDD(int value, int fallback)
    {
        if (HCSeasonCalendar.HCValidMMDD(value)) { return value; }
        return fallback;
    }

    static HCSeasonWorldProfile HCWorld()
    {
        if (s_WorldLoaded) { return s_World; }
        s_WorldLoaded = true;
        string image;
        string error;
        string world = HCWorldProfile.WorldName();
        HCSeasonWorldProfiles decoded;
        if (!HCGroupIO.Read("$mission:hollow-country/seasons/world-profiles.json", 8192, image) || !JsonFileLoader<HCSeasonWorldProfiles>.LoadData(image, decoded, error) || !decoded || decoded.SchemaVersion != 1 || !decoded.Worlds || decoded.Worlds.Count() > 16)
        {
            Print("[HC Seasons] season_world_profile_invalid");
            return null;
        }
        int matches;
        HCSeasonWorldProfile selected;
        foreach (HCSeasonWorldProfile row : decoded.Worlds)
        {
            if (row && row.WorldName == world) { matches++; selected = row; }
        }
        if (matches == 0) { Print("[HC Seasons] world_profile_missing world=" + world); return null; }
        if (matches != 1 || !selected.HCValid()) { Print("[HC Seasons] season_world_profile_invalid"); return null; }
        if (selected.Atmos == "") { selected.Atmos = "none"; Print("[HC Seasons] season_atmos_world_off"); }
        s_World = selected;
        return s_World;
    }
}

class HCSeasonWorldProfile
{
    string WorldName;
    string Snow;
    string Atmos;
    bool Cold;
    ref array<float> MinC;
    ref array<float> MaxC;

    bool HCValid()
    {
        if (Atmos != "" && Atmos != "full" && Atmos != "observe" && Atmos != "none") { return false; }
        if (Snow != "full" && Snow != "observe" && Snow != "none") { return false; }
        if (!MinC || !MaxC) { return false; }
        if (!Cold && MinC.Count() == 0 && MaxC.Count() == 0) { return true; }
        if (MinC.Count() != 4 || MaxC.Count() != 4) { return false; }
        for (int i = 0; i < 4; i++)
        {
            if (!(MinC[i] >= -30 && MaxC[i] <= 45 && MinC[i] <= MaxC[i])) { return false; }
        }
        return true;
    }
    float HCMin(int phase)
    {
        if (!MinC || phase < 0 || phase >= MinC.Count()) { return 0; }
        return MinC[phase];
    }
    float HCMax(int phase)
    {
        if (!MaxC || phase < 0 || phase >= MaxC.Count()) { return 0; }
        return MaxC[phase];
    }
}

class HCSeasonWorldProfiles
{
    int SchemaVersion;
    ref array<ref HCSeasonWorldProfile> Worlds;
}

// Scoped init: consumers call HCLoad once before any Seasons validation.
modded class HCOperatorSettingsRegistry
{
    protected static bool s_SeasonsRegistered;
    static void HCSeasonsInit()
    {
        HCInit();
        if (s_SeasonsRegistered) { return; }
        s_SeasonsRegistered = true;
        HCAdd("Seasons.Enabled", "bool", 1, 0, 1, "HCSeasonDirectorConfig");
        HCAdd("Seasons.Mode", "int", 1, 0, 1, "HCSeasonDirectorConfig");
        HCAdd("Seasons.PinPhase", "int", -1, -1, 3, "HCSeasonDirectorConfig");
        HCAdd("Seasons.UseUtcDate", "bool", 0, 0, 1, "HCSeasonDirectorConfig");
        HCAdd("Seasons.SpringStartMMDD", "int", 301, 101, 1231, "HCSeasonDirectorConfig");
        HCAdd("Seasons.SummerStartMMDD", "int", 601, 101, 1231, "HCSeasonDirectorConfig");
        HCAdd("Seasons.AutumnStartMMDD", "int", 901, 101, 1231, "HCSeasonDirectorConfig");
        HCAdd("Seasons.WinterStartMMDD", "int", 1201, 101, 1231, "HCSeasonDirectorConfig");
        HCAdd("Seasons.HolidayEnabled", "bool", 1, 0, 1, "HCSeasonDirectorConfig");
        HCAdd("Seasons.HolidayStartMMDD", "int", 1215, 101, 1231, "HCSeasonDirectorConfig");
        HCAdd("Seasons.HolidayEndMMDD", "int", 106, 101, 1231, "HCSeasonDirectorConfig");
        HCAdd("Seasons.ColdEnabled", "bool", 1, 0, 1, "HCSeasonDirectorConfig");
        HCAdd("Seasons.ColdScale", "float", 1.0, 0, 1.5, "HCSeasonDirectorConfig");
        HCAdd("Seasons.SnowVariety", "bool", 1, 0, 1, "HCSeasonDirectorConfig");
        HCAdd("Seasons.NightSnow", "bool", 1, 0, 1, "HCSeasonDirectorConfig");
        HCAdd("Seasons.CalmSnow", "bool", 1, 0, 1, "HCSeasonDirectorConfig");
        HCAdd("Seasons.CoverEnabled", "bool", 1, 0, 1, "HCSeasonDirectorConfig");
        HCAdd("Seasons.CoverGainPerSlot", "float", 0.08, 0, 0.5, "HCSeasonDirectorConfig");
        HCAdd("Seasons.CoverMeltPerSlot", "float", 0.04, 0, 0.5, "HCSeasonDirectorConfig");
        HCAdd("Seasons.FogGating", "bool", 1, 0, 1, "HCSeasonDirectorConfig");
        HCAdd("Seasons.FogEpsilon", "float", 0.01, 0.001, 0.1, "HCSeasonDirectorConfig");
        HCAdd("Seasons.HolidayContent", "bool", 1, 0, 1, "HCSeasonDirectorConfig");
        HCAdd("Seasons.HolidayMaxTrees", "int", 6, 0, 12, "HCSeasonDirectorConfig");
        HCAdd("Seasons.HolidayGiftsPerTree", "int", 2, 0, 4, "HCSeasonDirectorConfig");
        HCAdd("Seasons.HolidaySleighHours", "int", 4, 1, 24, "HCSeasonDirectorConfig");
        HCAdd("Seasons.AtmosphereProfiles", "bool", 1, 0, 1, "HCSeasonDirectorConfig");
        HCAdd("Seasons.AtmosphereHeavyEvents", "bool", 0, 0, 1, "HCSeasonDirectorConfig");
    }
}
