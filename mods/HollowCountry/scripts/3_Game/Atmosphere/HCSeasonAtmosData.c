// Read-only mission data. All native weather writes remain in ChernarusPlusData.
class HCSeasonAtmosRow
{
    bool HCFromFile;
    int Phase;
    float VolDistanceScale;
    float WindScale;
    float CloudCeiling;
    float NightCloud;
    float NightWind;
    float StormDensity;
    float StormThreshold;
    float StormTimeout;
    float MorningBiasLift;
}

class HCSeasonAtmosEvent
{
    int Phase;
    string Id;
    int Weight;
    bool FogDayOnly;
    bool Heavy;
    int StartSlotMin;
    int StartSlotMax;
    int PeakSlots;
    int RampSlots;
    int PulsePeriod;
    int PulseOn;
    float Cloud;
    float RainTarget;
    float Wind;
    float Snow;
    float FogTarget;
    float VolDistance;
    float HeightDensity;
    float HeightBias;
    float Storm;
}

class HCSeasonAtmosFile
{
    int SchemaVersion;
    ref array<ref HCSeasonAtmosRow> Phases;
    ref array<ref HCSeasonAtmosEvent> Events;
}

class HCSeasonAtmosData
{
    protected static bool s_Loaded;
    protected static ref HCSeasonAtmosFile s_File;
    protected static ref array<ref HCSeasonAtmosRow> s_Rows;
    protected static bool s_Valid[4];

    static bool HCBand(float value, float low, float high) { return value >= low && value <= high; }
    static bool HCOptional(float value, float low, float high) { return value == -1 || HCBand(value, low, high); }

    static HCSeasonAtmosRow HCNeutral(int phase)
    {
        HCSeasonAtmosRow row = new HCSeasonAtmosRow;
        row.Phase = phase;
        row.VolDistanceScale = 1;
        row.WindScale = 1;
        row.CloudCeiling = 1;
        row.NightCloud = -1;
        row.NightWind = -1;
        row.StormDensity = -1;
        row.StormThreshold = -1;
        row.StormTimeout = -1;
        row.MorningBiasLift = 0;
        return row;
    }

    // Isolate the two arrays for depth-3 Every checks, including a row missing its discriminator.
    protected static string HCArrayImage(string image, string key)
    {
        HCTextWindow window = new HCTextWindow(image);
        int start = image.IndexOf("\"" + key + "\"");
        if (start < 0) { return ""; }
        int cursor = start;
        while (cursor < window.Length() && window.At(cursor) != "[") { cursor++; }
        start = cursor;
        while (cursor < window.Length() && window.At(cursor) != "]") { cursor++; }
        if (cursor >= window.Length()) { return ""; }
        return "{\"Rows\":" + window.Range(start, cursor - start + 1) + "}";
    }

    protected static bool HCFields(string image)
    {
        string phases = HCArrayImage(image, "Phases");
        string events = HCArrayImage(image, "Events");
        if (phases == "" || events == "") { return false; }
        if (!HCJsonFields.Every(phases, "Phase", 3)) { return false; }
        if (!HCJsonFields.Every(phases, "VolDistanceScale", 3)) { return false; }
        if (!HCJsonFields.Every(phases, "WindScale", 3)) { return false; }
        if (!HCJsonFields.Every(phases, "CloudCeiling", 3)) { return false; }
        if (!HCJsonFields.Every(phases, "NightCloud", 3)) { return false; }
        if (!HCJsonFields.Every(phases, "NightWind", 3)) { return false; }
        if (!HCJsonFields.Every(phases, "StormDensity", 3)) { return false; }
        if (!HCJsonFields.Every(phases, "StormThreshold", 3)) { return false; }
        if (!HCJsonFields.Every(phases, "StormTimeout", 3)) { return false; }
        if (!HCJsonFields.Every(phases, "MorningBiasLift", 3)) { return false; }
        if (!HCJsonFields.Every(events, "Phase", 3)) { return false; }
        if (!HCJsonFields.Every(events, "Id", 3)) { return false; }
        if (!HCJsonFields.Every(events, "Weight", 3)) { return false; }
        if (!HCJsonFields.Every(events, "FogDayOnly", 3)) { return false; }
        if (!HCJsonFields.Every(events, "Heavy", 3)) { return false; }
        if (!HCJsonFields.Every(events, "StartSlotMin", 3)) { return false; }
        if (!HCJsonFields.Every(events, "StartSlotMax", 3)) { return false; }
        if (!HCJsonFields.Every(events, "PeakSlots", 3)) { return false; }
        if (!HCJsonFields.Every(events, "RampSlots", 3)) { return false; }
        if (!HCJsonFields.Every(events, "PulsePeriod", 3)) { return false; }
        if (!HCJsonFields.Every(events, "PulseOn", 3)) { return false; }
        if (!HCJsonFields.Every(events, "Cloud", 3)) { return false; }
        if (!HCJsonFields.Every(events, "Rain", 3)) { return false; }
        if (!HCJsonFields.Every(events, "Wind", 3)) { return false; }
        if (!HCJsonFields.Every(events, "Snow", 3)) { return false; }
        if (!HCJsonFields.Every(events, "Fog", 3)) { return false; }
        if (!HCJsonFields.Every(events, "VolDistance", 3)) { return false; }
        if (!HCJsonFields.Every(events, "HeightDensity", 3)) { return false; }
        if (!HCJsonFields.Every(events, "HeightBias", 3)) { return false; }
        if (!HCJsonFields.Every(events, "Storm", 3)) { return false; }
        return true;
    }

    static bool HCValidRow(HCSeasonAtmosRow row)
    {
        if (!row || row.Phase < 0 || row.Phase > 3) { return false; }
        if (!HCBand(row.VolDistanceScale, 0.5, 1.5)) { return false; }
        if (!HCBand(row.WindScale, 0.5, 1.5)) { return false; }
        if (!HCBand(row.CloudCeiling, 0.35, 1)) { return false; }
        if (!HCOptional(row.NightCloud, 0.25, 0.55)) { return false; }
        if (!HCOptional(row.NightWind, 2, 4)) { return false; }
        if (!HCOptional(row.StormDensity, 0.1, 1)) { return false; }
        if (!HCOptional(row.StormThreshold, 0.85, 0.98)) { return false; }
        if (!HCOptional(row.StormTimeout, 20, 120)) { return false; }
        if (!HCBand(row.MorningBiasLift, 0, 40)) { return false; }
        if (row.Phase == 2 && row.CloudCeiling < HCc2SeasonTuning.HCGet().AUTUMN_CLOUD_MIN) { return false; }
        if (row.Phase == 3 && row.CloudCeiling < HCc2SeasonTuning.HCGet().WINTER_CLOUD_MIN) { return false; }
        return true;
    }

    static bool HCValidEvent(HCSeasonAtmosEvent row)
    {
        if (!row || row.Phase < 0 || row.Phase > 3 || row.Id == "" || row.Id.Length() > 48) { return false; }
        HCTextWindow idText = new HCTextWindow(row.Id);
        string alphabet = "abcdefghijklmnopqrstuvwxyz0123456789_";
        for (int letter = 0; letter < idText.Length(); letter++)
        {
            if (alphabet.IndexOf(idText.At(letter)) < 0) { return false; }
        }
        if (row.Weight < 0 || row.Weight > 100) { return false; }
        if (row.StartSlotMin < 20 || row.StartSlotMax < row.StartSlotMin || row.StartSlotMax + row.PeakSlots + 2 * row.RampSlots > 80) { return false; }
        if (row.PeakSlots < 1 || row.PeakSlots > 32 || row.RampSlots < 1 || row.RampSlots > 4) { return false; }
        if (row.PulsePeriod == 0 && row.PulseOn != 0) { return false; }
        if (row.PulsePeriod != 0 && (row.PulsePeriod < 2 || row.PulsePeriod > 8 || row.PulseOn < 1 || row.PulseOn >= row.PulsePeriod)) { return false; }
        if (!HCOptional(row.Cloud, 0.25, 0.98)) { return false; }
        if (!HCOptional(row.RainTarget, 0, 0.9)) { return false; }
        if (!HCOptional(row.Wind, 2, 16)) { return false; }
        if (!HCOptional(row.Snow, 0, 0.85)) { return false; }
        if (!HCOptional(row.FogTarget, 0.005, 0.35)) { return false; }
        if (!HCOptional(row.VolDistance, 0.001, 0.05)) { return false; }
        if (!HCOptional(row.HeightDensity, 0.8, 1)) { return false; }
        if (!HCOptional(row.HeightBias, 50, 90)) { return false; }
        if (!HCOptional(row.Storm, 0.1, 1)) { return false; }
        if (row.Snow != -1 && row.Phase != 3) { return false; }
        if (!row.Heavy && (row.FogTarget > 0.30 || row.VolDistance > 0.018 || (row.HeightDensity != -1 && row.HeightDensity < 0.9))) { return false; }
        return true;
    }

    static void HCLoad()
    {
        if (s_Loaded) { return; }
        s_Loaded = true;
        s_Rows = new array<ref HCSeasonAtmosRow>;
        for (int p = 0; p < 4; p++)
        {
            HCSeasonAtmosRow neutral = HCNeutral(p);
            s_Rows.Insert(neutral);
        }
        string image;
        string error;
        string reason = "season_atmos_data_refused";
        int admitted;
        bool valid = HCGroupIO.Read("$mission:hollow-country/seasons/atmosphere.json", 16384, image);
        // Rain and Fog are native type names: keep the public schema, alias DTO keys only.
        string decodedImage = image;
        decodedImage.Replace("\"Rain\"", "\"RainTarget\"");
        decodedImage.Replace("\"Fog\"", "\"FogTarget\"");
        if (valid) { valid = JsonFileLoader<HCSeasonAtmosFile>.LoadData(decodedImage, s_File, error); }
        if (valid) { valid = s_File && s_File.SchemaVersion == 1 && s_File.Phases && s_File.Events; }
        if (valid) { valid = s_File.Phases.Count() == 4 && s_File.Events.Count() <= 24; }
        if (valid && !HCFields(image)) { valid = false; reason = "season_atmos_fields_missing"; }
        if (valid)
        {
            reason = "ok";
            for (int phase = 0; phase < 4; phase++)
            {
                int matches = 0;
                int weight = 0;
                int fogWeight = 0;
                bool rowValid = true;
                HCSeasonAtmosRow selected;
                foreach (HCSeasonAtmosRow row : s_File.Phases)
                {
                    if (!row || row.Phase < 0 || row.Phase > 3) { rowValid = false; }
                    else if (row.Phase == phase) { matches++; selected = row; if (!HCValidRow(row)) { rowValid = false; } }
                }
                foreach (HCSeasonAtmosEvent eventRow : s_File.Events)
                {
                    if (!eventRow || eventRow.Phase < 0 || eventRow.Phase > 3) { rowValid = false; }
                    else if (eventRow.Phase == phase)
                    {
                        if (!HCValidEvent(eventRow)) { rowValid = false; }
                        if (eventRow.FogDayOnly) { fogWeight += eventRow.Weight; }
                        else { weight += eventRow.Weight; }
                    }
                }
                if (matches != 1 || weight > 100 || fogWeight > 100) { rowValid = false; }
                if (rowValid) { selected.HCFromFile = true; s_Rows[phase] = selected; s_Valid[phase] = true; admitted++; }
                else { Print("[HC Seasons] season_atmos_row_invalid phase=" + phase.ToString()); }
            }
        }
        string source = "defaults";
        if (admitted > 0) { source = "file"; }
        Print("[HC Seasons] atmos_profiles=" + source + " phases_from_file=" + admitted.ToString() + " reason=" + reason);
    }

    static HCSeasonAtmosRow HCRow(int phase)
    {
        if (!s_Rows || phase < 0 || phase > 3) { return null; }
        return s_Rows[phase];
    }
    static HCSeasonAtmosEvent HCPick(int phase, int roll, bool fogDay)
    {
        if (phase < 0 || phase > 3 || !s_Valid[phase] || !s_File) { return null; }
        int weight;
        foreach (HCSeasonAtmosEvent row : s_File.Events)
        {
            if (row.Phase != phase || row.FogDayOnly != fogDay) { continue; }
            weight += row.Weight;
            if (roll < weight) { return row; }
        }
        return null;
    }
}
