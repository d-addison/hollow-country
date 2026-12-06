# Worlds (`--world`)

Map-agnostic phase 1 (P1-C). The harness tools take `--world`; the default is
`chernarusplus`. **Without `--world` every tool behaves byte for byte as before.**
argparse refuses an unknown world with exit 2.

```sh
python3 -B -m tools.release.rpt_summary server.RPT --world enoch
python3 -B -m tools.release.checkstart --bundle ... --world enoch
```

Tools that take it: `tools.release.compile_gate`, `tools.setup.wine_compile_probe`
(stages `dayzOffline.<world>`), `tools.testing.native_server` (run/control),
`tools.testing.soak_campaign` (mission pick), `tools.release.rpt_summary` and
`tools.release.checkstart` (boot verdict). The one Chernarus compile gate stays the
merge gate; `--world enoch|sakhal|nasdara` is an extra run, not a replacement.

## World table (`tools/package/world.py`)

| world | mission | archive (kind) | wrp | roads | size | data_root |
|---|---|---|---|---|---|---|
| chernarusplus | dayzOffline.chernarusplus | addons/worlds_chernarusplus.pbo (pbo) | ChernarusPlus.wrp | ChernarusPlus.roads | 15360 | (repo root) |
| enoch (Livonia) | dayzOffline.enoch | addons/worlds_enoch.pbo (pbo) | None | None | 12800 | worlds/enoch/ |
| sakhal (Frostline) | dayzOffline.sakhal | sakhal/addons/worlds_sakhal.ebo (ebo) | None | None | 15360 | worlds/sakhal/ |
| nasdara | dayzOffline.nasdara | nasdara/addons/worlds_nasdara.ebo (ebo) | None | None | 16384 | worlds/nasdara/ |

`None` means not yet verified; a tool needing that value must refuse, never fall back
to the Chernarus number. Mission and archive names were checked by listing installs
only. Sizes come from the `areaflags.map` headers; no world is capped at 16000 m
(nasdara is 16384). An `ebo` archive is encrypted: any offline reader calls
`require_plain_archive` and refuses `world_archive_encrypted`. Stock missions are never
copied into the repo.

## Boot waivers (`config/worlds/<world>.json`, design B.5)

```json
{"world": "enoch", "note": "...", "expected_missing": [
  {"module": "Ecology", "reason": "world_data_missing", "issue": "#400", "note": "optional"}]}
```

- On `chernarusplus`, any `enabled=true ready=false` line fails, `world_data_missing`
  included. The legacy config must keep `expected_missing` empty.
- On another world, such a line passes only if its `(module, reason)` is listed and the
  reason is `world_data_missing` or `world_unreviewed`. Each pass prints
  `waived module=<m> reason=<r>`. A waiver is never acceptance.
- Waivers apply only with an explicit `--world`.

## World-bound data lint (`tools/validate/enforce_lint_world.py`, P2-C)

`tools/package/pbo.py` `WORLD_BOUND` lists the mission rels whose content is per world
(design A.5): AI sites and roads, CE event sites, travel routes, interiors templates,
loot points and the other coordinate data. It is a subset of `MISSION_FILES`;
`pbo.world_bound(rel)` asks it. Per-world data lives under
`mission/hollow-country/worlds/<world>/<rel>`.

The world rule (its id is in the module) scans `mods/*/scripts/**/*.c` and flags:

- a `"$mission:hollow-country/<rel>"` literal where `<rel>` is world-bound or a prefix of
  one, and a bare world-bound rel literal that is not passed to
  `HCWorldProfile.MissionData(`;
- `"chernarusplus"` inside any string (any case), and the numbers `15360` / `16000`
  (also `.0` forms), anywhere outside `mods/HollowCountry/scripts/3_Game/HCWorldProfile.c`,
  which is exempt.

Today's hits are listed in `tools/validate/enforce_lint_world_baseline.json` (identity
rule, path, symbol, key with a count; line numbers are not identity). Only new hits fail.
Stale entries print `STALE` and do not fail; remove them as P2-B work moves code behind
`HCWorldProfile`. `enforce_lint` main runs the check after its own summary (and as the
`world` key with `--json`); it is not a separate preland step yet.

```
python3 -B -m tools.validate.enforce_lint_world            # check alone (about 3 s)
python3 -B -m tools.validate.enforce_lint_world --all      # also print baselined hits
python3 -B -m tools.validate.enforce_lint_world --write-baseline "<review note>"
```

## Bundle, install and friendcycle (P2-D)

- `friend_bundle build --world <w>`: without `--world` the world is the `--mission`
  suffix when that is a known world, else `chernarusplus`. A `--mission` suffix or a cfg
  `template` naming another known world refuses `world_template_mismatch` before anything
  is written. A `chernarusplus` bundle is byte-identical to the pre-P2-D build: every root
  rel ships, `worlds/**` never ships and the manifest has no `world` key.
- Another world ships the shared rels plus `worlds/<w>/**` (reviewed: listed in
  `MISSION_FILES`, a world-bound tail, or `infected/lod-seeds.json`), drops the root
  world-bound rels and the profiles built from them (`expansion-ai-sites.json`, the
  world-bound templates; a `worlds/<w>/` copy replaces them when present) and writes
  `"world": "<w>"` into `bundle-manifest.json`.
- Infected LOD herd rows for another world come from
  `worlds/<w>/infected/lod-seeds.json` (the P2-B runtime schema `{"SchemaVersion": 1,
  "WorldName": "<w>", "Herds": [{"Id", "X", "Z", "Radius", "HeadCount"}]}`, checked against
  the runtime bounds: at most 16 herds, unique ids, 0..size, radius 10..200, head count
  1..64). The file also ships in the mission. Without it, `lod.json` gets
  `HerdWorld=<w>` and no herds; the chernarusplus `lod.json` is unchanged.
- `optional_overlays` declares a world per layer (`LAYER_WORLDS`); the world comes from
  the bundle manifest (`world`, else the mission suffix, else `chernarusplus`). The
  authored mission-overlay files are world-neutral; habitat, travel, optional packs,
  loot boost, hc_events, the map overlay and infected variety are Chernarus layers.
  `bundle-plan` and `bundle-apply` print one `overlay_world_mismatch` line per skipped
  layer and never apply it; `friend_install` gates infected variety, hc_events and the
  map overlay step the same way and prints each line once. A legacy install is unchanged.
- `friendcycle --world <w>` (default `chernarusplus`) refuses a `--mission` suffix or
  cfg template naming another world before anything is built, passes `--world` to
  friend_bundle only for a non-legacy world, and refuses `world_unsupported` when the
  pinned friend_bundle has no `--world`.

## Refusals

| Code | When | Tool result |
|---|---|---|
| exit 2 | unknown `--world` | argparse error |
| `world_mission_missing=dayzOffline.<world>` | no stock `init.c` for the world | compile_gate exit 1, probe/native_server ValueError, soak_campaign exit 2; before any staging |
| `world_config_invalid world=<w> detail=<d>` | config missing, not JSON, unknown keys, wrong world, bad row, reason not waivable, duplicate, legacy row | rpt_summary exit 6, checkstart exit 9 (`boot_verdict=input_error`), before the install check |
| `world_mode_unsupported=<w>` | probe fixture/diagnostic modes on a non-legacy world | ValueError |
| `world_archive_encrypted=<archive>` | an offline read of an `ebo` world archive (sakhal, nasdara) | ValueError |
| `world_template_mismatch <mission or template>=<name> world=<w>` | `--world` disagrees with the `--mission` suffix or cfg template | friend_bundle exit 2, friendcycle exit 1; nothing written or built |
| `world_unknown` | a bundle manifest names an unknown world | friend_install refusal; optional_overlays ValueError |
| `world_unsupported world=<w>` | friendcycle non-legacy world with a pinned friend_bundle lacking `--world` | friendcycle exit 1, before the build |
| `overlay_world_mismatch layer=<l> overlay_world=<o> manifest_world=<w>` | an overlay layer authored for another world | printed; the layer is skipped, the install continues |
| `world lod seeds invalid world=<w>` | `worlds/<w>/infected/lod-seeds.json` fails its checks | friend_bundle exit 2 |
| `world_baseline_missing` / `world_baseline_invalid detail=<d>` | the world lint baseline is missing, not JSON or misshapen | enforce_lint (and the module alone) exit 1 |

Phase 4.1 generation and receipts use `--world` on `regenerate_all`,
`generated_digests`, and release verification. The default and explicit
`chernarusplus` retain the existing child arguments and
`config/generated-digests.json` (manifest schema 1; individual receipt schema
unchanged). Other worlds use `config/generated-digests.<world>.json` and their
stock mission from the world table. Verification never substitutes the legacy
manifest; an absent world manifest refuses with `world_receipts_missing=<world>`.

The aggregate's world-bound checks are admin_world_catalog, ai_route_precompute,
military_loot, loot_boost, loot_slack, variety_packs, loot_point_preserve,
loot_support_audit, snafu_optional, tactical_flava_optional, economy, ai_patrols,
new_buildings and site_survey. Checks without digest contracts still run their
own validation. Inventory sizes, GUI icons, modules, names index, firearms,
animations, smoke-plan validation, pitfall docs and class geometry stay in the
legacy aggregate only. Other-world receipts contain only world-bound producers.

Before installed inputs are inspected, an alternate-world check must declare
`add_world_arg(parser)` (or an explicit argparse `--world` argument); otherwise
it refuses `world_generator_unsupported=<name>`. Receipt producers additionally
expose `receipt_contract(world)` returning a `generated_digests.Contract`,
`receipt_installed(world, values)` returning installed input identities, and
`receipt_regenerate(world, values, scratch)` returning output-path-to-bytes.
These adapters must validate input world identity and declare exact per-world
outputs; no generic rewriting of shared config or code paths is permitted.
Legacy adapters remain unchanged. Until a producer supplies these interfaces,
alternate-world reproduction refuses instead of calling its legacy adapter.
The aggregate writes that world's receipts only after all selected checks pass.

All offline world-archive entry points must call `require_plain_archive(world)`
before reading: sakhal and nasdara refuse `world_archive_encrypted=<archive>`.
The aggregate and receipt entry points enforce this before importing producers
or inspecting installed inputs; individual archive readers must also use it.
Addon AI locality profiles drop rows belonging to another world on non-legacy
bundles; the document world supplies the default for rows without WorldName.
Chernarus profile bytes retain their existing representation.
