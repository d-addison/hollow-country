// Pure math. Baselines and all writes belong to the single WorldData owner.
class HCSeasonColdPolicy
{
    static float HCTarget(float baseline, float profile, float scale)
    {
        return baseline + (profile - baseline) * scale;
    }
}
