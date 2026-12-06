"""Check an install and observe a boot; starting requires explicit --start.

python3 -B -m tools.release.checkstart --bundle 'D:\\HollowCountryLocal\\friend-bundle-N'
Without --start, attach to the newest RPT (or --rpt); never launch a process.
With --start, require no server running, invoke start-server.bat, follow a NEW RPT.
Exit codes: 0 connect-enabled after settle, readiness convergence and R4 <= configured Hive allowance; 2 install check failed; 3 compile;
4 crash/dump; 5 process gone; 6 stall; 7 readiness exceeds R4 on the RPT clock; 8 interop unknown;
9 input/start/timeout error (also world_config_invalid); 10 persistence corruption; 11 runtime script error;
130 interrupted. No exit path stops the server. --world applies config/worlds/<world>.json (design B.5): a
listed (module, world_data_missing|world_unreviewed) not-ready line is a printed waiver, never acceptance.
"""
import argparse
from contextlib import ExitStack
from tools.release.host_lock import host_lock, LockRefused
import math
import re
from pathlib import Path
import time

from tools.package import world as worlds
from tools.setup import winproc
from tools.release.rpt_summary import Summary, failure, filtered, MISSION_LOADED, READY, ReadinessTiming
from tools.release.acceptance_targets import load_targets, TargetsError

CODES = {'compile_failed': 3, 'crashed': 4, 'process_gone': 5,
         'stalled': 6, 'not_ready': 7, 'interop_unknown': 8,
         'input_error': 9, 'timed_out': 9, 'persistence_corrupted': 10, 'script_error': 11, 'connect_enabled': 0}


def psquote(value):
    return "'" + str(value).replace("'", "''") + "'"


def newest(profiles):
    return max(profiles.glob('*.RPT'), key=lambda p: p.stat().st_mtime_ns, default=None)


def dumps(profiles):
    # Metadata only; never open dumps or private profile files.
    result = {}
    for pattern in ('*.mdmp', '*.dmp', '*.crash', '*.MDMP', '*.DMP'):
        for path in profiles.glob(pattern):
            info = path.stat()
            result[path] = (info.st_mtime_ns, info.st_size)
    return result


def watch(args, before, old_dumps, *, targets=None):
    try:
        targets = load_targets() if targets is None else targets
        r4_limit = targets['readiness_max_after_hive_seconds']
    except TargetsError as error:
        print('checkstart acceptance targets invalid: ' + str(error), flush=True)
        return 'input_error', args.rpt
    waivers = getattr(args, 'world_waivers', frozenset())
    timing = ReadinessTiming(waivers)
    began = last_growth = time.monotonic()
    connected_at = None
    rpt = args.rpt
    position = 0
    pending = b''
    discard = False
    identity = None
    observed_running = False
    mission_loaded = False
    script_error = False
    unknown_polls = 0
    ready_last = {}
    pending_at_settle = None

    def pending_modules():
        return sorted(module for module, (ready, reason) in ready_last.items()
                      if not ready and not worlds.waived(waivers, module, reason))

    def report_pending(modules):
        details = '; '.join(f'{module} reason={ready_last[module][1]}' for module in modules)
        safe = filtered('checkstart readiness deadline exceeded: ' + details)
        if safe:
            print(safe, flush=True)

    while True:
        now = time.monotonic()
        if now - began >= args.timeout_seconds:
            # A wall deadline without RPT proof cannot establish an R4 failure.
            modules = pending_modules()
            if now - began >= args.ready_deadline_minutes * 60 and modules:
                print('checkstart R4 unavailable: readiness observation deadline reached without RPT timing proof', flush=True)
                return 'input_error', rpt
            return 'timed_out', rpt
        if any(old_dumps.get(p) != stamp for p, stamp in dumps(args.profiles).items()):
            return 'crashed', rpt
        if rpt is None:
            candidate = newest(args.profiles)
            if candidate and (not args.start or candidate not in before):
                rpt = candidate
        batch_outcome = None
        if rpt is not None:
            stat = rpt.stat()
            current_identity = (stat.st_dev, stat.st_ino)
            if identity is not None and (current_identity != identity or stat.st_size < position):
                return 'input_error', rpt
            identity = current_identity
            if stat.st_size > position:
                last_growth = now
                # Drain a bounded chunk per poll; skip oversized/partial lines.
                with rpt.open('rb') as stream:
                    stream.seek(position)
                    block = stream.read(1024 * 1024)
                    position = stream.tell()
                for part in block.splitlines(keepends=True):
                    pending += part
                    if len(pending) > 16384:
                        pending = b''
                        discard = True
                    if not part.endswith(b'\n'):
                        continue
                    if not discard:
                        line = pending.decode('utf-8', errors='replace')
                        timing.observe(line)
                        mission_loaded = mission_loaded or bool(MISSION_LOADED.search(line))
                        verdict = failure(line, mission_loaded)
                        if verdict == 'script_error':
                            script_error = True
                            verdict = None
                        # Match Summary's last-line rule and bounded module inventory.
                        if verdict == 'not_ready' or ('[HC Ready]' in line and READY.search(line)):
                            field = re.search(r'\bmodule=([^\s;]+)', line)
                            if field and (field.group(1) in ready_last or len(ready_last) < 256):
                                reason = re.search(r'\breason=([^\s;]+)', line)
                                ready_last[field.group(1)] = (
                                    verdict != 'not_ready', reason.group(1).strip() if reason else 'unspecified')
                        if verdict == 'not_ready':
                            verdict = None
                        if verdict and (batch_outcome is None or verdict == 'compile_failed'):
                            batch_outcome = verdict
                        if 'Player connect enabled' in line and connected_at is None:
                            connected_at = now
                    pending = b''
                    discard = False
            if batch_outcome:
                return batch_outcome, rpt
        state = winproc.process_state(args.image, **args.interop)
        if state == 'gone':
            if not args.start or observed_running or time.monotonic() - began >= 15:
                return 'process_gone', rpt
        elif state == 'running':
            observed_running = True
        # WSL interop flakes (vsock accept timeouts) for single polls; only a run of
        # consecutive unknown states ends the watch.
        unknown_polls = unknown_polls + 1 if state == 'unknown' else 0
        if unknown_polls >= 5:
            return 'interop_unknown', rpt
        now = time.monotonic()
        if now - last_growth >= args.stall_seconds:
            return 'stalled', rpt
        # Drain all bytes present before passing, including errors after connect.
        caught_up = rpt is not None and rpt.stat().st_size <= position
        modules = pending_modules()
        r4 = timing.result(r4_limit)
        if caught_up and r4['status'] != 'unavailable' and r4['late']:
            print('checkstart R4 failed: ready after Hive allowance: ' + ', '.join(r4['late']), flush=True)
            return 'not_ready', rpt
        # Only the RPT clock can establish a missed R4 allowance. Buffered
        # output may arrive long after the events it describes.
        if (caught_up and not timing.invalid and timing.hive_at is not None and modules
                and timing.clock - timing.hive_at > r4_limit):
            report_pending(modules)
            print('checkstart R4 failed: Hive readiness allowance exceeded', flush=True)
            return 'not_ready', rpt
        if state == 'running' and connected_at is not None and caught_up and now - connected_at >= args.settle_minutes * 60:
            if not modules:
                if r4['status'] == 'failed':
                    print('checkstart R4 failed: enabled modules lack timely readiness evidence', flush=True)
                    return 'not_ready', rpt
                if r4['status'] != 'passed':
                    print('checkstart R4 unavailable: Hive/readiness timing evidence missing or invalid', flush=True)
                    return 'script_error' if script_error else 'input_error', rpt
                if r4['ready_before_hive']:
                    print('checkstart R4 ready before Hive; counted at 0s: '
                          + ', '.join(r4['ready_before_hive']), flush=True)
                if pending_at_settle is not None:
                    safe = filtered(f'checkstart readiness converged after {now - began:g}s '
                                    f'(pending at settle: {", ".join(pending_at_settle)})')
                    if safe:
                        print(safe, flush=True)
                return 'script_error' if script_error else 'connect_enabled', rpt
            if pending_at_settle is None:
                pending_at_settle = modules
                safe = filtered('checkstart settle window passed; readiness pending: ' + ', '.join(modules))
                if safe:
                    print(safe, flush=True)
        if now - began >= args.ready_deadline_minutes * 60 and modules and caught_up:
            print('checkstart R4 unavailable: readiness observation deadline reached without RPT timing proof', flush=True)
            return 'input_error', rpt
        time.sleep(args.poll_seconds if caught_up or rpt is None else 0)


def main(argv=None, *, targets=None, entries=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bundle', required=True, help='Windows path to extracted friend bundle')
    parser.add_argument('--server-root', default=r'E:\HollowCountryLocal\friend-local-1', help='Windows path')
    parser.add_argument('--profiles', type=Path, default=Path('/mnt/e/HollowCountryLocal/friend-local-1/profiles'))
    parser.add_argument('--rpt', type=Path, help='attach to this existing RPT; incompatible with --start')
    parser.add_argument('--start', action='store_true', help='explicitly authorize start-server.bat')
    parser.add_argument('--image', default='DayZServer_x64.exe')
    parser.add_argument('--stall-seconds', type=float, default=180)
    parser.add_argument('--settle-minutes', type=float, default=0)
    parser.add_argument('--ready-deadline-minutes', type=float, default=None,
                        help='readiness deadline from watch start; at least settle and at most total timeout '
                             '(default: 15, or the settle minutes when longer, capped at the timeout)')
    parser.add_argument('--timeout-seconds', type=float, default=900,
                        help='total watch deadline, including settle and readiness (default: 900)')
    parser.add_argument('--poll-seconds', type=float, default=5)
    parser.add_argument('--interop-attempts', type=int, default=3)
    parser.add_argument('--interop-timeout', type=float, default=30)
    parser.add_argument('--retry-seconds', type=float, default=2)
    parser.add_argument('--system32', type=Path, default=winproc.SYSTEM32)
    parser.add_argument('--interop-cwd', default='/mnt/c')
    worlds.add_world_arg(parser)
    args = parser.parse_args(argv)
    if args.start and args.rpt:
        parser.error('--rpt cannot be used with --start')
    for name in ('stall_seconds', 'timeout_seconds', 'poll_seconds', 'interop_timeout'):
        if not math.isfinite(getattr(args, name)) or getattr(args, name) <= 0:
            parser.error('time limits must be finite and positive')
    if not math.isfinite(args.settle_minutes) or args.settle_minutes < 0:
        parser.error('settle minutes must be finite and nonnegative')
    if args.ready_deadline_minutes is None:
        args.ready_deadline_minutes = min(max(15.0, args.settle_minutes), args.timeout_seconds / 60)
    if not math.isfinite(args.ready_deadline_minutes) or args.ready_deadline_minutes < args.settle_minutes:
        parser.error('ready deadline minutes must be finite and at least settle minutes')
    if args.ready_deadline_minutes * 60 > args.timeout_seconds:
        parser.error('ready deadline must not exceed timeout seconds')
    if not args.profiles.is_dir():
        parser.error('profiles directory unavailable')
    args.interop = dict(attempts=args.interop_attempts, timeout=args.interop_timeout,
                        retry_seconds=args.retry_seconds, system32=args.system32, cwd=args.interop_cwd)
    world_options = {}
    if args.world_explicit:
        # Validated before the install check or any launch; an invalid config never yields a verdict.
        try:
            world_options = dict(world=args.world, waivers=worlds.load_waivers(args.world))
        except worlds.WorldConfigInvalid as error:
            print('refused ' + str(error))
            print('boot_verdict=input_error')
            return 9
        args.world_waivers = world_options['waivers']  # empty on the legacy world
    rpt = None
    lease = ExitStack()
    try:
        targets = load_targets() if targets is None else targets
        if args.start:
            lease.enter_context(host_lock('checkstart'))
        # Use PowerShell argument quoting; no shell interpolation on Linux.
        check = ("$env:PYTHONDONTWRITEBYTECODE='1'; Set-Location -LiteralPath " + psquote(args.bundle)
                 + "; if (-not $?) { exit 2 }; & py -3 -m tools.setup.friend_install --bundle "
                 + psquote(args.bundle) + ' --server-root ' + psquote(args.server_root)
                 + ' --check; exit $LASTEXITCODE')
        result = winproc.run('powershell', [check], **args.interop)
        print(f'install_check_rc={result.returncode} attempts={result.attempts}', flush=True)
        for line in (result.stdout + '\n' + result.stderr).splitlines():
            safe = filtered(line)
            if safe:
                print(safe)
        if result.returncode:
            return 2
        old_dumps = dumps(args.profiles)
        before = set(args.profiles.glob('*.RPT'))
        if args.start:
            state = winproc.process_state(args.image, **args.interop)
            if state != 'gone':
                print('start refused: process state=' + state)
                return 8 if state == 'unknown' else 9
            # Emit an acknowledgement for a normally silent Start-Process.
            # Never retry this side effect: Windows may launch the server even
            # if its acknowledgement is lost. The operator can attach afterward.
            script = ("$ErrorActionPreference='Stop'; Start-Process -FilePath "
                      + psquote(args.server_root.rstrip('\\/') + '\\start-server.bat')
                      + ' -WorkingDirectory ' + psquote(args.server_root)
                      # /min: the server window starts minimized and never takes focus
                      # from a game the owner is playing (cmd START /MIN does not activate).
                      + " -ArgumentList '/min' -WindowStyle Hidden; Write-Output 'HC launch acknowledged'")
            started = winproc.run('powershell', [script], **dict(args.interop, attempts=1))
            if started.returncode:
                print('start failed')
                return 9
        outcome, rpt = watch(args, before, old_dumps, targets=targets)
        activity_result = None
        if rpt is not None:
            summary = Summary(rpt, targets=targets, entries=entries, **world_options)
            try:
                summary.scan().print()
                activity_result = summary.activity
                if (summary.outcome in ('compile_failed', 'crashed', 'persistence_corrupted')
                        or (summary.outcome == 'not_ready' and outcome != 'input_error')
                        or (summary.outcome == 'script_error' and outcome == 'connect_enabled')):
                    # The full summary can see a failure beyond the tail chunk.
                    outcome = summary.outcome
                if outcome == 'connect_enabled':
                    r4 = summary.readiness_timing.result(targets['readiness_max_after_hive_seconds'])
                    if r4['status'] != 'passed':
                        outcome = 'not_ready' if r4['status'] == 'failed' else 'input_error'
            finally:
                summary.close()
        print('boot_verdict=' + outcome)
        if rpt is not None:
            from tools.validate.tick_cost_report import print_rules
            print_rules(rpt)
        if activity_result is not None:
            from tools.release.activity_check import summary_line
            print(summary_line(activity_result))
        return CODES.get(outcome, 9)
    except TargetsError as error:
        print('checkstart acceptance targets invalid: ' + str(error))
        print('boot_verdict=input_error')
        return 9
    except LockRefused as error:
        print(str(error))
        return 9
    except winproc.InteropError:
        print('boot_verdict=interop_unknown')
        return 8
    except (OSError, ValueError):
        print('boot_verdict=input_error')
        return 9
    except KeyboardInterrupt:
        print('observation interrupted; server state unchanged by observer')
        return 130
    finally:
        lease.close()


if __name__ == '__main__':
    raise SystemExit(main())
