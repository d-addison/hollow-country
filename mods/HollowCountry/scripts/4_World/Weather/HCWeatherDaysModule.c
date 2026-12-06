// #61 / EXP-A2: source implemented; native compile and one-client visibility
// acceptance pending. The SAME ChernarusPlusData owner as v1 writes every knob.
// V2 replaces its forecast selection while active; no mission XML/config edits,
// mission-weather takeover, frozen-state bypass, lighting table or client loop.
// Installed snapshot: ~/.cache/hollow-country/native-scripts/scripts-1.30.164289/
// 3_Game/Weather.c:38 GetActual, :49 Set, :61 GetLimits(out float, out float),
// :65-74 SetLimits holds actual in range,
// :180 GetTime,
// :183 GetOvercast, :186 GetFog, :189 GetRain, :192 GetSnowfall,
// :199 GetWindDirection, :205 GetWindMagnitude, :219 SetStorm,
// :248 GetWindSpeed, :269 SetWindMaximumSpeed, :303 SetRainThresholds,
// :321 SetSnowfallThresholds(float tMin, float tMax, float tTime);
// :354 IsDynVolFogEnabled, :360/:370/:381 volumetric setters,
// :392 GetMissionWeather, :402 GetWeatherUpdateFrozen;
// :126-145 native phenomenon -> WorldData.WeatherOnBeforeChange;
// :154-159 Overcast/Fog/Rain/WindMagnitude alias WeatherPhenomenon.
// 3_Game/WorldData.c:19 m_Weather, :251 WeatherOnBeforeChange, :414 CalculateVolFog;
// 4_World/Classes/Worlds/ChernarusPlus.c:92/:468 matching overrides.
// 3_Game/Global/Game.c:440 GetDayTime, :1093 GetMission, :1120 IsServer;
// 3_Game/gameplay.c:742 Mission.GetWorldData; 1_Core/proto/EnScript.c:94 Cast;
// 1_Core/proto/EnDebug.c:96 Print; 1_Core/proto/EnString.c:526 string.Format;
// 1_Core/proto/EnMath.c:427 Math.Floor.
// Game-date selection: Global/Game.c:931 GetWorld, Global/World.c:28 GetDate
// through HCAtmospherePolicy.FogDay; no new clock or polling owner.
// Existing v1 lighting owner uses CfgGameplayHandler.c:6 m_Data and
// CfgGameplayDataJson.c:192 lightingConfig (0 = WorldLighting.c:17 default).
class HCWeatherDaysModule : HCModule
{
    protected ChernarusPlusData m_Data;
    protected ref HCOperationalStatus m_Status = new HCOperationalStatus;

    override HCOperationalStatus HCGetOperationalStatus() { return m_Status; }

    // Read-only season phase for other server systems; -1 when weather is not owned.
    int HCSeasonPhaseCode()
    {
        if (!m_Data) { return -1; }
        return m_Data.HCSeasonPhaseCode();
    }

    protected void HCUpdateOperationalStatus()
    {
        if (!m_Data) { return; }
        if (!m_Data.HCWeatherDaysAuthority()) { m_Status.HCPublish("refused", "WEATHER_OWNER_NOT_ADMITTED"); }
        else if (m_Data.HCSeasonPhaseCode() < 0) { m_Status.HCPublish("off", "HC6_NOT_ADMITTED"); }
        else { m_Status.HCPublish("ready", "season_snapshot_owned_runtime_pending"); }
    }

    override string GetName() { return "WeatherDays"; }
    override bool IsEnabled(HCSettings settings) { return settings.EnableGrade; }

    override void OnStart(HCSettings settings)
    {
        m_Status.HCPublish("refused", "WEATHER_OWNER_NOT_ADMITTED");
        Print(HCV2Admission.Line("WeatherDays", true, "EXP-A2", HCV2Gates.Qualified("EXP-A2")));
        if (!GetGame() || !GetGame().IsServer()) return;
        // Respect the existing weather owner's explicit off switch as well.
        if (!settings.EnableAtmosphere)
        {
            m_Status.HCPublish("off", "EnableAtmosphere_off");
            Print("[HollowCountry] V2 weather blocked: EnableAtmosphere is off");
            return;
        }
        // Map-agnostic B.5: a world without a reviewed atmosphere owner keeps vanilla weather.
        if (!HCAtmosphereQualification.OwnerReviewed())
        {
            m_Status.HCPublish("refused", "world_unreviewed");
            Print("[HollowCountry] V2 weather blocked: world_unreviewed; vanilla weather retained");
            return;
        }
        if (!HCAtmosphereQualification.SupportedWorld())
        {
            m_Status.HCPublish("refused", "WORLD_OR_BUILD_UNSUPPORTED");
            Print("[HollowCountry] V2 weather blocked: WORLD_OR_BUILD_UNSUPPORTED; vanilla weather retained");
            return;
        }
        if (!HCAtmosphereQualification.DelegatedWeather())
        {
            m_Status.HCPublish("refused", "XML_WEATHER_CONTROLLER_OWNS");
            Print("[HollowCountry] V2 weather blocked: XML_WEATHER_CONTROLLER_OWNS; vanilla weather retained");
            return;
        }
        // Review P1: honour the v1 atmosphere admission (on by default; the
        // acceptance/atmosphere.disable marker turns both v1 and V2 weather off).
        if (!HCAtmosphereQualification.Qualified() && !HCAtmosphereQualification.LocalOptIn())
        {
            Print("[HollowCountry] V2 weather blocked: atmosphere opted out by the operator; vanilla weather retained");
            return;
        }
        Mission mission = GetGame().GetMission();
        if (!mission)
        {
            m_Status.HCPublish("refused", "MISSION_UNAVAILABLE");
            Print("[HollowCountry] V2 weather blocked: MISSION_UNAVAILABLE; vanilla weather retained");
            return;
        }
        m_Data = ChernarusPlusData.Cast(mission.GetWorldData());
        if (m_Data) m_Data.HCBeginWeatherDays();
        HCUpdateOperationalStatus();
    }

    override void OnTick(float deltaTime)
    {
        if (m_Data) m_Data.HCTickWeatherDays();
        if (m_Data) { HCReached.Mark("weather_days.tick"); }
        HCUpdateOperationalStatus();
    }

    override void OnStop()
    {
        if (m_Data) m_Data.HCEndWeatherDays();
        m_Data = null;
        HCSeasonSnapshotRPC.HCPublish(-1);
        m_Status.HCPublish("off", "module_stop");
    }

    // Admin test kit: read-only metrics and one bounded override request. The
    // override only selects which seeded day this same owner's tick reads.
    string HCAdminCounts()
    {
        if (!m_Data) { return "active=n/a override=n/a"; }
        return m_Data.HCAdminWeatherCounts();
    }

    bool HCAdminWeather(int code, out string reason)
    {
        reason = "weather-days-inactive; needs EnableGrade and EnableAtmosphere, otherwise vanilla weather is retained";
        if (!m_Data) { return false; }
        return m_Data.HCAdminWeather(code, reason);
    }
}

modded class HCModuleRegistry
{
    override void RegisterModules()
    {
        super.RegisterModules();
        Register(new HCWeatherDaysModule);
    }
}

modded class ChernarusPlusData
{
    protected ref HCStepTimer m_HCSteps;
    protected int m_HCStep_seasons;
    protected int m_HCStep_publish;
    protected int m_HCStep_snow_limits;
    protected int m_HCStep_forecast;
    protected int m_HCStep_volfog;

    protected void HCEnsureSteps()
    {
        if (m_HCSteps) { return; }
        m_HCSteps = new HCStepTimer("WeatherDays");
        m_HCStep_seasons = m_HCSteps.HCDefine("seasons");
        m_HCStep_publish = m_HCSteps.HCDefine("publish");
        m_HCStep_snow_limits = m_HCSteps.HCDefine("snow_limits");
        m_HCStep_forecast = m_HCSteps.HCDefine("forecast");
        m_HCStep_volfog = m_HCSteps.HCDefine("volfog");
    }

    protected void HCMeasureStep(int step, string item, int started)
    {
        int ticks = TickCount(started);
        m_HCSteps.HCAdd(step, ticks);
        m_HCSteps.HCItem(item, ticks);
    }

    protected int m_HCForecastNext = -1;
    protected bool m_HCForecastRestart;
    protected bool m_HCWeatherDaysActive;
    protected bool m_HCWeatherDaysSuspended;
    protected bool m_HCSnowLimitsWritten;
    protected float m_HCSnowLimit;
    protected bool m_HCWeatherWasWet;
    protected int m_HCWeatherDay = -1;
    protected int m_HCWeatherSlot = -1;
    protected string m_HCWeatherPhase = "unavailable";
    protected int m_HCReportedPhase = -2;
    protected float m_HCWeatherLastHour;
    protected float m_HCWeatherCalm;
    protected string m_HCWeatherProfile;
    // Admin override: a seeded day within 64 days of the real one, honoured
    // for 1800 server seconds, then dropped by this same tick.
    protected int m_HCWeatherAdminDay = -1;
    protected float m_HCWeatherAdminUntil;
    // HC-6 visual season clock; this weather owner starts, ticks and stops it.
    protected ref HCVisualSeasons m_HCVisualSeasons;

    // The HC-6 clock can keep running under a foreign controller, but its
    // phase MUST NOT authorize weather or client grades while authority is lost.
    bool HCWeatherDaysAuthority()
    {
        if (!m_HCWeatherDaysActive || !m_Weather || !GetGame() || !GetGame().IsServer()) { return false; }
        return !m_Weather.GetMissionWeather() && !m_Weather.GetWeatherUpdateFrozen();
    }

    int HCSeasonPhaseCode()
    {
        if (!HCWeatherDaysAuthority() || !m_HCVisualSeasons) { return -1; }
        return m_HCVisualSeasons.HCReadActivePhase();
    }

    protected void HCPublishSeason()
    {
        int phaseCode = HCSeasonPhaseCode();
        HCSeasonSnapshotRPC.HCPublish(phaseCode);
        if (phaseCode == m_HCReportedPhase) { return; }
        m_HCReportedPhase = phaseCode;
        float snow = 0.0;
        if (m_Weather) { snow = m_Weather.GetSnowfall().GetActual(); }
        Print(HCWeatherDays.HCSeasonLine(HCSeasonVisualPolicy.HCPhaseName(phaseCode), snow, HCWeatherDaysAuthority()));
    }

    // HC-50 read-only seam for the one-shot white-terrain boot receipt.
    HCVisualSeasons HCWinterTerrainSeasons() { return m_HCVisualSeasons; }

    string HCAdminWeatherCounts()
    {
        if (!m_HCWeatherDaysActive) { return "active=0 override=n/a"; }
        int overrideActive = 0;
        if (m_HCWeatherAdminDay >= 0) { overrideActive = 1; }
        return "active=1 day=" + m_HCWeatherDay.ToString() + " profile=" + m_HCWeatherProfile + " calm_hours=" + m_HCWeatherCalm.ToString() + " override=" + overrideActive.ToString();
    }

    // code 0 clears; 1 plain, 2 calm, 3 fog (05:00-09:00 game time), 4 bad
    // (daytime). Picks the first day in [today, today+63] whose Seed % 5 draws
    // the requested profile, so Profile(), FogTarget() and the forecasts all
    // run unmodified.
    // Same ordered partition as HCWeatherDays.Profile, independent of hour.
    static bool HCAdminBucket(int code, int bucket)
    {
        if (code == 4) { return bucket < HCWeatherConfig.HCGet().BadDayBuckets; }
        if (code == 3) { return bucket >= HCWeatherConfig.HCGet().BadDayBuckets && bucket < HCWeatherConfig.HCGet().FogMorningBuckets; }
        return bucket >= HCWeatherConfig.HCGet().BadDayBuckets && bucket >= HCWeatherConfig.HCGet().FogMorningBuckets;
    }

    bool HCAdminWeather(int code, out string reason)
    {
        reason = "weather-code-0-clear-1-plain-2-calm-3-fog-4-bad";
        if (code < 0 || code > 4) { return false; }
        reason = "weather-days-inactive; needs EnableGrade and EnableAtmosphere, otherwise vanilla weather is retained";
        if (!m_HCWeatherDaysActive || !GetGame() || !GetGame().IsServer()) { return false; }
        // A foreign controller (COT, mission weather) owns the sky; the tick is
        // suspended, so an override would report success and change nothing.
        reason = "foreign-weather-controller-active";
        if (m_HCWeatherDaysSuspended || !m_Weather) { return false; }
        if (m_Weather.GetMissionWeather() || m_Weather.GetWeatherUpdateFrozen()) { return false; }
        if (code == 0)
        {
            m_HCForecastRestart = true;
            m_HCWeatherAdminDay = -1;
            m_HCWeatherAdminUntil = 0;
            m_HCWeatherCalm = 0;
            reason = "weather-override-cleared; the real day profile resumes";
            return true;
        }
        int baseDay = HCAtmospherePolicy.FogDay();
        reason = "weather-clock-unavailable";
        if (baseDay < 0) { return false; }
        int chosen = -1;
        for (int offset = 0; offset < 64; offset++)
        {
            int seed = HCWeatherDays.Seed(baseDay + offset);
            if (seed < 0) { break; }
            int bucket = seed % 5;
            bool wanted = HCAdminBucket(code, bucket);
            if (wanted)
            {
                chosen = baseDay + offset;
                break;
            }
        }
        reason = "no-matching-seed-day-within-64-days";
        if (chosen < 0) { return false; }
        string profileName = "plain";
        if (code == 2) { profileName = "calm"; }
        else if (code == 3) { profileName = "fog"; }
        else if (code == 4) { profileName = "bad"; }
        m_HCForecastRestart = true;
        m_HCWeatherAdminDay = chosen;
        m_HCWeatherAdminUntil = GetGame().GetTickTime() + 1800;
        m_HCWeatherCalm = 0;
        if (code == 2) { m_HCWeatherCalm = 3; }
        reason = "weather-override profile=" + profileName + " for 1800s; fog shows 05:00-09:00 game time, bad shows by day, 0 clears";
        return true;
    }

    void HCBeginWeatherDays()
    {
        if (m_HCWeatherDaysActive || !m_Weather) return;
        if (HCAtmospherePolicy.FogDay() < 0)
        {
            Print("[HollowCountry] V2 weather blocked: invalid game calendar");
            return;
        }
        if (m_Weather.GetMissionWeather() || m_Weather.GetWeatherUpdateFrozen())
        {
            Print("[HollowCountry] V2 weather blocked: foreign mission weather/frozen controller");
            return;
        }
        // Remove v1's queued check before handing its owner to this module tick.
        HCStopAtmosphere();
        HCConfigureAtmosphereDefaults();
        m_HCWeatherDaysActive = true;
        m_HCWeatherDaysSuspended = false;
        m_HCAtmosphereStarted = true;
        if (!m_HCVisualSeasons) { m_HCVisualSeasons = new HCVisualSeasons; }
        m_HCVisualSeasons.HCStart(true);
        HCWinterTerrainAdmission.HCReport(m_HCVisualSeasons); // HC-50: one fail-closed receipt per start
        m_HCForecastNext = -1;
        m_HCForecastRestart = true;
        m_HCWeatherDay = -1;
        m_HCWeatherSlot = -1;
        m_HCWeatherPhase = "unavailable";
        m_HCReportedPhase = -2;
        m_HCWeatherProfile = "";
        m_HCWeatherCalm = 0;
        m_HCWeatherWasWet = false;
        m_HCWeatherLastHour = GetGame().GetDayTime();
        HCApplyNightLimits(true);
        m_Weather.GetRain().SetLimits(0.0, 0.9);
        HCWriteSnowLimits(0.0);
        // Native Weather.c:321, default overcast range/stopping time :309-311.
        // Falling snow keeps stock wetness effects; no extra thermal owner.
        m_Weather.SetSnowfallThresholds(HCSeasonVisualPolicy.SNOW_CLOUD_THRESHOLD, 1.0, 30.0);
        m_Weather.GetWindMagnitude().SetLimits(0.0, 16.0);
        m_Weather.GetWindDirection().SetLimits(-3.14159, 3.14159);
        m_Weather.SetWindMaximumSpeed(16.0);
        m_Weather.SetStorm(1.0, m_WeatherDefaultSettings.m_StormThreshold, HCWeatherConfig.HCGet().StormDurationSeconds);
        m_Weather.SetRainThresholds(m_WeatherDefaultSettings.m_RainThreshold, 1.0, HCWeatherConfig.HCGet().RainStopSeconds);
        // Same bright-night baseline and owner as v1; personal light untouched.
        CfgGameplayHandler.m_Data.WorldsData.lightingConfig = 0;
        HCTickWeatherDays();
    }

    // The old lifecycle may request startup after modules start. Do not start a
    // second queue or seed the v1 forecast over the selected V2 profile.
    override bool HCStartAtmosphere()
    {
        if (m_HCWeatherDaysActive) return true;
        return super.HCStartAtmosphere();
    }

    protected void HCWriteSnowLimits(float snowLimit)
    {
        m_Weather.GetSnowfall().SetLimits(0.0, snowLimit);
        m_HCSnowLimit = snowLimit;
        m_HCSnowLimitsWritten = true;
    }

    protected void HCReleaseSnowLimits()
    {
        if (!m_HCSnowLimitsWritten) { return; }
        // Relinquish once. A foreign owner may have written before this same
        // tick; compare both native limits before clearing our seasonal cap.
        m_HCSnowLimitsWritten = false;
        if (!m_Weather) { return; }
        float snowMin;
        float snowMax;
        m_Weather.GetSnowfall().GetLimits(snowMin, snowMax);
        if (snowMin == 0.0 && snowMax == m_HCSnowLimit)
        {
            m_Weather.GetSnowfall().SetLimits(0.0, 0.0);
            return;
        }
        // Current limits are not the pair HC wrote: a foreign controller owns
        // them. Keep them, and say so once (the release flag is already clear).
        Print("[HC Plan] HC-51 snowfall=release_skipped reason=SNOW_LIMITS_FOREIGN runtime=PENDING");
    }

    void HCEndWeatherDays()
    {
        if (!m_HCWeatherDaysActive) return;
        HCReleaseSnowLimits();
        m_HCWeatherDaysActive = false;
        HCPublishSeason();
        if (m_HCVisualSeasons) { m_HCVisualSeasons.HCStop(); }
        HCStopAtmosphere();
    }

    void HCTickWeatherDays()
    {
        HCEnsureSteps();
        int tickStarted = TickCount(0);
        HCMeasuredTick();
        m_HCSteps.HCEndTick(TickCount(tickStarted));
    }

    protected void HCMeasuredTick()
    {
        if (!m_HCWeatherDaysActive || !GetGame() || !GetGame().IsServer()) return;
        // The season clock counts server running time, so it ticks even while a
        // foreign controller holds the sky.
        int stepStarted = TickCount(0);
        if (m_HCVisualSeasons) { m_HCVisualSeasons.HCTick(); }
        HCMeasureStep(m_HCStep_seasons, "visual_seasons", stepStarted);
        stepStarted = TickCount(0);
        HCPublishSeason();
        HCMeasureStep(m_HCStep_publish, "season_publish", stepStarted);
        if (m_Weather.GetMissionWeather() || m_Weather.GetWeatherUpdateFrozen())
        {
            if (!m_HCWeatherDaysSuspended)
            {
                HCReleaseSnowLimits();
                Print("[HollowCountry] V2 weather suspended: foreign mission weather/frozen controller");
            }
            m_HCForecastNext = -1;
            m_HCForecastRestart = true;
            m_HCWeatherDaysSuspended = true;
            return;
        }
        int day = HCAtmospherePolicy.FogDay();
        if (day < 0) return;
        if (m_HCWeatherAdminDay >= 0)
        {
            if (GetGame().GetTickTime() < m_HCWeatherAdminUntil) { day = m_HCWeatherAdminDay; }
            else
            {
                m_HCForecastRestart = true;
                m_HCWeatherAdminDay = -1;
                m_HCWeatherCalm = 0;
                Print("[HollowCountry] V2 weather admin override expired; real day profile resumes");
            }
        }
        float hour = GetGame().GetDayTime();
        float gameHours = hour - m_HCWeatherLastHour;
        if (gameHours < 0) gameHours += 24;
        m_HCWeatherLastHour = hour;
        float rain = m_Weather.GetRain().GetActual();
        float cloud = m_Weather.GetOvercast().GetActual();
        m_HCWeatherCalm = HCWeatherDays.CalmRemaining(m_HCWeatherCalm, gameHours, m_HCWeatherWasWet, rain, cloud);
        if (rain > 0.05 || cloud >= 0.85) m_HCWeatherWasWet = true;
        if (rain <= 0.02 && cloud < 0.85) m_HCWeatherWasWet = false;
        string profile = HCWeatherDays.Profile(day, hour, m_HCWeatherCalm);
        int seasonCode = HCSeasonPhaseCode();
        string phase = HCSeasonVisualPolicy.HCPhaseName(seasonCode);
        bool changed = day != m_HCWeatherDay || profile != m_HCWeatherProfile || phase != m_HCWeatherPhase;
        m_HCWeatherPhase = phase;
        if (changed)
            Print(string.Format("[HollowCountry] V2 weather day=%1 profile=%2", day, profile));
        m_HCWeatherDay = day;
        m_HCWeatherProfile = profile;
        bool boundary = HCAtmospherePolicy.IsNight(hour) != m_HCNightLimited;
        HCApplyNightLimits(false);
        // #247: seasonal floors cannot bypass rare mornings or observed weather.
        float fog = HCObservedMorningFog(day, hour, cloud, m_Weather.GetWindSpeed());
        // Native Weather.c:65-74 holds actual inside the cap. This also bounds
        // lingering native interpolation after wind rises or the morning ends.
        m_Weather.GetFog().SetLimits(0.0, fog);
        int slot = Math.Floor(hour * 4);
        if (changed || boundary || slot != m_HCWeatherSlot || m_HCWeatherDaysSuspended || m_HCForecastRestart)
        {
            m_HCWeatherSlot = slot;
            float snowLimit = 0.0;
            if (phase == "winter") { snowLimit = HCSeasonVisualPolicy.WINTER_SNOWFALL; }
            stepStarted = TickCount(0);
            HCWriteSnowLimits(snowLimit);
            HCMeasureStep(m_HCStep_snow_limits, "snow_limits", stepStarted);
            m_Weather.GetFog().Set(fog, 30.0, 0.0);
            HCModuleReadiness.HCUse("WeatherDays", "profile_applied");
            // Slot-only updates retain the original forecast cadence.
            if (changed || boundary || m_HCWeatherDaysSuspended || m_HCForecastRestart)
            {
                m_HCForecastNext = 0;
            }
            m_HCForecastRestart = false;
        }
        // Snow limits are committed before the first phenomenon. A forecast
        // restart discards the old spread; never apply an old remainder.
        if (m_HCForecastNext >= 0)
        {
            stepStarted = TickCount(0);
            string forecastItem = "overcast";
            if (m_HCForecastNext == 0) { HCWeatherDaysForecast(EWeatherPhenomenon.OVERCAST); }
            else if (m_HCForecastNext == 1) { forecastItem = "rain"; HCWeatherDaysForecast(EWeatherPhenomenon.RAIN); }
            else if (m_HCForecastNext == 2) { forecastItem = "wind_magnitude"; HCWeatherDaysForecast(EWeatherPhenomenon.WIND_MAGNITUDE); }
            else if (m_HCForecastNext == 3) { forecastItem = "wind_direction"; HCWeatherDaysForecast(EWeatherPhenomenon.WIND_DIRECTION); }
            else { forecastItem = "snowfall"; HCWeatherDaysForecast(EWeatherPhenomenon.SNOWFALL); }
            HCMeasureStep(m_HCStep_forecast, forecastItem, stepStarted);
            m_HCForecastNext++;
            if (m_HCForecastNext >= 5) { m_HCForecastNext = -1; }
        }
        // Follow the same observed target on this existing bounded server tick.
        // Native weather values already interpolate; do not leave valley haze
        // at its previous quarter-hour sample after wind rises or dawn ends.
        stepStarted = TickCount(0);
        CalculateVolFog(cloud, m_Weather.GetWindSpeed(), 0.0);
        HCMeasureStep(m_HCStep_volfog, "volfog", stepStarted);
        m_HCWeatherDaysSuspended = false;
    }

    protected float HCObservedMorningFog(int day, float hour, float cloud, float windSpeed)
    {
        float baseline = HCWeatherConfig.HCGet().FogBaseline;
        float selected = HCWeatherDays.HCSeasonFog(HCSeasonVisualPolicy.HCPhaseName(HCSeasonPhaseCode()), day, hour, m_HCWeatherCalm);
        return baseline + (selected - baseline) * HCAtmospherePolicy.FogWeatherWeight(cloud, windSpeed);
    }

    protected bool HCWeatherDaysForecast(EWeatherPhenomenon type)
    {
        float hour = GetGame().GetDayTime();
        float cloud = m_Weather.GetOvercast().GetActual();
        if (type == EWeatherPhenomenon.OVERCAST)
            m_Weather.GetOvercast().Set(HCWeatherDays.HCSeasonCloud(HCSeasonVisualPolicy.HCPhaseName(HCSeasonPhaseCode()), m_HCWeatherProfile, m_Weather.GetTime(), hour), 300.0, 300.0);
        else if (type == EWeatherPhenomenon.RAIN)
            m_Weather.GetRain().Set(HCWeatherDays.HCSeasonRain(HCSeasonVisualPolicy.HCPhaseName(HCSeasonPhaseCode()), m_HCWeatherProfile, cloud, hour), 180.0, 120.0);
        else if (type == EWeatherPhenomenon.WIND_MAGNITUDE)
            m_Weather.GetWindMagnitude().Set(HCWeatherDays.WindTarget(m_HCWeatherProfile, cloud, hour), 180.0, 120.0);
        else if (type == EWeatherPhenomenon.FOG)
            m_Weather.GetFog().Set(HCObservedMorningFog(m_HCWeatherDay, hour, cloud, m_Weather.GetWindSpeed()), 30.0, 0.0);
        else if (type == EWeatherPhenomenon.WIND_DIRECTION)
            m_Weather.GetWindDirection().Set(HCAtmospherePolicy.WindDirectionTarget(m_Weather.GetTime()), 300.0, 300.0);
        else if (type == EWeatherPhenomenon.SNOWFALL)
            m_Weather.GetSnowfall().Set(HCWeatherDays.HCSeasonSnow(HCSeasonVisualPolicy.HCPhaseName(HCSeasonPhaseCode()), m_HCWeatherProfile, cloud, hour), 300.0, 300.0);
        else if (type != EWeatherPhenomenon.VOLFOG_HEIGHT_DENSITY && type != EWeatherPhenomenon.VOLFOG_DISTANCE_DENSITY && type != EWeatherPhenomenon.VOLFOG_HEIGHT_BIAS)
            return false;
        CalculateVolFog(cloud, m_Weather.GetWindSpeed(), 30.0);
        return true;
    }

    override bool WeatherOnBeforeChange(EWeatherPhenomenon type, float actual, float change, float time)
    {
        if (!m_HCWeatherDaysActive) return super.WeatherOnBeforeChange(type, actual, change, time);
        if (!GetGame().IsServer() || m_Weather.GetMissionWeather() || m_Weather.GetWeatherUpdateFrozen()) return false;
        return HCWeatherDaysForecast(type);
    }

    protected override void CalculateVolFog(float lerpValue, float windMagnitude, float changeTime)
    {
        if (!m_HCWeatherDaysActive)
        {
            super.CalculateVolFog(lerpValue, windMagnitude, changeTime);
            return;
        }
        if (m_Weather.GetMissionWeather() || m_Weather.GetWeatherUpdateFrozen() || !m_Weather.IsDynVolFogEnabled()) return;
        float hour = GetGame().GetDayTime();
        float fog = HCObservedMorningFog(m_HCWeatherDay, hour, lerpValue, windMagnitude);
        float strength = HCAtmospherePolicy.FogStrength(fog);
        float transition = HCAtmospherePolicy.TransitionTime(changeTime);
        // Weather.c:360/:370 density percentages; ChernarusPlus.c:468 couples
        // both components to weather. No negative extra term or fixed haze floor.
        float density = HCAtmospherePolicy.DistanceDensity(hour, lerpValue, windMagnitude);
        m_Weather.SetDynVolFogDistanceDensity(HCAtmospherePolicy.VolDistanceDensity(density, strength), transition);
        m_Weather.SetDynVolFogHeightDensity(HCAtmospherePolicy.VolHeightDensity(lerpValue), transition);
        m_Weather.SetDynVolFogHeightBias(HCAtmospherePolicy.HeightBias(hour), transition);
    }
}
