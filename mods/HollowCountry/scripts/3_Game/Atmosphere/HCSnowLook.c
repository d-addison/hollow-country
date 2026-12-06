// Cosmetic client-local scale only. Native scripts-1.30.164423:
// WorldData.c:195-214 owns SetSnowflakeScale and vanilla's 0.50..1.25 band;
// DayZGame.c:3016-3021 calls these hooks only on client/offline.
// Weather.c:192 GetSnowfall, :38 GetActual; 1_Core/proto/EnMath.c:540,608
// Clamp/Lerp. No direct weather writes here.
// No higher-layer references, allocation, IO, logs or counters in the hooks.
class HCSnowLook
{
    protected static int s_Phase = -1;
    protected static int s_Source = -1;
    protected static bool s_V2;
    protected static bool s_Valid;
    protected static bool s_Grade;
    protected static bool s_Preference = true;
    protected static bool s_Alive;
    protected static bool s_Running;
    protected static bool s_Applied;
    protected static float s_Snow;
    protected static float s_Elapsed = 1.0;
    protected static float s_Blend;

    static void HCSnapshot(int phase, int source, bool v2, bool valid)
    {
        s_Phase = phase;
        s_Source = source;
        s_V2 = v2;
        s_Valid = valid;
    }

    static void HCPresentation(bool grade, bool preference, bool alive)
    {
        s_Running = true;
        s_Grade = grade;
        s_Preference = preference;
        s_Alive = alive;
        if (!alive) { s_Blend = 0.0; }
    }

    // Numeric reasons keep the native frame path free of strings.
    static int HCReason()
    {
        if (!s_Running) { return 0; }
        if (!s_Alive) { return 1; }
        if (!s_Grade) { return 2; }
        if (!s_Preference) { return 3; }
        if (!s_V2) { return 4; }
        if (!s_Valid) { return 5; }
        if (s_Phase != 3 || s_Source < 0) { return 6; }
        if (!(s_Snow > 0.05)) { return 7; }
        return 8;
    }

    static bool HCApplied() { return s_Applied; }

    static void HCAdvance(Weather weather, float timeslice)
    {
        if (!s_Running || !weather || !(timeslice > 0.0)) { return; }
        s_Elapsed = s_Elapsed + timeslice;
        if (s_Elapsed >= 1.0)
        {
            s_Elapsed = 0.0;
            Snowfall snowfall = weather.GetSnowfall();
            s_Snow = 0.0;
            if (snowfall) { s_Snow = snowfall.GetActual(); }
        }
        float endpoint = s_Blend - 1.0;
        if (HCReason() == 8) { endpoint = s_Blend + 1.0; }
        // Endpoints one unit apart: lerp advances timeslice/10 blend units.
        // One multiply, one lerp, one clamp per frame; full fade is 10 s.
        float step = timeslice * 0.1;
        float blend = Math.Lerp(s_Blend, endpoint, step);
        s_Blend = Math.Clamp(blend, 0.0, 1.0);
    }

    // Pure math port: blend zero preserves the exact super result.
    static float HCCompute(float base, float snow01, float blend)
    {
        if (blend == 0.0) { return base; }
        float scale = base * (1.0 + 0.25 * snow01 * blend);
        return Math.Clamp(scale, base, 1.25);
    }

    static float HCScale(float base)
    {
        if (s_Blend == 0.0 || !s_Running || !s_Alive) { return base; }
        // A super-chain base above 1.25 cannot both be preserved and capped;
        // cap wins while blended. Stock base is always <=1.25.
        float scale = HCCompute(base, s_Snow, s_Blend);
        if (scale > base) { s_Applied = true; }
        return scale;
    }

    static void HCReset()
    {
        s_Phase = -1;
        s_Source = -1;
        s_V2 = false;
        s_Valid = false;
        s_Grade = false;
        s_Preference = true;
        s_Alive = false;
        s_Running = false;
        s_Applied = false;
        s_Snow = 0.0;
        s_Elapsed = 1.0;
        s_Blend = 0.0;
    }
}

modded class WorldData
{
    override float ComputeSnowflakeScale(Weather weather)
    {
        float base = super.ComputeSnowflakeScale(weather);
        return HCSnowLook.HCScale(base);
    }

    override void UpdateWeatherEffects(Weather weather, float timeslice)
    {
        HCSnowLook.HCAdvance(weather, timeslice);
        super.UpdateWeatherEffects(weather, timeslice);
    }
}
