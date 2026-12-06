// Optional dependency bridge. Native scripts-1.30.164423: Game.c:612,
// EnSystem.c:397, JsonFileLoader.c:69. No backend types or backend calls.
class HCWeatherBackendEntry
{
    string Id;
    // Informational only: Workshop ids exceed signed Enforce int range.
    float Workshop;
    ref array<string> CfgPatches;
    ref array<string> Owns;
    bool Verified;
    string Note;
}

class HCWeatherBackendList
{
    int SchemaVersion;
    string Mode;
    ref array<ref HCWeatherBackendEntry> Entries;
}

class HCWeatherBackend
{
    protected static bool s_Loaded;
    protected static string s_Id;
    protected static bool s_Sky;
    protected static bool s_Temperature;

    static string HCId() { return s_Id; }
    static bool HCOwnsSky() { return s_Sky; }
    static bool HCOwnsTemperature() { return s_Temperature; }

    protected static bool HCValidId(string value)
    {
        int size = value.Length();
        if (size < 1 || size > 24) { return false; }
        string allowed = "abcdefghijklmnopqrstuvwxyz0123456789_-";
        for (int i = 0; i < size; i++)
        {
            string character = value.Substring(i, 1);
            if (allowed.IndexOf(character) < 0) { return false; }
        }
        return true;
    }

    protected static bool HCValidPatch(string value)
    {
        int size = value.Length();
        if (size < 1 || size > 64) { return false; }
        // Reject whitespace controls too: patch names must be one config token.
        for (int i = 0; i < size; i++)
        {
            string character = value.Substring(i, 1);
            if (character == " " || character == "\"" || character == "'" || character == "/" || character == "\\") { return false; }
            if (character == "\t" || character == "\r" || character == "\n") { return false; }
        }
        return true;
    }

    protected static string HCValidate(HCWeatherBackendList data)
    {
        if (!data) { return "shape"; }
        if (data.SchemaVersion != 1) { return "schema"; }
        if (data.Mode != "auto" && data.Mode != "off") { return "mode"; }
        if (!data.Entries) { return "entries"; }
        if (data.Entries.Count() > 8) { return "entry_cap"; }
        ref map<string, bool> ids = new map<string, bool>;
        foreach (HCWeatherBackendEntry entry : data.Entries)
        {
            if (!entry) { return "entry"; }
            if (!HCValidId(entry.Id)) { return "id"; }
            if (ids.Contains(entry.Id)) { return "duplicate_id"; }
            ids.Insert(entry.Id, true);
            // An empty JSON list may load as null; treat it as empty (never matches).
            if (entry.CfgPatches)
            {
                if (entry.CfgPatches.Count() > 8) { return "patch_cap"; }
                foreach (string patch : entry.CfgPatches)
                {
                    if (!HCValidPatch(patch)) { return "patch"; }
                }
            }
            if (!entry.Owns || entry.Owns.Count() < 1) { return "owns"; }
            foreach (string ownership : entry.Owns)
            {
                if (ownership != "sky" && ownership != "temperature") { return "owns"; }
            }
        }
        return "";
    }

    protected static string HCRead(string path, out HCWeatherBackendList data)
    {
        if (!FileExist(path)) { return "missing"; }
        string text;
        if (!HCGroupIO.Read(path, 4096, text)) { return "read_or_limit"; }
        string error;
        if (!JsonFileLoader<HCWeatherBackendList>.LoadData(text, data, error)) { return "json"; }
        return HCValidate(data);
    }

    static void HCDetect()
    {
        if (s_Loaded || !GetGame() || !GetGame().IsServer()) { return; }
        s_Loaded = true;
        string path = "$profile:HollowCountry/weather-backends.json";
        string source = "profile";
        if (!FileExist(path))
        {
            path = "$mission:hollow-country/seasons/weather-backends.json";
            source = "mission";
        }
        HCWeatherBackendList data;
        string reason = HCRead(path, data);
        string state = "none";
        if (reason != "")
        {
            state = "refused";
            Print("[HC Seasons] weather_backend_list=refused reason=" + reason);
        }
        else if (data.Mode == "off") { state = "off"; }
        else
        {
            foreach (HCWeatherBackendEntry entry : data.Entries)
            {
                if (!entry.CfgPatches || entry.CfgPatches.Count() == 0) { continue; }
                bool matches = true;
                foreach (string patch : entry.CfgPatches)
                {
                    string configPath = "CfgPatches " + patch;
                    if (!GetGame().ConfigIsExisting(configPath)) { matches = false; break; }
                }
                if (!matches) { continue; }
                s_Id = entry.Id;
                s_Sky = entry.Owns.Find("sky") >= 0;
                s_Temperature = entry.Owns.Find("temperature") >= 0;
                state = "detected";
                break;
            }
        }
        string id = "none";
        string owns = "none";
        if (s_Id != "") { id = s_Id; }
        if (s_Sky) { owns = "sky"; }
        if (s_Temperature)
        {
            owns = "temperature";
            if (s_Sky) { owns = "sky+temperature"; }
        }
        Print("[HC Seasons] weather_backend=" + id + " state=" + state + " owns=" + owns + " source=" + source);
        // Fixed marker line: activity_check requires backend_detected only after this line.
        if (state == "detected") { Print("[HC Seasons] weather_backend_detected"); }
    }
}
