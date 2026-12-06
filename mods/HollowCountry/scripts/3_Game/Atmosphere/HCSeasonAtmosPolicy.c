// Pure deterministic policy: no clock, weather, file access or retained decision.
class HCSeasonAtmosPolicy
{
    static int HCStartSlot(HCSeasonAtmosEvent row, int seed)
    {
        return row.StartSlotMin + seed % (row.StartSlotMax - row.StartSlotMin + 1);
    }
    static float HCEnvelope(HCSeasonAtmosEvent row, int start, int slot, bool night)
    {
        if (!row || night || slot < start || slot >= start + row.PeakSlots + 2 * row.RampSlots) { return 0; }
        int elapsed = slot - start;
        if (elapsed < row.RampSlots) { return (elapsed + 1.0) / (row.RampSlots + 1.0); }
        int remaining = start + row.PeakSlots + 2 * row.RampSlots - slot;
        if (remaining <= row.RampSlots) { return remaining / (row.RampSlots + 1.0); }
        return 1;
    }
    static float HCBlend(float baseline, float target, float envelope, float low, float high)
    {
        if (target == -1 || envelope <= 0) { return baseline; }
        return Math.Clamp(baseline + (target - baseline) * envelope, low, high);
    }
    static bool HCPulse(HCSeasonAtmosEvent row, int start, int slot)
    {
        if (!row || row.PulsePeriod == 0) { return true; }
        int elapsed = slot - start;
        return elapsed % row.PulsePeriod < row.PulseOn;
    }
    static int HCSnowGrade(int daySeed, int slot)
    {
        int roll = (daySeed + slot * 7919) % 100;
        if (roll < 40) { return 0; }
        if (roll < 70) { return 1; }
        if (roll < 90) { return 2; }
        return 3;
    }
}
