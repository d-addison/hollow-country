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
    protected string m_HCBackendReason;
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
        else if (m_HCBackendReason != "") { m_Status.HCPublish("ready", m_HCBackendReason); }
        else if (m_Data.HCSeasonPhaseCode() < 0) { m_Status.HCPublish("off", "HC6_NOT_ADMITTED"); }
        else { m_Status.HCPublish("ready", "season_snapshot_owned_runtime_pending"); }
    }

    override void RegisterUses()
    {
        super.RegisterUses();
        HCModuleReadiness.HCRegisterUse("WeatherDays", "backend_detected");
        HCModuleReadiness.HCRegisterUse("WeatherDays", "cold_applied");
        HCModuleReadiness.HCRegisterUse("WeatherDays", "snow_slot");
        HCModuleReadiness.HCRegisterUse("WeatherDays", "season_atmos");
        HCModuleReadiness.HCRegisterUse("WeatherDays", "season_resolved");
        HCModuleReadiness.HCRegisterUse("WeatherDays", "cover_slot");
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
        if (HCWeatherBackend.HCId() != "") { m_HCBackendReason = "weather_backend_" + HCWeatherBackend.HCId(); }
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
    protected float m_HCBaseMin[12];
    protected float m_HCBaseMax[12];
    protected bool m_HCColdBaseline;
    protected int m_HCColdPhase = -1;
    protected float m_HCVerifyAt;
    protected static bool m_HCColdReasserted;
    protected bool m_HCBackendColdRestored;
    protected bool m_HCUsedBackend;
    protected bool m_HCUsedCold;
    protected bool m_HCUsedSnow;
    protected bool m_HCUsedAtmos;
    protected bool m_HCGameplayTick;
    protected int m_HCSnowGrade = -1;
    protected float m_HCFogValues[4];
    protected float m_HCFogTimes[4];
    protected int m_HCFogSlots[4];
    protected bool m_HCFogWritten[4];
    protected int m_HCFogWrites;
    protected int m_HCFogSkipped;
    protected bool m_HCOwnVolFog;
    protected float m_HCObservedFog;
    protected ref HCSeasonAtmosRow m_HCAtmosRow;
    protected ref HCSeasonAtmosEvent m_HCAtmosEvent;
    protected float m_HCAtmosEnvelope;
    protected bool m_HCAtmosPulse;
    protected bool m_HCAtmosWrite;
    protected bool m_HCAtmosActive;
    protected bool m_HCAtmosDecided;
    protected int m_HCAtmosPhase = -2;
    protected int m_HCAtmosDay = -1;
    protected int m_HCAtmosStart;
    protected int m_HCAtmosSlot = -1;
    protected bool m_HCNightCapWritten;
    protected float m_HCNightCap;
    protected bool m_HCAtmosFading;
    protected bool m_HCStormWritten;
    protected float m_HCStormDensity;
    protected float m_HCStormThreshold;
    protected float m_HCStormTimeout;

    protected override void HCApplyNightLimits(bool force)
    {
        if (HCWeatherBackend.HCOwnsSky()) { return; }
        if (!m_HCWeatherDaysActive) { super.HCApplyNightLimits(force); return; }
        bool night = HCAtmospherePolicy.IsNight(GetGame().GetDayTime());
        float cap = 1;
        if (night)
        {
            cap = HCAtmospherePolicy.NightCloudCap();
            HCSeasonWorldProfile world = HCSeasonDirectorConfig.HCWorld();
            HCSeasonDirectorConfig config = HCSeasonDirectorConfig.HCGet();
            if (config.NightSnow && m_HCSnowGrade > 0 && HCSeasonPhaseCode() == 3 && world && world.Snow == "full") { cap = 0.65; }
        }
        m_HCNightLimited = night;
        if (!force && m_HCNightCapWritten && cap == m_HCNightCap) { return; }
        m_HCNightCap = cap;
        m_HCNightCapWritten = true;
        m_Weather.GetOvercast().SetLimits(0, cap);
        if (night && m_Weather.GetOvercast().GetActual() > cap) { m_Weather.GetOvercast().Set(cap, 60, 60); }
    }

    protected bool HCSnowOwned()
    {
        HCSeasonWorldProfile world = HCSeasonDirectorConfig.HCWorld();
        return world && world.Snow != "observe" && HCSeasonPhaseCode() >= 0;
    }

    protected void HCColdRestore(string reason)
    {
        if (!m_HCColdBaseline || m_HCColdPhase < 0) { return; }
        for (int month = 0; month < 12; month++)
        {
            m_MinTemps[month] = m_HCBaseMin[month];
            m_MaxTemps[month] = m_HCBaseMax[month];
        }
        m_EnTempUpdated = false;
        m_HCColdPhase = -1;
        Print("[HC Seasons] cold=restored reason=" + reason);
    }

    protected bool HCColdMatches(HCSeasonWorldProfile world, int phase, float scale)
    {
        for (int month = 0; month < 12; month++)
        {
            float low = HCSeasonColdPolicy.HCTarget(m_HCBaseMin[month], world.HCMin(phase), scale);
            float high = HCSeasonColdPolicy.HCTarget(m_HCBaseMax[month], world.HCMax(phase), scale);
            if (m_MinTemps[month] != low || m_MaxTemps[month] != high) { return false; }
        }
        return true;
    }

    protected void HCColdWrite(HCSeasonWorldProfile world, int phase, float scale)
    {
        for (int month = 0; month < 12; month++)
        {
            m_MinTemps[month] = HCSeasonColdPolicy.HCTarget(m_HCBaseMin[month], world.HCMin(phase), scale);
            m_MaxTemps[month] = HCSeasonColdPolicy.HCTarget(m_HCBaseMax[month], world.HCMax(phase), scale);
        }
        m_HCColdPhase = phase;
        m_EnTempUpdated = false;
    }

    protected void HCColdStep(int phase, bool verify)
    {
        if (HCWeatherBackend.HCOwnsTemperature())
        {
            if (!m_HCBackendColdRestored)
            {
                HCColdRestore("weather_backend");
                m_HCBackendColdRestored = true;
            }
            return;
        }
        HCSeasonDirectorConfig config = HCSeasonDirectorConfig.HCGet();
        HCSeasonWorldProfile world = HCSeasonDirectorConfig.HCWorld();
        if (!config.Enabled || !config.ColdEnabled || !world || !world.Cold || phase < 0)
        {
            string reason = "disabled";
            if (config.Enabled && config.ColdEnabled && world && world.Cold && phase < 0) { reason = "phase_unavailable"; }
            HCColdRestore(reason);
            return;
        }
        if (!m_HCColdBaseline)
        {
            // First apply is after native Init and CfgGameplay overrides.
            for (int month = 0; month < 12; month++)
            {
                m_HCBaseMin[month] = m_MinTemps[month];
                m_HCBaseMax[month] = m_MaxTemps[month];
            }
            m_HCColdBaseline = true;
        }
        if (phase != m_HCColdPhase) { HCColdWrite(world, phase, config.ColdScale); return; }
        if (!verify) { return; }
        if (!HCColdMatches(world, phase, config.ColdScale))
        {
            HCColdWrite(world, phase, config.ColdScale);
            if (!m_HCColdReasserted) { Print("[HC Seasons] season_cold_reasserted"); m_HCColdReasserted = true; }
        }
        if (m_HCGameplayTick && !m_HCUsedCold) { m_HCUsedCold = HCModuleReadiness.HCUseGuarded("WeatherDays", "cold_applied", this); }
    }

    protected void HCResetFogGating()
    {
        for (int setter = 0; setter < 4; setter++)
        {
            m_HCFogWritten[setter] = false;
        }
    }

    protected bool HCFogDue(int setter, float value)
    {
        HCSeasonDirectorConfig config = HCSeasonDirectorConfig.HCGet();
        float now = GetGame().GetTickTime();
        int slot = m_HCWeatherDay * 96 + m_HCWeatherSlot;
        bool due = !config.FogGating || !m_HCFogWritten[setter];
        if (Math.AbsFloat(value - m_HCFogValues[setter]) >= config.FogEpsilon) { due = true; }
        if (slot != m_HCFogSlots[setter] || now - m_HCFogTimes[setter] >= 60) { due = true; }
        if (!due) { m_HCFogSkipped++; return false; }
        m_HCFogValues[setter] = value;
        m_HCFogTimes[setter] = now;
        m_HCFogSlots[setter] = slot;
        m_HCFogWritten[setter] = true;
        m_HCFogWrites++;
        return true;
    }

    protected void HCAtmosLog(string state, int phase, int day, int slot, string reason = "")
    {
        if (!m_HCAtmosEvent) { return; }
        int heavy;
        int capped;
        if (m_HCAtmosEvent.Heavy) { heavy = 1; if (!HCSeasonDirectorConfig.HCGet().AtmosphereHeavyEvents) { capped = 1; } }
        string line = "[HC Seasons] atmos_event=" + m_HCAtmosEvent.Id + " phase=" + phase.ToString() + " state=" + state;
        line += " day=" + day.ToString() + " slot=" + slot.ToString() + " heavy=" + heavy.ToString() + " capped=" + capped.ToString();
        if (reason != "") { line += " reason=" + reason; }
        Print("" + line);
    }

    protected void HCAtmosStorm()
    {
        if (HCWeatherBackend.HCOwnsSky()) { return; }
        float density = 1.0;
        float threshold = m_WeatherDefaultSettings.m_StormThreshold;
        float timeout = HCWeatherConfig.HCGet().StormDurationSeconds;
        if (m_HCAtmosWrite && m_HCAtmosRow)
        {
            if (m_HCAtmosRow.StormDensity != -1) { density = m_HCAtmosRow.StormDensity; }
            if (m_HCAtmosRow.StormThreshold != -1) { threshold = m_HCAtmosRow.StormThreshold; }
            if (m_HCAtmosRow.StormTimeout != -1) { timeout = m_HCAtmosRow.StormTimeout; }
            if (m_HCAtmosActive && m_HCAtmosEvent.Storm != -1) { density = m_HCAtmosEvent.Storm; }
        }
        if (m_HCStormWritten && density == m_HCStormDensity && threshold == m_HCStormThreshold && timeout == m_HCStormTimeout) { return; }
        m_Weather.SetStorm(density, threshold, timeout);
        m_HCStormWritten = true;
        m_HCStormDensity = density;
        m_HCStormThreshold = threshold;
        m_HCStormTimeout = timeout;
    }

    // Slot-only, deterministic decision; references point into the process-owned data.
    protected bool HCAtmosDecide(int phase, int day, int slot, bool night)
    {
        HCSeasonDirectorConfig config = HCSeasonDirectorConfig.HCGet();
        HCSeasonWorldProfile world = HCSeasonDirectorConfig.HCWorld();
        bool enabled = config.Enabled && config.AtmosphereProfiles && phase >= 0 && world && world.Atmos != "none";
        bool phaseChanged = phase != m_HCAtmosPhase;
        bool previouslyActive = m_HCAtmosActive;
        bool wasActive = previouslyActive;
        float oldEnvelope = m_HCAtmosEnvelope;
        bool oldPulse = m_HCAtmosPulse;
        bool oldWrite = m_HCAtmosWrite;
        ref HCSeasonAtmosEvent previous = m_HCAtmosEvent;
        if (phaseChanged || day != m_HCAtmosDay || !enabled)
        {
            if (wasActive)
            {
                string endReason = "disabled";
                if (phaseChanged) { endReason = "phase_change"; }
                else if (day != m_HCAtmosDay) { endReason = "day_change"; }
                HCAtmosLog("end", m_HCAtmosPhase, day, slot, endReason);
                wasActive = false;
            }
            m_HCAtmosEvent = null;
            m_HCAtmosRow = null;
            if (enabled)
            {
                m_HCAtmosRow = HCSeasonAtmosData.HCRow(phase);
                int pickSeed = HCWeatherDays.Seed(day + 397);
                int startSeed = HCWeatherDays.Seed(day + 829);
                bool fogDay = HCWeatherDays.IsFogDay(day);
                if (pickSeed >= 0 && startSeed >= 0)
                {
                    m_HCAtmosEvent = HCSeasonAtmosData.HCPick(phase, pickSeed % 100, fogDay);
                    if (m_HCAtmosEvent) { m_HCAtmosStart = HCSeasonAtmosPolicy.HCStartSlot(m_HCAtmosEvent, startSeed); }
                }
            }
        }
        m_HCAtmosWrite = enabled && world.Atmos == "full" && m_HCAtmosRow && m_HCAtmosRow.HCFromFile;
        if (oldWrite && !m_HCAtmosWrite) { m_HCAtmosFading = true; }
        m_HCAtmosEnvelope = HCSeasonAtmosPolicy.HCEnvelope(m_HCAtmosEvent, m_HCAtmosStart, slot, night);
        m_HCAtmosPulse = HCSeasonAtmosPolicy.HCPulse(m_HCAtmosEvent, m_HCAtmosStart, slot);
        m_HCAtmosActive = m_HCAtmosEnvelope > 0;
        if (wasActive && !m_HCAtmosActive) { HCAtmosLog("end", phase, day, slot); }
        if (!wasActive && m_HCAtmosActive)
        {
            string state = "start";
            if (!m_HCAtmosDecided) { state = "resume"; }
            HCAtmosLog(state, phase, day, slot);
        }
        bool decisionChanged = phaseChanged || oldWrite != m_HCAtmosWrite || oldEnvelope != m_HCAtmosEnvelope || oldPulse != m_HCAtmosPulse || previous != m_HCAtmosEvent;
        if (phaseChanged || oldWrite != m_HCAtmosWrite || previouslyActive != m_HCAtmosActive || (previouslyActive && previous != m_HCAtmosEvent)) { HCAtmosStorm(); }
        m_HCAtmosPhase = phase;
        m_HCAtmosDay = day;
        m_HCAtmosSlot = slot;
        m_HCAtmosDecided = true;
        if (enabled && m_HCGameplayTick && !m_HCUsedAtmos) { m_HCUsedAtmos = HCModuleReadiness.HCUseGuarded("WeatherDays", "season_atmos", this); }
        return decisionChanged && (m_HCAtmosWrite || oldWrite);
    }

    protected float HCAtmosWeight(float cloud, float wind)
    {
        if (!m_HCAtmosWrite || !m_HCAtmosEvent || HCAtmospherePolicy.IsNight(GetGame().GetDayTime())) { return 0; }
        float weight = m_HCAtmosEnvelope;
        if (m_HCAtmosEvent.FogDayOnly) { weight *= HCAtmospherePolicy.FogWeatherWeight(cloud, wind); }
        return weight;
    }

    protected float HCAtmosFog(float baseline, float cloud, float wind)
    {
        float weight = HCAtmosWeight(cloud, wind);
        if (weight <= 0) { return baseline; }
        float high = 0.30;
        if (m_HCAtmosEvent.Heavy && HCSeasonDirectorConfig.HCGet().AtmosphereHeavyEvents) { high = 0.35; }
        float target = m_HCAtmosEvent.FogTarget;
        if (target != -1) { target = Math.Clamp(target, 0.005, high); }
        return HCSeasonAtmosPolicy.HCBlend(baseline, target, weight, 0.005, high);
    }

    protected void HCSeasonSummary()
    {
        HCSeasonDirectorConfig config = HCSeasonDirectorConfig.HCGet();
        if (!config.FogGating && (!config.Enabled || !config.AtmosphereProfiles)) { return; }
        string active = "none";
        string next = "none";
        int start = -1;
        if (m_HCAtmosEvent)
        {
            if (m_HCAtmosActive) { active = m_HCAtmosEvent.Id; }
            if (m_HCWeatherSlot < m_HCAtmosStart) { next = m_HCAtmosEvent.Id; start = m_HCAtmosStart; }
        }
        string line = "[HC Seasons] fog_writes=" + m_HCFogWrites.ToString() + " fog_skipped=" + m_HCFogSkipped.ToString();
        line += " atmos=" + active + " next=" + next + "@" + start.ToString();
        Print("" + line);
    }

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

    // Share the existing foreign-controller sky suspension; season authority
    // below deliberately excludes optional backend ownership.
    protected bool HCForeignWeather()
    {
        return m_Weather.GetMissionWeather() || m_Weather.GetWeatherUpdateFrozen() || HCWeatherBackend.HCOwnsSky();
    }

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
        if (HCWeatherBackend.HCOwnsSky() && m_Weather && !m_Weather.GetMissionWeather() && !m_Weather.GetWeatherUpdateFrozen()) { reason = "weather-backend-active"; return false; }
        if (m_HCWeatherDaysSuspended || !m_Weather) { return false; }
        if (HCForeignWeather()) { return false; }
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
        if (!GetGame() || !GetGame().IsServer()) { return; }
        HCWeatherBackend.HCDetect();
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
        HCSeasonDirectorConfig seasonConfig = HCSeasonDirectorConfig.HCGet();
        if (seasonConfig.Enabled && seasonConfig.AtmosphereProfiles) { HCSeasonAtmosData.HCLoad(); }
        HCResetFogGating();
        m_HCColdBaseline = false;
        m_HCAtmosPhase = -2;
        m_HCAtmosDecided = false;
        m_HCAtmosDay = -1;
        m_HCAtmosSlot = -1;
        m_HCVerifyAt = GetGame().GetTickTime() + 300;
        m_HCWeatherDaysActive = true;
        m_HCWeatherDaysSuspended = false;
        // The v1 super chain must also delegate to native/backend weather.
        m_HCAtmosphereStarted = !HCWeatherBackend.HCOwnsSky();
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
        if (!HCWeatherBackend.HCOwnsSky())
        {
            HCApplyNightLimits(true);
            m_Weather.GetRain().SetLimits(0.0, 0.9);
            HCWriteSnowLimits(0.0);
            m_Weather.GetWindMagnitude().SetLimits(0.0, 16.0);
            m_Weather.GetWindDirection().SetLimits(-3.14159, 3.14159);
            m_Weather.SetWindMaximumSpeed(16.0);
            m_HCStormWritten = false;
            HCAtmosStorm();
            m_Weather.SetRainThresholds(m_WeatherDefaultSettings.m_RainThreshold, 1.0, HCWeatherConfig.HCGet().RainStopSeconds);
            // Same bright-night baseline and owner as v1; personal light untouched.
            CfgGameplayHandler.m_Data.WorldsData.lightingConfig = 0;
        }
        HCTickWeatherDays(false);
    }

    // The old lifecycle may request startup after modules start. Do not start a
    // second queue or seed the v1 forecast over the selected V2 profile.
    override bool HCStartAtmosphere()
    {
        // v1 WeatherOnBeforeChange calls this before its own forecast writer.
        // Detect here too, so no start order can write v1 limits before the probe.
        HCWeatherBackend.HCDetect();
        if (HCWeatherBackend.HCOwnsSky()) { return false; }
        if (m_HCWeatherDaysActive) return true;
        return super.HCStartAtmosphere();
    }

    protected void HCWriteSnowLimits(float snowLimit)
    {
        if (HCWeatherBackend.HCOwnsSky() || !HCSnowOwned()) { return; }
        m_Weather.GetSnowfall().SetLimits(0.0, snowLimit);
        // Native Weather.c:321. Acquire thresholds with the first owned limits,
        // including recovery after Begin had no phase; retain stock wetness.
        if (!m_HCSnowLimitsWritten) { m_Weather.SetSnowfallThresholds(HCSeasonVisualPolicy.SNOW_CLOUD_THRESHOLD, 1.0, 30.0); }
        m_HCSnowLimit = snowLimit;
        m_HCSnowLimitsWritten = true;
    }

    protected void HCReleaseSnowLimits()
    {
        if (!m_HCSnowLimitsWritten) { return; }
        // Relinquish once. A foreign owner may have written before this same
        // tick; compare both native limits before clearing our seasonal cap.
        m_HCSnowLimitsWritten = false;
        if (!m_Weather || HCWeatherBackend.HCOwnsSky()) { return; }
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
        HCColdRestore("disabled");
        if (m_HCAtmosActive) { HCAtmosLog("end", m_HCAtmosPhase, m_HCWeatherDay, m_HCWeatherSlot, "disabled"); }
        m_HCAtmosWrite = false;
        m_HCAtmosActive = false;
        m_HCAtmosEvent = null;
        m_HCAtmosRow = null;
        if (!HCWeatherBackend.HCOwnsSky()) { HCAtmosStorm(); }
        HCReleaseSnowLimits();
        m_HCWeatherDaysActive = false;
        HCPublishSeason();
        if (m_HCVisualSeasons) { m_HCVisualSeasons.HCStop(); }
        HCStopAtmosphere();
    }

    void HCTickWeatherDays(bool gameplay = true)
    {
        m_HCGameplayTick = gameplay;
        HCEnsureSteps();
        int tickStarted = TickCount(0);
        HCMeasuredTick();
        m_HCSteps.HCEndTick(TickCount(tickStarted));
    }

    protected void HCMeasuredTick()
    {
        if (!m_HCWeatherDaysActive || !GetGame() || !GetGame().IsServer()) return;
        if (m_HCGameplayTick && !m_HCUsedBackend && HCWeatherBackend.HCId() != "") { m_HCUsedBackend = HCModuleReadiness.HCUseGuarded("WeatherDays", "backend_detected", this); }
        // The season clock counts server running time, so it ticks even while a
        // foreign controller holds the sky.
        int stepStarted = TickCount(0);
        if (m_HCGameplayTick && m_HCVisualSeasons) { m_HCVisualSeasons.HCTick(); }
        bool verify = GetGame().GetTickTime() >= m_HCVerifyAt;
        HCColdStep(HCSeasonPhaseCode(), verify);
        if (verify)
        {
            HCSeasonSummary();
            m_HCVerifyAt = GetGame().GetTickTime() + 300;
        }
        HCMeasureStep(m_HCStep_seasons, "visual_seasons", stepStarted);
        stepStarted = TickCount(0);
        HCPublishSeason();
        HCMeasureStep(m_HCStep_publish, "season_publish", stepStarted);
        if (HCForeignWeather())
        {
            if (!m_HCWeatherDaysSuspended)
            {
                HCReleaseSnowLimits();
                if (m_Weather.GetMissionWeather() || m_Weather.GetWeatherUpdateFrozen()) { Print("[HollowCountry] V2 weather suspended: foreign mission weather/frozen controller"); }
                else { Print("[HollowCountry] V2 weather suspended: weather backend " + HCWeatherBackend.HCId() + " owns the sky"); }
            }
            m_HCForecastNext = -1;
            m_HCForecastRestart = true;
            m_HCWeatherDaysSuspended = true;
            return;
        }
        if (m_HCWeatherDaysSuspended) { HCResetFogGating(); }
        if (m_HCSnowLimitsWritten && HCSeasonPhaseCode() < 0)
        {
            HCReleaseSnowLimits();
            Print("[HC Seasons] snow=released reason=phase_unavailable");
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
        m_HCObservedFog = HCObservedMorningFog(day, hour, cloud, m_Weather.GetWindSpeed());
        float fog = m_HCObservedFog;
        // Native Weather.c:65-74 holds actual inside the cap. This also bounds
        // lingering native interpolation after wind rises or the morning ends.
        int slot = (int)Math.Floor(hour * 4);
        bool fogHandled;
        HCSeasonDirectorConfig tickConfig = HCSeasonDirectorConfig.HCGet();
        if (!tickConfig.FogGating && (!tickConfig.Enabled || !tickConfig.AtmosphereProfiles))
        {
            m_Weather.GetFog().SetLimits(0, fog);
            fogHandled = true;
        }
        if (changed || boundary || slot != m_HCWeatherSlot || m_HCWeatherDaysSuspended || m_HCForecastRestart)
        {
            m_HCWeatherSlot = slot;
            stepStarted = TickCount(0);
            bool atmosChanged;
            if (slot != m_HCAtmosSlot || day != m_HCAtmosDay || seasonCode != m_HCAtmosPhase || boundary)
            {
                atmosChanged = HCAtmosDecide(seasonCode, day, slot, HCAtmospherePolicy.IsNight(hour));
            }
            HCSeasonDirectorConfig seasonConfig = HCSeasonDirectorConfig.HCGet();
            m_HCSnowGrade = -1;
            if (seasonConfig.Enabled && seasonConfig.SnowVariety)
            {
                int daySeed = HCWeatherDays.Seed(day);
                m_HCSnowGrade = HCSeasonAtmosPolicy.HCSnowGrade(daySeed, slot);
                if (m_HCGameplayTick && !m_HCUsedSnow) { m_HCUsedSnow = HCModuleReadiness.HCUseGuarded("WeatherDays", "snow_slot", this); }
            }
            float snowLimit = 0.0;
            if (phase == "winter") { snowLimit = HCSeasonVisualPolicy.WINTER_SNOWFALL; }
            if (m_HCSnowGrade >= 0 && phase == "winter") { snowLimit = 0.85; }
            HCSeasonWorldProfile world = HCSeasonDirectorConfig.HCWorld();
            if (world && world.Snow == "none") { snowLimit = 0; }
            if (m_HCSnowGrade >= 0 && m_HCAtmosWrite && m_HCAtmosEvent && m_HCAtmosEnvelope > 0 && m_HCAtmosEvent.Snow > snowLimit) { snowLimit = m_HCAtmosEvent.Snow; }
            HCApplyNightLimits(false);
            HCWriteSnowLimits(snowLimit);
            HCMeasureStep(m_HCStep_snow_limits, "snow_limits", stepStarted);
            stepStarted = TickCount(0);
            fog = HCAtmosFog(fog, cloud, m_Weather.GetWindSpeed());
            float fogTime = 30.0;
            if (m_HCAtmosWrite || m_HCAtmosFading) { fogTime = 60; }
            float fogLimit = fog;
            if (m_HCAtmosWrite || m_HCAtmosFading) { fogLimit = Math.Max(fogLimit, m_Weather.GetFog().GetActual()); }
            if (!fogHandled && HCFogDue(0, fogLimit)) { m_Weather.GetFog().SetLimits(0, fogLimit); }
            fogHandled = true;
            m_Weather.GetFog().Set(fog, fogTime, 0.0);
            HCMeasureStep(m_HCStep_volfog, "fog_target", stepStarted);
            HCModuleReadiness.HCUse("WeatherDays", "profile_applied");
            // Slot-only updates retain the original forecast cadence.
            if (changed || boundary || atmosChanged || m_HCWeatherDaysSuspended || m_HCForecastRestart)
            {
                m_HCForecastNext = 0;
            }
            m_HCForecastRestart = false;
        }
        // Gate each setter independently; retain actual while a layered target fades out.
        fog = HCAtmosFog(m_HCObservedFog, cloud, m_Weather.GetWindSpeed());
        if (m_HCAtmosFading && m_Weather.GetFog().GetActual() <= fog) { m_HCAtmosFading = false; }
        if (m_HCAtmosWrite || m_HCAtmosFading) { fog = Math.Max(fog, m_Weather.GetFog().GetActual()); }
        stepStarted = TickCount(0);
        if (!fogHandled && HCFogDue(0, fog)) { m_Weather.GetFog().SetLimits(0.0, fog); }
        HCMeasureStep(m_HCStep_volfog, "fog_limits", stepStarted);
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
        m_HCOwnVolFog = true;
        CalculateVolFog(cloud, m_Weather.GetWindSpeed(), 0.0);
        m_HCOwnVolFog = false;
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
        if (HCWeatherBackend.HCOwnsSky()) { return false; }
        float hour = GetGame().GetDayTime();
        float cloud = m_Weather.GetOvercast().GetActual();
        float wind = m_Weather.GetWindSpeed();
        string phase = HCSeasonVisualPolicy.HCPhaseName(HCSeasonPhaseCode());
        bool night = HCAtmospherePolicy.IsNight(hour);
        HCSeasonDirectorConfig config = HCSeasonDirectorConfig.HCGet();
        float weight = HCAtmosWeight(cloud, wind);
        float target;
        if (type == EWeatherPhenomenon.OVERCAST)
        {
            target = HCWeatherDays.HCSeasonCloud(phase, m_HCWeatherProfile, m_Weather.GetTime(), hour);
            if (m_HCAtmosWrite && m_HCAtmosRow)
            {
                target = Math.Min(target, m_HCAtmosRow.CloudCeiling);
                if (night && m_HCAtmosRow.NightCloud != -1) { target = m_HCAtmosRow.NightCloud; }
                if (weight > 0) { target = HCSeasonAtmosPolicy.HCBlend(target, m_HCAtmosEvent.Cloud, weight, 0.25, 0.98); }
                target = HCAtmospherePolicy.NightCapped(target, hour);
            }
            HCSeasonWorldProfile snowWorld = HCSeasonDirectorConfig.HCWorld();
            if ((!night || config.NightSnow) && m_HCSnowGrade > 0 && phase == "winter" && snowWorld && snowWorld.Snow == "full")
            {
                target = Math.Max(target, HCSeasonVisualPolicy.SNOW_CLOUD_THRESHOLD + 0.05);
                if (night) { target = Math.Min(target, 0.65); }
            }
            m_Weather.GetOvercast().Set(target, 300.0, 300.0);
        }
        else if (type == EWeatherPhenomenon.RAIN)
        {
            target = HCWeatherDays.HCSeasonRain(phase, m_HCWeatherProfile, cloud, hour);
            if (weight > 0 && m_HCAtmosPulse) { target = HCSeasonAtmosPolicy.HCBlend(target, m_HCAtmosEvent.RainTarget, weight, 0, 0.9); }
            m_Weather.GetRain().Set(target, 180.0, 120.0);
        }
        else if (type == EWeatherPhenomenon.WIND_MAGNITUDE)
        {
            target = HCWeatherDays.WindTarget(m_HCWeatherProfile, cloud, hour);
            if (m_HCAtmosWrite && m_HCAtmosRow)
            {
                target = Math.Clamp(target * m_HCAtmosRow.WindScale, 2, 16);
                if (night && m_HCAtmosRow.NightWind != -1) { target = m_HCAtmosRow.NightWind; }
                if (weight > 0) { target = HCSeasonAtmosPolicy.HCBlend(target, m_HCAtmosEvent.Wind, weight, 2, 16); }
            }
            m_Weather.GetWindMagnitude().Set(target, 180.0, 120.0);
        }
        else if (type == EWeatherPhenomenon.FOG)
        {
            target = HCObservedMorningFog(m_HCWeatherDay, hour, cloud, wind);
            target = HCAtmosFog(target, cloud, wind);
            float fogTime = 30;
            if (m_HCAtmosWrite || m_HCAtmosFading) { fogTime = 60; }
            m_Weather.GetFog().Set(target, fogTime, 0.0);
        }
        else if (type == EWeatherPhenomenon.WIND_DIRECTION)
            m_Weather.GetWindDirection().Set(HCAtmospherePolicy.WindDirectionTarget(m_Weather.GetTime()), 300.0, 300.0);
        else if (type == EWeatherPhenomenon.SNOWFALL)
        {
            if (HCSnowOwned())
            {
                target = HCWeatherDays.HCSeasonSnow(phase, m_HCWeatherProfile, cloud, hour, m_HCSnowGrade, config.NightSnow, config.CalmSnow);
                if (m_HCSnowGrade >= 0 && weight > 0 && m_HCAtmosPulse) { target = HCSeasonAtmosPolicy.HCBlend(target, m_HCAtmosEvent.Snow, weight, 0, 0.85); }
                HCSeasonWorldProfile world = HCSeasonDirectorConfig.HCWorld();
                if (world.Snow == "none") { target = 0; }
                m_Weather.GetSnowfall().Set(target, 300.0, 300.0);
            }
        }
        else if (type != EWeatherPhenomenon.VOLFOG_HEIGHT_DENSITY && type != EWeatherPhenomenon.VOLFOG_DISTANCE_DENSITY && type != EWeatherPhenomenon.VOLFOG_HEIGHT_BIAS)
            return false;
        m_HCOwnVolFog = true;
        CalculateVolFog(cloud, wind, 30.0);
        m_HCOwnVolFog = false;
        return true;
    }

    override bool WeatherOnBeforeChange(EWeatherPhenomenon type, float actual, float change, float time)
    {
        if (!m_HCWeatherDaysActive) return super.WeatherOnBeforeChange(type, actual, change, time);
        if (!GetGame().IsServer()) return false;
        if (HCForeignWeather())
        {
            if (HCWeatherBackend.HCOwnsSky()) { return super.WeatherOnBeforeChange(type, actual, change, time); }
            return false;
        }
        return HCWeatherDaysForecast(type);
    }

    protected override void CalculateVolFog(float lerpValue, float windMagnitude, float changeTime)
    {
        if (!m_HCWeatherDaysActive)
        {
            super.CalculateVolFog(lerpValue, windMagnitude, changeTime);
            return;
        }
        if (HCForeignWeather())
        {
            if (HCWeatherBackend.HCOwnsSky()) { super.CalculateVolFog(lerpValue, windMagnitude, changeTime); }
            return;
        }
        if (!m_Weather.IsDynVolFogEnabled()) return;
        float hour = GetGame().GetDayTime();
        float fog = m_HCObservedFog;
        if (!m_HCOwnVolFog) { fog = HCObservedMorningFog(m_HCWeatherDay, hour, lerpValue, windMagnitude); }
        float strength = HCAtmospherePolicy.FogStrength(fog);
        float transition = HCAtmospherePolicy.TransitionTime(changeTime);
        // Weather.c:360/:370 density percentages; ChernarusPlus.c:468 couples
        // both components to weather. No negative extra term or fixed haze floor.
        float density = HCAtmospherePolicy.DistanceDensity(hour, lerpValue, windMagnitude);
        float distance = HCAtmospherePolicy.VolDistanceDensity(density, strength);
        float height = HCAtmospherePolicy.VolHeightDensity(lerpValue);
        float bias = HCAtmospherePolicy.HeightBias(hour);
        float weight = HCAtmosWeight(lerpValue, windMagnitude);
        if (m_HCAtmosWrite && m_HCAtmosRow)
        {
            distance = Math.Clamp(distance * m_HCAtmosRow.VolDistanceScale, 0.001, 0.018);
            float morning = HCAtmospherePolicy.MorningWeight(hour);
            bias = Math.Clamp(bias + m_HCAtmosRow.MorningBiasLift * morning, 50, 200);
            if (weight > 0)
            {
                float distanceMax = 0.018;
                float heightMin = 0.9;
                if (m_HCAtmosEvent.Heavy && HCSeasonDirectorConfig.HCGet().AtmosphereHeavyEvents) { distanceMax = 0.05; heightMin = 0.8; }
                float distanceTarget = m_HCAtmosEvent.VolDistance;
                float heightTarget = m_HCAtmosEvent.HeightDensity;
                if (distanceTarget != -1) { distanceTarget = Math.Clamp(distanceTarget, 0.001, distanceMax); }
                if (heightTarget != -1) { heightTarget = Math.Clamp(heightTarget, heightMin, 1); }
                distance = HCSeasonAtmosPolicy.HCBlend(distance, distanceTarget, weight, 0.001, distanceMax);
                height = HCSeasonAtmosPolicy.HCBlend(height, heightTarget, weight, heightMin, 1);
                bias = HCSeasonAtmosPolicy.HCBlend(bias, m_HCAtmosEvent.HeightBias, weight, 50, 90);
            }
        }
        HCSeasonDirectorConfig config = HCSeasonDirectorConfig.HCGet();
        if ((m_HCOwnVolFog && config.FogGating) || m_HCAtmosWrite || m_HCAtmosFading) { transition = Math.Max(60, transition); }
        // Native caller retains the original override contract; gate HC-owned calls only.
        if (!m_HCOwnVolFog || HCFogDue(1, distance)) { m_Weather.SetDynVolFogDistanceDensity(distance, transition); }
        if (!m_HCOwnVolFog || HCFogDue(2, height)) { m_Weather.SetDynVolFogHeightDensity(height, transition); }
        if (!m_HCOwnVolFog || HCFogDue(3, bias)) { m_Weather.SetDynVolFogHeightBias(bias, transition); }
    }
}
