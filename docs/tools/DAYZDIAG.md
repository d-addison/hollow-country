# DayZDiag source development loop

This WSL helper plans an isolated DayZDiag server and **one** DayZDiag client. It
uses the current checkout, not a release bundle. Native boot, file resolution,
script reload and debugger attachment remain **pending lead observation** on
DayZ 1.30.164289. Python tests do not establish DayZ behaviour.

## Run

From the checkout root, print the complete Windows launch script without writing
files, running Windows commands or starting a game:

```sh
python3 -B -m tools.setup.diag_session --plan --tag edit-001
# --plan is also the default
python3 -B -m tools.setup.diag_session --tag edit-001
```

The lead can explicitly stage and launch that plan:

```sh
python3 -B -m tools.setup.diag_session --launch --tag edit-001
```

DayZDiag compiles more strictly than retail. As of 2026-11-21 the Tactical Flava
Workshop script `TF_ActionFlipOptic.c` fails Diag with "Missing function scope"
because it uses a body-less `override typename GetInputType() return ...;`.
We never patch third-party code, so leave that optional pack out of a Diag session:

```sh
python3 -B -m tools.setup.diag_session --launch --tag edit-002 --without @TacticalFlava
```

Only the optional weapon packs (`@TacticalFlava`, `@SnafuWeapons`) can be left out.

A required dependency fails Diag too. Ambient Animals `Seagull_Base.c(110)` has
unmatched brackets ("Unmatched brackets detected!"), and the Expansion AI addon
requires that pack. So the full stack cannot boot under Diag without patching
third-party code. `--core-only` loads only `@HollowCountry` (its requiredAddons are
vanilla), so Diag still strict-compiles every base script:

```sh
python3 -B -m tools.setup.diag_session --launch --tag edit-003 --core-only
```

The stock mission carries no HC data, so data-backed modules report `ready=false`
(observed 2026-12-06: Shelters, Scenes, Infected, HordeMigration, Pickers and others).
`--hc-mission` stages the repo `mission/hollow-country` allowlist (the same 515 files
the compile gate pins) under the staged mission. `--ray-probe` arms the interior ray
probe in the server profile before boot. A refusal names the failing step (`plan`,
`staging` or `launch`); the read-only idle guard retries a dropped interop reply, the
launch itself never retries.

Observed 2026-11-21 (session full-005, core-only): the Diag server compiled the GameLib,
Game (491 files) and World (2613 files) modules with HollowCountry included, with no
script errors. Then it logged `Player dpid=2 added`, counted down
`[Server] :: termination in: 10..1` and exited cleanly before loading the mission, so
5_Mission was not Diag-compiled and no `[HC Ready]` line was printed. The countdown
is not in vanilla or HollowCountry scripts. Cause (static analysis of DayZDiag_x64.exe,
2026-11-22): the staged serverDZ.cfg had no `instanceId`; the Diag cfg validator prints
its "instanceId parameter is mandatory" error through a printer that does not reach the
Diag RPT, then starts the termination countdown before Steam init. stage() now writes
instanceId, shardId, guaranteedUpdates, disableVoN and maxPlayers=6. The fixed Diag
server boot remains unverified until one launch shows `SteamGameServer_Init` and
`Module: Mission`. If it then fails Steam init, the client-layout runtime lacks the
server Steam DLLs and appid 223350.
The session receipt records them under `without`. Retail boots (checkstart) still
load every dependency.

Every launch uses the fixed executable
`D:\HollowCountryLocal\diag-engine\DayZDiag_x64.exe` and the engine root as its
working directory. Windows Firewall should ask once for this program path; accept
that first prompt. A DayZ update can change the binary and ask once more. The
helper is not elevated and creates no firewall rules. The lead must verify a
single `diag-engine` program path in the firewall rules and no new prompt on a
second launch with another tag.

Each tag gets a fresh destination such as `D:\HollowCountryLocal\diag-edit-001`.
Choose a new tag for each launch (`engine`, case-insensitively, is reserved); an
existing destination, including a failed partial stage, is
never reused. Tags cannot contain paths. There is no runtime-directory override.
The helper never writes `E:\HollowCountryLocal\friend-local-1`, bundle directories,
installed engine files or Workshop files. It never stops any process. On failure,
close the processes you started normally and preserve the isolated profiles for
inspection; do not retry an ambiguous launch with another tag while DayZ remains
running.

Prerequisites are the installed paths supplied for this tooling round:

| Input | Location |
| --- | --- |
| Diagnostic executable and client assets | `G:\SteamLibrary\steamapps\common\DayZ` |
| Stock Chernarus mission | `D:\SteamLibrary\steamapps\common\DayZServer\mpmissions\dayzOffline.chernarusplus` |
| Dependency content | `G:\SteamLibrary\steamapps\workshop\content\221100` |
| Workbench | `D:\SteamLibrary\steamapps\common\DayZ Tools\Bin\Workbench\WorkbenchApp.exe` |

Keep Steam available if required by the installed diagnostic build. This is a
local loopback session, not an Internet server: the server command uses
`-ip=127.0.0.1`, the client uses `-connect=127.0.0.1`, and the default game port
is 2402 (query port 2405). `--port 2502` changes both commands and the query port
(to 2505). Actual socket binding remains a native check; this helper installs no
firewall rule and does not forward ports.

Before staging, a bounded Windows process observation must succeed with no
retail/Diag client or DayZ server present. Unknown/failed observation refuses.
Before starting the pair, the Windows script repeats that check under a named
launch mutex. Do not independently launch DayZ during staging. The launcher
starts the server first and waits up to 180 seconds for its isolated RPT to say
`Player connect enabled`. Only then does it request one client. Timeout/server
exit leaves the client unstarted and preserves the server/profile for inspection.
There are no launch retries, even if Windows interop loses the response.
`maxPlayers=6`, `BattlEye=0`, `verifySignatures=0` and `allowFilePatching=1` are
written only to this disposable server configuration. The executable is started
directly, without the BattlEye launcher. This is not suitable for public hosting.

## What is staged

The shared `diag-engine` folder holds the diagnostic executable, its installed
root DLLs, `steam_appid.txt` and `dayz.gproj`. Each file is copied only when
missing or its SHA-256 differs from the installed file; identical files are never
rewritten. The engine root itself is never deleted or recreated. Engine asset
directories (`Addons`, `dta`, and installed
terrain/main-menu directories) are Windows junctions back to the installation;
the launch script creates missing junctions and keeps existing junctions only
when they point to the expected installed asset directory. Anything else at an
asset path is refused without replacement. Junctions are children of the engine
root; both the engine and per-tag roots and their ancestors must be plain paths.
Stock mission configuration is copied into the per-tag folder, excluding
persistence and logs. The server receives an absolute `-mission=` pointing there;
`template=` remains in `serverDZ.cfg`. `--hc-mission` data also stays per-tag.
The server profile starts with the
repository defaults selected by `friend_bundle.repo_profile_sources()`; the
client profile starts empty. No existing server profile is read.

The shared `tools/setup/workshop_mods.json` selects **all** manifest entries in
rank order. Third-party dependencies are loaded directly from their installed
Workshop folders, read-only to this helper. No dependency is copied or downloaded.
`side=server` entries, if added to the manifest, go only in the server's
`-serverMod`. Published own entries resolve to `mods/<folder without @>` in this
checkout, currently HollowCountry and HollowCountryExpansionAI. Both peers load
the same ordered client-mod list.

The layout is:

```text
D:\HollowCountryLocal\diag-engine\
  DayZDiag_x64.exe                 fixed executable for both processes, all tags
  steam_appid.txt, dayz.gproj, *.dll
  Addons\, dta\, ...               persistent junctions to installed engine assets
  HollowCountry\                  shared loose repo runtime sources
  HollowCountryExpansionAI\       shared loose repo runtime sources
  mirror-owner.json                tag and per-prefix loose-file inventories
D:\HollowCountryLocal\diag-edit-001\
  @HollowCountry\addons\hollowcountry.pbo
  @HollowCountryExpansionAI\addons\hollowcountryexpansionai.pbo
  mpmissions\dayzOffline.chernarusplus\
  profiles\server\, profiles\client\
  serverDZ.cfg
  diag-session.json                config hashes and session loose-file inventory
```

The bootstrap PBOs contain **only `config.cpp`**, using the existing stored-PBO
writer and exact addon prefixes. Scripts, layouts, XML, JSON and lighting text inputs stay
unpacked. Source directories are mirrors, not links into the Linux checkout;
one tag at a time owns the shared mirror. Under the host lock, launch first
requires a successful idle process guard, then removes the previous owner's
listed source files, writes the new sources and records the launching tag in
`mirror-owner.json`. Missing/corrupt ownership triggers a rebuild of only the
manifest's own addon prefix trees under `diag-engine`. Asset junctions and old
tag folders are never part of that cleanup. Partial per-tag runtimes remain for
inspection. Refresh them after editing:

```sh
python3 -B -m tools.setup.diag_session --refresh --tag edit-001
```

`--refresh --tag edit-001` refuses with
`source mirror belongs to another session; relaunch` if another tag owns the
mirror, before any writes. A missing or unreadable owner also refuses refresh;
use a fresh launch tag to rebuild. Refresh syncs sources in `diag-engine`, while
its receipt and bootstrap PBOs remain in the owning tag's folder.

Refresh never launches, repacks, changes mission/profile defaults or touches
Workshop. It copies added/changed runtime inputs and removes formerly staged
source files deleted in the checkout. Any addon/config.cpp change requires a
fresh launch tag. Source refresh is permitted while the pair runs, but does not
make the engine re-read a file: use the Script Editor's supported reload action
or reopen the resource/mission; restart with a fresh tag if reload is unavailable
or state/line numbers are inconsistent. Keep the same `--port` when reviewing an
existing session. Quiesce editing while copying; staging/refresh is not an atomic
snapshot against concurrent source edits or hostile directory replacement.

This is a source scripting loop, not release parity. It uses stock CE mission
configuration, without applying the friend installer's generated CE/map overlays.
It does not generate or load the additional HollowCountryAnims addon (its runtime
graph/clips are generated outside Git), or the generated weapon-pack compatibility
PBO. Animation/sway/overlay acceptance requires the normal build pipeline. Source
asset types requiring compilation still need their respective authoring tools.

## File patching: documented versus observed

Bohemia's [Modding Basics](https://community.bistudio.com/wiki/DayZ:Modding_Basics)
describes loading a mod PBO and exposing loose files at its addon prefix beneath
the executable directory, commonly using a junction to `P:\FirstMod`. `P:` is an
authoring drive, not a requirement for this helper: loose mirrors live beside the
copied executable at `HollowCountry\...` and `HollowCountryExpansionAI\...`.
`@HollowCountry` is the mod container; it is not the resource prefix. Both commands
include `-filePatching`. Config changes still require a new bootstrap configuration.

The [server configuration reference](https://community.bohemia.net/wiki/DayZ:Server_Configuration)
documents `allowFilePatching=1` for patching clients. Its launch-parameter table
currently describes `-filePatching` backwards relative to the Modding Basics
example; this tooling follows the tutorial, with native resolution explicitly
unverified. The shared copied executable, loose-only script-directory discovery,
`-server`/loopback behaviour and config-only bootstrap must all be proved by the
lead. No DayZ `-help` probe was run because **any game process was forbidden**.

Observed in this worker session: installed paths and required dependency folders
exist; default plan resolves them without writes; Windows PowerShell's parser
accepted the generated launch script with `parse_errors=0`. That parser check
**did not execute the launch script**. No game or Workbench process was started.
The installed `dayz.gproj` and existing `HC_TxaBuild.c` pattern were inspected;
they establish neither debugger attachment nor a headless compiler verdict.

## Workbench Script Editor attachment (lead procedure; unverified here)

Prepare the DayZ Tools project drive/native scripts according to Bohemia's
[Workbench Script Debugging](https://community.bistudio.com/wiki/DayZ:Workbench_Script_Debugging)
guide. Use the installed version's sources; keep the pinned native cache at
`~/.cache/hollow-country/native-scripts/scripts-1.30.164289` local. Do not copy it
into Git. The guide describes automatic attachment when Script Editor and
DayZDiag run, then breakpoints and stepping. Verify the connection notification.

After the lead launches the pair, open Workbench from Windows PowerShell:

```powershell
& 'D:\SteamLibrary\steamapps\common\DayZ Tools\Bin\Workbench\WorkbenchApp.exe' `
  '-gproj=D:\SteamLibrary\steamapps\common\DayZ Tools\Bin\Workbench\dayz.gproj' `
  '-filePatching' `
  '-mod=D:\HollowCountryLocal\diag-engine\HollowCountry;D:\HollowCountryLocal\diag-engine\HollowCountryExpansionAI'
```

Open Script Editor and the staged `.c` file, not a stale copy in another worktree.
Confirm the target is the server for server-owned code or the client for client
presentation. With two Diag instances, inspect the installed UI's target selector;
automatic selection is not a guarantee of the intended peer. Set a breakpoint in
an executable method, trigger it, inspect locals/call stack, add a simple variable
to Watch, step and continue. Watch expressions should not mutate gameplay state.
Exact target-selector/watch labels and shortcuts are **UI checks still pending**;
no speculative debug-port flag is added. If the source is absent from Resource
Browser, fix project source visibility before trusting breakpoints. Keep source
and loaded script versions aligned after refresh/reload. Never leave the server
paused while assessing stalls or performance.

## Diag menu (documented; installed UI unverified)

The [official Diag Menu reference](https://community.bohemia.net/wiki/DayZ:Diag_Menu)
lists `Win+Alt` in a 3D viewport, arrows to select/change values and Backspace to
leave a submenu; `Ctrl+Num9` toggles the pointer.

| Inspection | Menu/action |
| --- | --- |
| Loot volumes | Game → Central Economy → Loot Spawn Edit → Spawn Volume Vis / Setup Vis |
| Navigation | AI → Debug NavMesh; Num0 start, Num4 end, Num5 nearest position, Num6 raycast |
| AI pathing/behaviour | AI → Debug Path Agent / Debug AI Agent; target an AI |
| Camera | Game → Free Camera; WASD, Q/Z, mouse; End returns to player camera |

**Most Central Economy diagnostics require a single-player mission with CE**;
the reference says only Building Stats works in multiplayer/without CE. This
server/client pair cannot prove loot-volume visualization. For CE visualization,
close the pair first and use a separate disposable offline CE mission with one
Diag process. Navmesh visualization is client-side context, not proof of server
AI decisions. Avoid regeneration/export/edit actions during inspection. Keep
FrCam Player Move off; do not use player teleport bindings.

## Logs and lead acceptance

Print a bounded, privacy-filtered snapshot (choose the actual file name locally):

```sh
python3 -B -m tools.setup.diag_session --log /mnt/d/HollowCountryLocal/diag-edit-001/profiles/server/DayZDiag_example.RPT
python3 -B -m tools.setup.diag_session --log /mnt/d/HollowCountryLocal/diag-edit-001/profiles/server/script_example.log
python3 -B -m tools.release.rpt_summary /mnt/d/HollowCountryLocal/diag-edit-001/profiles/server/DayZDiag_example.RPT
```

The helper prints only `[HC ...]` messages and script/compiler errors through the
existing release privacy filter. Oversized lines are discarded. It does not
follow logs or award acceptance; privacy filtering may drop error text. Use
`rpt_summary` separately for the full boot verdict and raw failure detection.
Never share unfiltered RPTs, debugger output, profile data or screenshots with
player/account information in this public repository.

Lead checks still required, with the commands above:

1. Launch one fresh session. Record installed build, exact source revision/dirty
   state and config/PBO hashes. Prove the server and single client actually load
   the staged HC/HCX scripts with clean module readiness and no crash/stall.
2. Change a harmless existing diagnostic string locally, refresh loose sources,
   use the supported reload or a new session, and observe the changed HC output.
   Revert the probe afterwards. Prove layout/data reopening independently; file
   patching is not universal hot reload.
3. Attach Script Editor to each intended peer, hit a breakpoint and inspect a
   watch value. Record target selection and reload behaviour without private data.
4. Inspect camera/navmesh menus; test CE overlays in a separate offline mission.
   Record unavailable menus as deferred, not accepted.
5. Run the existing signed PBO friendcycle build/boot separately. See
   `python3 -B -m tools.release.friendcycle --help` and
   [MOD_DEVELOPMENT.md](../MOD_DEVELOPMENT.md). This helper neither builds a release
   from a clean commit nor writes `BUILD_MANIFEST.json`; its local receipt is not
   a release manifest. Diag iteration complements signature, generated-asset,
   installer and normal-server boot checks. Neither path proves multiplayer.

Focused tooling validation:

```sh
python3 -B -m unittest tests.unit.test_diag_session -v
```

No Enforce files are changed by this implementation. Offline tests cover fake
installs/interop only. Target-load performance remains provisional.

Integration note: the existing `/docs/*` Git ignore rule hides this new document.
The lead must allowlist `docs/tools/` before the writer stages it; this worker
does not own `.gitignore` and cannot write Git metadata.
