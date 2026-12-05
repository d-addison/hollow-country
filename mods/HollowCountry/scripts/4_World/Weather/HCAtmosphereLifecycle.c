// HCServer is authored (4_World/Core/HCServer.c); no HCModule registration.
// Native snapshot: ~/.cache/hollow-country/native-scripts/scripts-1.30.164289/
// 3_Game/Global/Game.c:1093 GetMission; 3_Game/gameplay.c:742 GetWorldData;
// world owner via HCWorldProfile.AtmosphereOwner (3_Game, authored);
// 1_Core/proto/EnScript.c:94 Class.Cast;
// 5_Mission/mission/missionBase.c:188 implementation returns the world instance.
// Native MissionServer.OnInit loads cfgGameplay before core startup:
// 5_Mission/mission/missionServer.c:85-96, :161-166.
modded class HCServer
{
    override void Start()
    {
        super.Start();
        if (!HCAtmosphereQualification.Enabled())
        {
            // Enabled() prints the gate that refused (settings, world, opt-in, weather owner) once.
            Print("[HollowCountry][Atmosphere] not started: qualification gates not admitted (see the Atmosphere reason line above when a gate refused); vanilla weather retained");
            return;
        }
        // Map-agnostic B.5: no reviewed atmosphere owner means vanilla weather stays in charge.
        if (!HCAtmosphereQualification.OwnerReviewed())
        {
            Print("[HollowCountry][Atmosphere] not started: reason=world_unreviewed; vanilla weather retained");
            return;
        }
        Mission atmosphereMission = GetGame().GetMission();
        if (!atmosphereMission)
        {
            Print("[HollowCountry][Atmosphere] not started: mission_unavailable; vanilla weather retained");
            return;
        }
        ChernarusPlusData atmosphereData = ChernarusPlusData.Cast(atmosphereMission.GetWorldData());
        if (atmosphereData)
            atmosphereData.HCStartAtmosphere();
    }

    override void Stop()
    {
        // Stop the weather owner first (removes its queued check), then the server.
        if (GetGame())
        {
            Mission stopMission = GetGame().GetMission();
            if (stopMission)
            {
                ChernarusPlusData stopData = ChernarusPlusData.Cast(stopMission.GetWorldData());
                if (stopData)
                    stopData.HCStopAtmosphere();
            }
        }
        super.Stop();
    }
}
