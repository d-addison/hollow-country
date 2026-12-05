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
merge gate; `--world enoch` is an extra run, not a replacement.

## World table (`tools/package/world.py`)

| world | mission | pbo | wrp | roads | size | data_root |
|---|---|---|---|---|---|---|
| chernarusplus | dayzOffline.chernarusplus | worlds_chernarusplus.pbo | ChernarusPlus.wrp | ChernarusPlus.roads | 15360 | (repo root) |
| enoch | dayzOffline.enoch | worlds_enoch.pbo | None | None | None | worlds/enoch/ |

`None` means not yet verified; a tool needing that value must refuse, never fall back
to the Chernarus number. The enoch mission and PBO names were checked by listing an
installed server only. The stock mission is never copied into the repo.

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

## Refusals

| Code | When | Tool result |
|---|---|---|
| exit 2 | unknown `--world` | argparse error |
| `world_mission_missing=dayzOffline.<world>` | no stock `init.c` for the world | compile_gate exit 1, probe/native_server ValueError, soak_campaign exit 2; before any staging |
| `world_config_invalid world=<w> detail=<d>` | config missing, not JSON, unknown keys, wrong world, bad row, reason not waivable, duplicate, legacy row | rpt_summary exit 6, checkstart exit 9 (`boot_verdict=input_error`), before the install check |
| `world_mode_unsupported=<w>` | probe fixture/diagnostic modes on a non-legacy world | ValueError |
