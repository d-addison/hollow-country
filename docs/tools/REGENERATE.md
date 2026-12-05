# Generated artefact checks

Run `python3 -B -m tools.package.regenerate_all --check` (also the default).
Preland runs this gate over the full tree, including with `--changed`.
Committed outputs are read-only: fresh generation uses temporary destinations or
in-memory bytes, and compares every declared committed output byte for byte.
There is no repair/write mode in this command. A mismatch is a finding to review
through the individual generator workflow, never an instruction to regenerate blindly.

Each generator prints one `PASS`, `FAIL` or `SKIP` line, followed by
`regenerate_all: pass|fail checked=N failed=N skipped=N`. Checked counts PASS
and FAIL; skipped inputs never count as current. Any FAIL exits nonzero.
`--require-installed` also exits nonzero for any SKIP. A permissive summary
of `pass` with skips means only the available checks passed.
Children have a 60-second timeout each (`--timeout` overrides it), and failure
diagnostics use the shared privacy filter. The existing validation CLI runs
first where it checks independent invariants; a passing validation alone cannot
establish freshness. Reproduction-only CLIs (routes, loot slack, inventory sizes,
variety packs and weapon deltas) use the receipt adapter directly, so they do not
regenerate once in their CLI and again for the receipt.

The `GENERATORS` table and `generated_digests.contracts()` cover admin world
catalogue, military loot, inventory sizing (both addon configs and the pack
size table), firearms, loot-point preservation, optional weapon packs, GUI
icons (PNGs, PAAs and their manifest), new buildings, economy delta, AI sites
and the animation addon config plus its generated variant policy. Tests reconcile the two inventories and discover
argparse check modes so a new checker needs an entry or a reasoned exclusion.
The admin catalogue and military-loot writers accept `--out` for disposable
regeneration; their default output and rendering remain unchanged.

Installed inputs are read-only. `--addons` defaults to the shared release
`ship_inputs.ADDONS` constant. `--source` selects a pristine stock mission;
its default is `mpmissions/dayzOffline.chernarusplus` beside Addons.
Inventory checks also need declared Workshop provider Addons directories
(`--workshop` overrides the usual root). Optional weapon packs need existing
external reports: `--snafu-report` and `--tactical-flava-report`.
Geometry regeneration uses the in-repo ODOL reader (`tools/audit/odol56.py`); it
needs no reader download, pin or argument (`--reader` is a legacy, ignored
option, so old operator commands keep working). It does need installed
vanilla full-client Addons (dedicated-server PBOs strip visual meshes), the stock mission,
and every original native census recorded in the committed output
(`--native-census`, repeatable). A missing one of these is the SKIP reason.
GUI conversion needs working Windows interop and
ImageToPAA (`--image-to-paa`). Missing installations or reports produce SKIP;
available but invalid inputs produce FAIL.

Loot preservation also uses read-only exports of revisions `335915c6` and
`fa0c2ac8`, as documented in `docs/LOOT_POINTS.md`. Their exact input hashes
enter the digest contract. Missing historical objects fail the check; fetch
the relevant history before retrying. Geometry generation can require a
larger explicit timeout than the default.

## Input-digest receipts

Each artefact in `config/generated-digests.json` carries a versioned receipt.
Inputs combine the contract's declarations, transitive repository Python imports,
and repository files opened during generation (including import-time reads).
`sys.addaudithook` observes `open`, `os.listdir`, `os.scandir` and `glob.glob`;
listed directories bind the hash of their sorted entry names. Unread, unlisted
JSON elsewhere no longer invalidates every receipt. Complete output files also
remain inputs when they contain authored sections. Scratch outputs are excluded.
Subprocess readers (`inventory_sizes` and `gui_icons`) retain declared inputs;
the audit hook cannot observe child reads. Adapter semantic changes require a
receipt schema bump; adapters are no longer blanket input files.

Admin catalogue reproduction is offline: installed `cfgeventspawns.xml` must
match the stock SHA-256 pinned in its committed header; otherwise regeneration
reports SKIP. The fast check needs no CE file, because that pinned hash is part
of the hashed catalogue output. Supply `HC_GENERATED_OFFICIAL_CE` (or `generated_digests --official-ce`)
when that pinned XML is separate from the current stock mission. All aggregate
children inherit this read-only source override. No adapter may access the network.

Installed content is never copied into this file. Stable identities record
stock input hashes, the pinned official CE URL, the inventory providers'
PBO/config-member file-list digest (including opaque EBO presence), in-repo geometry
reader hash (`tools/audit/odol56.py`), addon file-list hashes, converter hash, and verification report
hashes. Optional pack generators validate the build/file-list evidence inside
those reports when a receipt is updated. Installed locations are not recorded.

Run these commands after reviewing the generation workflow:

```sh
python3 -B -m tools.package.generated_digests --check
python3 -B -m tools.package.generated_digests --update --all
python3 -B -m tools.package.generated_digests --check --full
python3 -B -m tools.package.generated_digests --update --artefact admin_world_catalog
```

`--check` hashes recorded inputs, listings, installed identities and committed
outputs. An unchanged receipt prints `PASS <name> unchanged since verified receipt`
without generation. Old receipts report `stale-receipt-schema`. `--full` forces
fresh reproduction and still fails stale receipts even when the regenerated
bytes match. Committed outputs are compared with their committed bytes (an
earlier run); install-time deltas without committed bytes are generated twice,
and a second-run difference fails without writing a receipt.

`--update --all` leaves current receipts alone and byte-verifies only stale ones.
It writes no receipt on a byte mismatch. Failed/unavailable artefacts retain their
previous entries; installed-input SKIP reasons remain unchanged, but a SKIP whose
retained receipt is already stale on repository inputs is a FAIL. An unchanged
second update leaves the receipt file byte-identical.

Byte-verified records are shared across worktrees under
`~/.cache/hollow-country/receipts/`. Each filename contains the SHA-256 of the
canonical complete record (inputs, listings, installed and output hashes, schema
and contract). Writes use a temporary file, fsync and atomic rename. Consumers
validate both the key and every current hash; a valid reuse prints `cache-hit`.
Corrupt entries print `cache-miss reason=corrupt` and regeneration replaces them.
An unwritable cache prints `cache-unavailable`; byte verification still applies,
but no reuse is possible. `regenerate_all` populates the same cache. It also reuses a current verified
receipt, seeding the cache from that complete map without repeating generation.

With `preland --changed`, reproduced bytes with a stale receipt report
`stale-receipt (lead refresh)`; the lead refreshes once per wave. Full preland
passes `--full` and retains stale-receipt failures. Its internal
`--reuse-verified` option allows reuse of results already verified by the earlier
aggregate, avoiding another reproduction on identical inputs. Standalone
`--check --full` always regenerates.

The production boundaries are not one generator per similarly named file:

- Committed `mission/hollow-country/ce/types.xml` and its CE append file are
  authored travel/CE inputs (`travel.validate`, first introduced by `cedceebc`).
  `military_loot.regenerate` patches the committed types in place, preserving
  other authored rows; `7aa4c46b` refreshed those fields and `837c6e8d` later
  removed the Makarov rows. The checker reproduces this patch in a temporary
  destination and compares the final bytes. No later economy writer owns it.
- `economy.generate` selects the shipped `contextual-pilot` profile, roster and
  default item policy to build a separate install-time delta. The launcher
  (`local_test_session.economy_delta`) and `economy` installation/composition
  consume that delta alongside the authored CE, rather than replacing it.
  Comparing it to the authored travel types or append file is invalid. Its full
  external delta inventory comes from `economy.DELTA_FILES`.
- `ai_patrols sites` created the original seed. Subsequent authored route,
  tuning and HC43 edits are retained inputs. Since `175a4e12`, the final writer
  is `tools.audit.gapcov_regions --write`: it preserves legacy rows and rebuilds
  `gapcov-` rows plus regional metadata. The adapter copies repository mission
  inputs into a temporary tree and runs that final stage, comparing only its
  final sites bytes; localities/story companion writes also stay temporary.

Firearms and both optional weapon packs also generate install-time deltas
outside Git, rather than committed files in this tree. Their declared delta inventories and freshly
generated hashes are recorded under `external_outputs`; these entries do not
claim that a delta was committed, installed, or packaged. A successful aggregate
check for these generators means generation validation, not a committed-output
comparison. If these deltas become committed, extend the adapter with their
actual repository destinations before packaging them.

The release builder invokes the pinned commit's digest checker, with
`--require-installed`, before modifying its disposable worktree or packaging.
It prints the refusing artefact names. Missing receipts, pending receipts,
changed inputs/sources/outputs and unavailable installed inputs all refuse release.
No boot or native tools run as part of this check.

Local test builds may pass `friendcycle --local-test-waivers`. Then an artefact
whose installed inputs are absent on this host (a checker SKIP, e.g. no stock
mission) is printed as `WAIVER generated_digests <name>` and recorded under
`generated_digests.waived_unavailable` in BUILD_MANIFEST.json instead of refusing.
Missing or pending receipts, changed inputs and stale outputs still refuse. A
waiver is a listed gap, never a pass: `release_gate` refuses any bundle whose
manifest is not `generated_digests.strict: true` with no waivers.

For release inputs whose locations are not release-builder options, set
`HC_GENERATED_SOURCE`, `HC_GENERATED_SNAFU_REPORT`,
`HC_GENERATED_TACTICAL_FLAVA_REPORT`, and `HC_GENERATED_IMAGE_TO_PAA` as needed.
`HC_GENERATED_NATIVE_CENSUS` accepts a JSON array of census paths.
The digest CLI accepts the same environment defaults; explicit flags override
them. These paths stay local and must never be put into the receipt file.
Run the strict digest CLI with the exact intended installed inputs before a
release. Offline freshness does not establish DayZ runtime behaviour.

## Geometry validation versus regeneration

The original `loot_point_preserve --check` compares historical point-loss
receipts, and `new_buildings check` dry-runs the shipped layer against stock
mission XML. Neither loads an ODOL reader. These existing checks still run
first. A subsequent SKIP saying `existing validation passed; byte regeneration:`
followed by a missing input (the stock mission files or the installed vanilla
Addons) means that validation passed but fresh geometry generation could not
run: the new stage needs those installed inputs in addition to the old checks'
inputs. The ODOL reader is in the repo and is never the missing input. A SKIP is
not a byte-freshness pass, and strict installed-input verification still refuses
it. Original native censuses must also be supplied if used.

Byte mismatches report entry additions/removals/changes and example names;
JSON also reports changed metadata paths. Zero changed entries can still fail
for stale metadata or serialization. Never update outputs or receipts solely
to silence these findings.
