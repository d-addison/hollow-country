// w45 #138/#203: same script layer as the base registry; no later-layer hook.
// Scoped controls reuse HCAdd/HCValid. The authoring JSON/validator scope is
// owned by the lead; exact integration rows are in the w45 report.
modded class HCOperatorSettingsRegistry
{
    protected static bool s_PerfRegistered;
    static void HCPerfInit()
    {
        HCInit();
        if (s_PerfRegistered) { return; }
        s_PerfRegistered = true;
        HCAdd("Performance.TickWeight_INFECTED", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_INTERIORS", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_SEARCH_BIND", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_SEARCH_MAINT", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_SEARCH_REFRESH", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_SEARCH_DETACHED", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_LOD_CLASSIFY", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_LOD_HERD", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_BASES", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_CONFLICT", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_TRADE", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_SITUATIONS", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_BASE_RAID", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_ROLES", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_FORMATION", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_CARFIX", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_HEARTH", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_INCIDENTS", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_INCIDENT_RESPONSE", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_AI_RESPAWN", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_SEARCH_COMPACT", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_SHELTER", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_AI_SITES", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_STORY_INDEX", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_AI_ROUTES", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_POLICE_BIND", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_ROADS", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_INFECTED_VARIETY", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_INFECTED_VARIETY_ROUTES", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_SITUATION_RUNTIME", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_SITUATION_SMOKE", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_ADMIN_VISITOR", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_TACTICS_SCAN", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_AI_TRADE_PRODUCER", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_CONVOY_ROUTE", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_CONVOY_RUN", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_SEARCH_COVERAGE", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_SEARCH_RETIREMENT", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_WILDLIFE", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_ZONE_GUARDS", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_AI_ROUTE_CACHE", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_ADMIN_TELEPORT", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_ADMIN_WORLD", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_SIGNS_OF_LIFE", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_ECOLOGY_TOWN", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_ECOLOGY_ANIMAL", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_ECOLOGY_PATH", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_ECOLOGY_MIGRATION", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_FORAGE", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_HORDE_REINFORCE", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_PICKERS", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_PICK_CARRY", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_PICK_HOUSES", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_MISSION_BEACON", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_NAV_INF", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.TickWeight_NAV_XAI", "int", 1, 1, 64, "HCPerfConfig");
        HCAdd("Performance.EnableSharedSaves", "bool", 1, 0, 1, "HCPerfConfig");
        HCAdd("Performance.SliceMs", "int", 4, 1, 10, "HCPerfConfig");
        HCAdd("Performance.StartupFrameMs", "int", 4, 1, 4, "HCPerfConfig");
        HCAdd("Performance.StartupDeadlineSeconds", "int", 30, 1, 300, "HCPerfConfig");
        HCAdd("Performance.SaveStageTargetMs", "int", 10, 1, 10, "HCPerfConfig");
        HCAdd("Performance.SaveReadSettleMs", "int", 1000, 0, 2000, "HCPerfConfig");
        HCAdd("Performance.HeavyTickBudgetMs", "int", 15, 0, 50, "HCPerfConfig");
        HCAdd("Performance.HeavyMaxWaitTicks", "int", 5, 1, 20, "HCPerfConfig");
        HCAdd("Performance.EcologyRowsPerTick", "int", 4, 1, 32, "HCPerfConfig");
        HCAdd("Performance.InteriorStepsPerTick", "int", 1, 1, 4, "HCPerfConfig");
        HCAdd("Performance.HoldoutRowsPerTick", "int", 1, 1, 4, "HCPerfConfig");
        HCAdd("Performance.InteriorPackOnlineMs", "int", 25, 1, 50, "HCPerfConfig");
        HCAdd("Performance.InteriorPackEmptyMs", "int", 150, 1, 250, "HCPerfConfig");
        HCAdd("Performance.InteriorPackUnitsPerTick", "int", 4096, 2, 65536, "HCPerfConfig");
        HCAdd("Performance.DebugSnapshotIntervalSeconds", "int", 300, 30, 3600, "HCPerfConfig");
    }
}
