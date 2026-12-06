# Hollow Country CE mission delta

Original authored policy; private development only. Runtime acceptance pending.
The default is stock CE plus disabled experimental settings. Read
[INSTALL_AND_ROLLBACK.md](INSTALL_AND_ROLLBACK.md) before installation.

`economy-profiles/baseline.json` generates no CE registration or rate changes.
`contextual-pilot.json` opts into native usage-route additions for five essentials:
bandages in civilian settlements, batteries in towns/military areas, can openers
at hunting sites, and sewing/repair supplies at military sites. Native CE usage
is an area/building context, not a kitchen/room classifier. Generation retains
all stock usages because a types override replaces the complete usage list.
Generated complete entries retain stock counts, flags, lifetimes, restock, category, tags and tiers verbatim; their runtime merge behavior is unobserved.
Broader eligibility may redistribute stock supply; world counts and acquisition
time remain unmeasured. There are no guarantees or supplementary item spawns.

`diagnostic.json` separately enables five existing core logging defaults. Its
patch is checked against the exact source bytes. Logging volume and CPU cost
need measurement; keep diagnostics out of the ordinary baseline comparison.

`ce/types.xml` and `cfgeconomycore.append.xml` are committed **empty no-op**
files. They do not register or enable a candidate. Opt-in generation reads exact
hashed installed inputs and emits complete entries for only the selected changed
items, retaining every original field and replacing the full usage list with its
stock-preserving union. The installer rejects lost/changed stock fields. Generated
selected entries are local experiment data, excluded from the source handoff.
Do not copy full stock types.xml into Git. The append file is a fragment, never a
replacement for the installed core. Engine duplicate/merge behavior, including
partial-field defaults and effective eligibility, remains unobserved; complete
entries are a conservative experiment input, not evidence the engine uses them.

Apartments: the two tenement prototypes (Land_Tenement_Small and Land_Tenement_Big) were observed in a native
census with three containers, lootmax 0 and zero raw points, so the CE spawns no loot there. Barracks have native
points and reach their lootmax, so barracks are not changed in v1; barracks tuning is deferred until a baseline is
measured. `tools/package/ce_coverage.py` is the tooling for the apartment gap. `request` writes the native sampler
request (the existing `tools/setup/interior_sampler.py` already samples both classes), `generate` turns a native
sampler result (native run id, SHA-256 pins, floor points in the prototype frame) into a minimal delta that adds
authored `<point>` entries inside the existing containers of only those two groups plus a conservative lootmax,
and `install`/`rollback` patch `mapgroupproto.xml` in place under the separate managed folder
`hollow-country-ce-coverage` (receipt and byte-exact backup first; refusal on drift, links and hard links;
recovery from an interrupted install). Install it after the economy delta and roll it back first.

**Apartment coverage stays pending until a native sampler run.** No result is shipped here, `validate` reports
pending, and no placements, coordinates, lootmax or mapgroupproto merge declarations are invented or committed.
The tool's output is a candidate: eligible geometry and actual CE behavior must be observed in DayZDiag and
normal PBO/server trials before any loot-fix claim. Interiors/search context, high-tier exceptions, measured
balance and multi-route gameplay acceptance also remain pending.

## Seasons data

`seasons/director.json` ships the 27 default director settings. The profile override
`HollowCountry/season-director-settings.json` takes precedence; fields omit `Seasons.`.
The resolver uses pin > host-date holiday > calendar > uptime. Neither holiday resolution
nor its Dec 15–Jan 6 window uses the accelerated game date.

`seasons/world-profiles.json` supplies `SchemaVersion=1` and `Worlds` rows with
`WorldName`, `Snow` (`full`, `observe`, `none`), `Cold`, `MinC` and `MaxC` (spring through
winter), and optional `Atmos` (`full`, `observe`, `none`). Missing/empty `Atmos` means
`none`; unknown values refuse the row. `observe` logs and counts decisions without
additional writes. Shipped Atmos: Chernarus and Enoch full, Sakhal observe, Nasdara none;
the runtime weather writer is currently Chernarus-only. Chernarus winter -6..1 °C uses
WorldData tables and `ColdScale`; it does not implement clothing or fire controllers.

`seasons/atmosphere.json` is world-neutral, `SchemaVersion=1`, with `Phases` rows and
`Events` rows. Phase indices 0..3 mean spring, summer, autumn, winter. Phase rows set
volumetric distance/wind scales, cloud ceiling, night caps, storm bands and morning lift.
Event rows define Id, Weight, FogDayOnly, Heavy, start/peak/ramp slots, pulse timing and
optional cloud/rain/wind/snow/fog/volfog/storm targets. At most one event per game day,
selected deterministically; native interpolation fades events over at least 60 seconds.

Unreadable, oversized (>16384 bytes), invalid schema or missing fields gives neutral rows
for all phases. A band-invalid row gives a neutral row and no events for its whole phase;
other phases retain their data. Neutral scales/ceiling are 1, night and storm overrides
are -1, lift is 0 and events are absent. These preserve the base weather policy.
`[HC Seasons] atmos_profiles=file phases_from_file=4 reason=ok` confirms full admission.

Bands (a value of -1 means "leave the base value"; every other value must sit in its band):

| Field | Band | Source of the band |
|---|---|---|
| `VolDistanceScale` | 0.5..1.5; the scaled base clamps to 0.001..0.018 | HC volfog range (`HCWeatherConfig`) |
| `WindScale` | 0.5..1.5; the result clamps to 2..16 m/s | HC `CalmWind`..`BadWind`, `SetWindMaximumSpeed(16)` |
| `CloudCeiling` | 0.35..1.0, and at least the phase floor of `HCSeasonVisualPolicy.HCCloud` (autumn 0.75, winter 0.80) | HC cloud range |
| `NightCloud` | -1 or 0.25..0.55, applied as `min(NightCloudCap, NightCloud)` | owner rule 2026-11-17, never dark nights |
| `NightWind` | -1 or 2..4 | HC `CalmWind`..`NightWind` |
| `StormDensity` / `StormThreshold` / `StormTimeout` | -1, or 0.1..1.0 / 0.85..0.98 / 20..120 | vanilla `SetStorm` calls above |
| `MorningBiasLift` | 0..40; morning height bias stays inside 50..200 | vanilla morning bias (`ChernarusPlus.c:477`) |
| Event `Weight` | 0..100; per phase, non-fog-day weights sum to at most 100 | selection |
| Event slots | `StartSlotMin >= 20`, `StartSlotMax + PeakSlots + 2*RampSlots <= 80`, `PeakSlots` 1..32, `RampSlots` 1..4 | daytime only (05:00-20:00), never crosses midnight or `IsNight` |
| Event `PulsePeriod` / `PulseOn` | 0 (no pulse) or 2..8 / 1..PulsePeriod-1 | showers and squalls |
| Event `Cloud` / `Rain` / `Wind` | 0.25..0.98 / 0..0.9 / 2..16 | HC `CalmCloud`..`BadCloud`, `BadRain`, wind range |
| Event `Snow` | 0..0.85, winter rows only | B's heavy grade |
| Event `Fog` | capped 0.005..0.30; heavy up to 0.35 | HC `FogBaseline`..`FogMorningLevel`; vanilla foggy morning (`ChernarusPlus.c:355-380`) |
| Event `VolDistance` | capped 0.001..0.018; heavy up to 0.05 | HC range; vanilla day volfog (`ChernarusPlus.c:501-509`) |
| Event `HeightDensity` | capped 0.9..1.0; heavy 0.8..1.0 | HC; vanilla morning (`ChernarusPlus.c:477`) |
| Event `HeightBias` | 50..90 | HC `HeightBase`..`HeightBase+HeightMorningLift` |
| Event `Storm` | 0.1..1.0 (density while the event runs) | vanilla `SetStorm` density |


Heavy rows stay clamped to capped bands while `Seasons.AtmosphereHeavyEvents=0`.
E9–E12 visual, lightning, blizzard and AI-sight experiments remain unverified; E12 and
owner approval are required before uncapping. White ground remains phase 3 work.
