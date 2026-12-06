// Legacy interiors-query.json registry hook; all query preferences are retired.
modded class HCOperatorSettingsRegistry
{
    protected static bool s_InteriorQueryRegistered;
    static void HCInteriorQueryInit()
    {
        HCInit();
        if (s_InteriorQueryRegistered) { return; }
        s_InteriorQueryRegistered = true;
        // UseSphereLookup is decode-only in HCInteriorQueryConfig, never registered or applied.
    }
}
