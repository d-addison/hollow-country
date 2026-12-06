// Map-agnostic phase 1 (P1-A): the one source of truth for which world the runtime is on and
// what its extents, data root and road file are. Static, resolved once on first use with a game
// present, never re-resolved. P2-A resolves profile admission once at server startup.
//
// Native APIs (scripts-1.30.164423, identical in 164289): 3_Game/Global/Game.c:931 GetWorld(),
// :934 string GetWorldName(); 3_Game/Global/World.c:82 proto int GetWorldSize().
// World names are canonicalised through HCBuildIdentity.CanonicalWorld (lowercase).
//
// Reviewed table (code, not JSON, so it cannot fail to load):
//   chernarusplus: size 15360 and loose bound 16000 as literals, so every former constant keeps its
//                  exact value even if GetWorldSize() disagrees; atmosphere owner chernarusplus;
//                  data root $mission:hollow-country/; road file ChernarusPlus.roads; cp_ surfaces.
//   any other:     size = GetWorldSize() (0 when the world is unavailable, so every bounds check is
//                  false); loose bound = size + LOOSE_MARGIN (the 640 m Chernarus has between 15360 and
//                  16000), never clamped to 16000; no atmosphere owner; data root
//                  $mission:hollow-country/worlds/<world>/; road file <world>.roads; no surfaces.
// Official worlds (native 4_World/Classes/Worlds/{ChernarusPlus,Enoch,Sakhal,Nasdara}.c), with sizes
// measured from their areaflags.map headers: chernarusplus 15360, enoch 12800, sakhal 15360,
// nasdara 16384. Only chernarusplus is legacy; enoch, sakhal and nasdara take the native size, and
// [HC World] prints native_size so a boot shows it agreeing with the measured value. Nasdara (16384,
// stock placements to z 15842) is wider than the legacy 16000 bound, so that bound is never reused.
// The method is WorldName(), not World(): a method named like the engine class World would make
// unqualified calls resolve to the type (HC-E007).
// Read DTO deliberately omits informational FirstBootUtc: unknown keys (including a future or
// oddly typed timestamp) must not affect identity admission. No nonzero loaded defaults.
class HCWorldProfileMarker
{
    int Version;
    string WorldName;
}

class HCWorldProfile
{
    static const string LEGACY_WORLD = "chernarusplus";
    static const string SHARED_ROOT = "$mission:hollow-country/";
    // Margin between Size() and LooseMax() on non-legacy worlds: 16000 - 15360 on chernarusplus.
    static const int LOOSE_MARGIN = 640;

    protected static bool s_Resolved;
    protected static bool s_Reported;
    protected static bool s_Legacy;
    protected static bool s_NativeKnown;
    protected static int s_NativeSize;
    protected static int s_Size;
    protected static int s_LooseMax;
    protected static string s_World;
    protected static string s_Atmosphere;
    protected static string s_DataRoot;
    protected static string s_RoadFile;

    static const string PROFILE_ROOT = "$profile:HollowCountry";
    static const string MARKER_PATH = "$profile:HollowCountry/world-identity.json";
    protected static bool s_ProfileResolved;
    protected static bool s_ProfileAdmitted = true;
    protected static string s_ProfileState = "unknown";
    protected static string s_ProfileReason;

    // These getters never cause IO. Clients and callers before server resolution stay unchanged.
    static bool ProfileAdmitted() { return s_ProfileAdmitted; }
    static string ProfileReason() { return s_ProfileReason; }

    // Fixed legacy indicator: no settings, logs, defaults or directory traversal.
    protected static bool HCHasWorldState()
    {
        if (FileExist("$profile:HollowCountry/world.json")) { return true; }
        if (FileExist("$profile:HollowCountry/world.json.bak")) { return true; }
        if (FileExist("$profile:HollowCountry/world.json.tmp")) { return true; }
        if (FileExist("$profile:HollowCountry/escalation.json")) { return true; }
        if (FileExist("$profile:HollowCountry/escalation.json.bak")) { return true; }
        if (FileExist("$profile:HollowCountry/escalation.json.tmp")) { return true; }
        if (FileExist("$profile:HollowCountry/settlement-decay.json")) { return true; }
        if (FileExist("$profile:HollowCountry/settlement-decay.json.bak")) { return true; }
        if (FileExist("$profile:HollowCountry/settlement-decay.json.tmp")) { return true; }
        if (FileExist("$profile:HollowCountry/dead-drops.json")) { return true; }
        if (FileExist("$profile:HollowCountry/dead-drops.json.bak")) { return true; }
        if (FileExist("$profile:HollowCountry/dead-drops.json.tmp")) { return true; }
        return FileExist("$profile:HollowCountry/Groups/state/");
    }

    // Raw native IO is the sole exemption from the profile gate; startup only, <=4096 bytes.
    protected static bool HCReadMarker(string path, out string world, out string text)
    {
        if (!HCGroupIO.HCReadRaw(path, 4096, text)) { return false; }
        if (!HCGroupIO.HCLooksWholeObject(path, 4096)) { return false; }
        HCWorldProfileMarker marker;
        string error;
        if (!JsonFileLoader<HCWorldProfileMarker>.LoadData(text, marker, error) || !marker) { return false; }
        if (marker.Version < 1 || marker.WorldName == "") { return false; }
        string canonical = HCBuildIdentity.CanonicalWorld(marker.WorldName);
        if (marker.WorldName != canonical) { return false; }
        world = marker.WorldName;
        return true;
    }

    protected static bool HCPromoteMarker(string intended, string intendedWorld)
    {
        // CopyFile documents no overwrite (EnSystem.c:531); delete first like every store writer.
        // Only reached when the primary is missing or invalid (an invalid one is already kept as
        // .invalid); a crash between the two leaves the verified .tmp, which the next boot promotes.
        if (FileExist(MARKER_PATH) && !DeleteFile(MARKER_PATH)) { return false; }
        if (!CopyFile(MARKER_PATH + ".tmp", MARKER_PATH)) { return false; }
        string actual;
        string actualWorld;
        if (!HCReadMarker(MARKER_PATH, actualWorld, actual)) { return false; }
        if (actual != intended || actualWorld != intendedWorld) { return false; }
        return DeleteFile(MARKER_PATH + ".tmp");
    }

    protected static bool HCWriteMarker(int nowUtc)
    {
        if (!FileExist(PROFILE_ROOT) && !MakeDirectory(PROFILE_ROOT)) { return false; }
        string intended = "{\"Version\":1,\"WorldName\":\"" + s_World;
        intended += "\",\"FirstBootUtc\":" + nowUtc.ToString() + "}";
        FileHandle handle = OpenFile(MARKER_PATH + ".tmp", FileMode.WRITE);
        if (!handle) { return false; }
        FPrint(handle, intended);
        CloseFile(handle);
        string staged;
        string stagedWorld;
        if (!HCReadMarker(MARKER_PATH + ".tmp", stagedWorld, staged)) { return false; }
        if (staged != intended || stagedWorld != s_World) { return false; }
        return HCPromoteMarker(intended, s_World);
    }

    protected static void HCRefuseProfile(string state, string reason, string markerWorld = "")
    {
        s_ProfileState = state;
        s_ProfileAdmitted = false;
        s_ProfileReason = reason;
        string line = "[HC World] " + reason;
        if (reason == "profile_world_mismatch") { line += " profile=" + markerWorld; }
        line += " world=" + s_World;
        line += " action=move_profile_HollowCountry";
        Print("" + line);
    }

    // Called once in HCServer.Start, before any profile self-test/settings/module activity.
    // nowUtc comes from 4_World; this 3_Game class must never call HCGroupClock.
    static void HCResolveProfile(int nowUtc)
    {
        if (s_ProfileResolved) { return; }
        if (GetGame() && !GetGame().IsServer()) { return; }
        s_ProfileResolved = true;
        HCResolve();
        if (s_World == "")
        {
            HCRefuseProfile("unknown", "profile_world_unknown");
            return;
        }
        bool hasMarker = FileExist(MARKER_PATH);
        string markerWorld;
        string markerText;
        bool valid = false;
        if (hasMarker) { valid = HCReadMarker(MARKER_PATH, markerWorld, markerText); }
        if (!valid)
        {
            string pendingWorld;
            string pendingText;
            if (HCReadMarker(MARKER_PATH + ".tmp", pendingWorld, pendingText))
            {
                // A foreign pending marker cannot authorize writes on this world.
                if (pendingWorld != s_World)
                {
                    HCRefuseProfile("mismatch", "profile_world_mismatch", pendingWorld);
                    return;
                }
                if (HCPromoteMarker(pendingText, pendingWorld))
                {
                    valid = true;
                    markerWorld = pendingWorld;
                    Print("[HC World] profile_marker action=promoted_tmp");
                }
            }
        }
        if (valid)
        {
            if (markerWorld != s_World) { HCRefuseProfile("mismatch", "profile_world_mismatch", markerWorld); return; }
            s_ProfileState = "marker";
            return;
        }
        if (hasMarker && !s_Legacy) { HCRefuseProfile("invalid", "profile_marker_invalid"); return; }
        bool hasState = HCHasWorldState();
        if (hasState && !s_Legacy) { HCRefuseProfile("mismatch", "profile_world_mismatch", "legacy-unmarked"); return; }
        s_ProfileState = "fresh";
        if (hasState) { s_ProfileState = "legacy"; }
        bool preserved = true;
        if (hasMarker)
        {
            string invalidPath = MARKER_PATH + ".invalid";
            if (FileExist(invalidPath)) { preserved = DeleteFile(invalidPath); }
            if (preserved) { preserved = CopyFile(MARKER_PATH, invalidPath); }
        }
        if (preserved && HCWriteMarker(nowUtc))
        {
            if (hasMarker) { Print("[HC World] profile_marker_invalid action=rewritten_legacy world=chernarusplus"); }
            Print("[HC World] profile_marker action=written world=" + s_World);
            return;
        }
        if (s_Legacy)
        {
            Print("[HC World] profile_marker_write_failed action=retry_next_boot");
            return;
        }
        HCRefuseProfile("fresh", "profile_marker_write_failed");
    }

    // Resolves once a game exists. Without a game nothing is cached and every getter answers as
    // for an unknown world (size 0, no data root).
    protected static void HCResolve()
    {
        if (s_Resolved) { return; }
        if (!GetGame()) { return; }
        s_Resolved = true;
        string seenWorld = GetGame().GetWorldName();
        s_World = HCBuildIdentity.CanonicalWorld(seenWorld);
        s_NativeKnown = false;
        s_NativeSize = 0;
        World engineWorld = GetGame().GetWorld();
        if (engineWorld)
        {
            s_NativeSize = engineWorld.GetWorldSize();
            s_NativeKnown = true;
        }
        if (s_World == LEGACY_WORLD)
        {
            s_Legacy = true;
            s_Size = 15360;
            s_LooseMax = 16000;
            s_Atmosphere = LEGACY_WORLD;
            s_DataRoot = SHARED_ROOT;
            s_RoadFile = "ChernarusPlus.roads";
            return;
        }
        s_Legacy = false;
        s_Size = 0;
        if (s_NativeKnown && s_NativeSize > 0) { s_Size = s_NativeSize; }
        s_LooseMax = 0;
        if (s_Size > 0) { s_LooseMax = s_Size + LOOSE_MARGIN; }
        s_Atmosphere = "";
        s_DataRoot = "";
        s_RoadFile = "";
        if (s_World == "") { return; }
        s_DataRoot = SHARED_ROOT + "worlds/";
        s_DataRoot += s_World;
        s_DataRoot += "/";
        s_RoadFile = s_World + ".roads";
    }

    // Canonical (lowercase) world name; empty when the engine reported none.
    static string WorldName()
    {
        HCResolve();
        return s_World;
    }

    static bool IsLegacy()
    {
        HCResolve();
        return s_Legacy;
    }

    // Map extent in metres: 15360 on chernarusplus, GetWorldSize() elsewhere, 0 when unknown.
    static float Size()
    {
        HCResolve();
        return s_Size;
    }

    // Loose validation bound: 16000 on chernarusplus, Size() + LOOSE_MARGIN elsewhere (never clamped
    // to 16000: nasdara is 16384 wide), 0 when the size is unknown.
    static float LooseMax()
    {
        HCResolve();
        return s_LooseMax;
    }

    // x and z within 0..Size(), y within yMin..yMax. NaN fails every comparison and is rejected.
    static bool InBounds(vector p, float yMin = -100, float yMax = 2000)
    {
        float size = Size();
        if (!(size > 0)) { return false; }
        if (!(p[0] >= 0) || !(p[0] <= size)) { return false; }
        if (!(p[2] >= 0) || !(p[2] <= size)) { return false; }
        if (!(p[1] >= yMin) || !(p[1] <= yMax)) { return false; }
        return true;
    }

    // x and z within 0..LooseMax(); y is not checked.
    static bool InLooseBounds(vector p)
    {
        float loose = LooseMax();
        if (!(loose > 0)) { return false; }
        if (!(p[0] >= 0) || !(p[0] <= loose)) { return false; }
        if (!(p[2] >= 0) || !(p[2] <= loose)) { return false; }
        return true;
    }

    // "chernarusplus" when HC owns the weather through ChernarusPlusData; "" means vanilla weather.
    static string AtmosphereOwner()
    {
        HCResolve();
        return s_Atmosphere;
    }

    // "$mission:hollow-country/" on chernarusplus, "$mission:hollow-country/worlds/<world>/"
    // elsewhere, "" when the world is unknown.
    static string DataRoot()
    {
        HCResolve();
        return s_DataRoot;
    }

    // World-bound file: DataRoot() + rel, or "" when there is no data root (never the legacy root
    // on another world). No caller in phase 1.
    static string MissionData(string rel)
    {
        string root = DataRoot();
        if (root == "") { return ""; }
        return root + rel;
    }

    // World-neutral file, shared by every world. No caller in phase 1.
    static string SharedData(string rel)
    {
        return SHARED_ROOT + rel;
    }

    // Expansion AI road network file name: "ChernarusPlus.roads" or "<world>.roads"; "" when unknown.
    static string RoadFile()
    {
        HCResolve();
        return s_RoadFile;
    }

    // kind: soft | conifer | broadleaf | road. Chernarus keeps today's lists verbatim
    // (HCSettlementDecay soft-ground allowlist, the cp_conifer_/cp_broadleaf_ prefixes,
    // HCW38SituationPolicy RoadSurface cp_asphalt1). Other worlds have no reviewed surfaces yet,
    // so every predicate is false and the feature degrades. No caller in phase 1.
    static bool SurfaceIs(string surface, string kind)
    {
        if (!IsLegacy()) { return false; }
        if (surface.Length() > 128) { return false; }
        string name = surface;
        name.ToLower();
        if (kind == "conifer") { return name.IndexOf("cp_conifer_") == 0; }
        if (kind == "broadleaf") { return name.IndexOf("cp_broadleaf_") == 0; }
        if (kind == "road") { return name == "cp_asphalt1"; }
        if (kind != "soft") { return false; }
        array<string> soft = {"cp_dirt", "cp_grass", "cp_grass_tall", "cp_broadleaf_dense1", "cp_broadleaf_dense2", "cp_broadleaf_sparse1", "cp_broadleaf_sparse2", "cp_conifer_common1", "cp_conifer_common2", "cp_conifer_moss1", "cp_conifer_moss2"};
        return soft.Find(name) >= 0;
    }

    // Exactly one world summary per boot (B.6); marker diagnostics are separate operator signals.
    static void Report()
    {
        if (s_Reported) { return; }
        HCResolve();
        if (!s_ProfileResolved) { return; }
        s_Reported = true;
        string legacyText = "false";
        if (s_Legacy) { legacyText = "true"; }
        string nativeText = "unavailable";
        if (s_NativeKnown) { nativeText = s_NativeSize.ToString(); }
        string atmosphereText = "vanilla";
        if (s_Atmosphere != "") { atmosphereText = s_Atmosphere; }
        string rootText = "none";
        if (s_Legacy) { rootText = "legacy"; }
        if (!s_Legacy && s_World != "") { rootText = "worlds/" + s_World; }
        string line = "[HC World] world=" + s_World;
        line += " legacy=" + legacyText;
        line += " size=" + s_Size.ToString();
        line += " native_size=" + nativeText;
        line += " loose=" + s_LooseMax.ToString();
        line += " atmosphere=" + atmosphereText;
        line += " data_root=" + rootText;
        line += " profile=" + s_ProfileState;
        Print("" + line);
    }
}
