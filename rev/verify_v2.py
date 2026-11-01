#!/usr/bin/env python3
"""Machine checks for the V2 consensus report (rev/4_V2.md).

The point of this file is to make the *arguments* falsifiable, not to re-run the
repository's own gate. Every claim in `rev/4_V2.md` §4 (what I refute) and §7
(the canonical `V2-*` registry) becomes a probe here, so the next agent can
agree or disagree by running one command instead of trusting prose.

Three groups:

  R   — the refutations. Each probe asserts that the *code pattern which makes a
        rejected claim false* is still there. If an R probe fails, my objection
        no longer holds and the rejected finding has to be re-opened.
  V2  — the accepted findings. Each probe asserts that the defect is still
        visible in the code (`--expect=present`, default) or gone
        (`--expect=fixed`, after the fixes land).
  Q   — the quarantine: defects found by *building* the Go core in round 4
        (rev/4_V4.md), listed in rev/4_V2.md §7.5. Outside the frozen registry,
        but tracked by a probe so the fix has an acceptance test.
  G   — one probe about the gate itself: every file the probes read must exist.
        Without it a probe of the shape `read(x) or ""` passes on an empty tree
        while checking nothing (rev/02_V6.md M-1).

A probe proves a *pattern*, not a *runtime effect*. Where a finding needs a
device, a Windows host or a toolchain, the registry says so and this script does
not pretend otherwise: those are listed in `NEEDS_RUNTIME` and reported as SKIP.

Usage:
    python3 rev/verify_v2.py                    # baseline: findings present
    python3 rev/verify_v2.py --expect=fixed     # after fixes: findings gone
    python3 rev/verify_v2.py --only=R           # refutations only
    python3 rev/verify_v2.py --verbose

Exit code is 0 only when every executed probe met its expectation.
"""

from __future__ import annotations

import argparse
import os
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "SOURCE_CODE"

CORE = "SOURCE_CODE/core/server"
PC = "SOURCE_CODE/pc"
MOB = "SOURCE_CODE/mobile"

# Findings that a static probe cannot settle: they need a device, a Windows host,
# or a toolchain. Kept here so the script stays honest about its own reach.
NEEDS_RUNTIME = {
    "V2-207": "mobile Stop()/TUN ordering — needs a device",
    "V2-208": "global Xray protector — needs a device",
    "V2-209": "sync.Once error swallow — needs a device",
    "V2-210": "retire timers accumulate — needs a device",
    "V2-301": "code fixed in tree (88d); the block itself still needs Windows + WFP",
    "V2-106": "registry path — static only; effect needs Windows",
    "V2-113": "gate listen default — needs an Xray config with LAN inbound",
}

# Cards the leader has already fixed in *this* tree. Kept here so one command
# stays honest across the review -> fix transition: in `present` mode these
# probes must report the defect as gone, everything else as still there. When a
# fix lands, add its ID here in the same commit — the probe is the receipt.
FIXED_IN_TREE = {
    "V2-301": "NetGuard::Hold returns bool; a refused hold cancels the automatic restart",
    "Q-05": "runUrlTests declaration and definition agree again",
    "Q-06": "pipeline_request_stop is no longer static",
    "Q-07": "%1 is back inside the string literal in edit_chain.cpp",
    "Q-08": "mainwindow_chain.cpp includes mainwindow.h, not the interface header",
    "Q-10": "probeTargetOnce no longer reads `cancelled` off a URLTestResp",
    "V2-101": "fatal exits go through emergencyExit -> teardownAll (rev/4_V6.md)",
    "V2-301-2": "both early returns in the core-exit handler clear the pending-start flag",
    "Q-01": "gen/*.pb.go are committed, so a clone builds without protoc",
    "V2-118": "ipc.ConnectIPC returns errors; main.go owns the retry policy",
    "V2-108a": "the too-frequent branch lifts the WFP hold before it returns (design 3.5)",
    "V2-102": "the RPC frame goes out as one write, and a torn frame drops the connection",
    "V2-104": "the idle decision and taking the instance share one critical section",
    "V2-304": "DNS, WARP and wg-quick split host/port through one IPv6-aware helper",
    "V2-309": "the subscription splitter tracks JSON strings, so a brace in a value is text",
    "V2-319": "no unreachable return, and the parent-exit line does not print a nil error",
    "V2-316": "the bucket boundary is a floor in SQL, not SQLite's truncating divide",
    "V2-305": "the WARP endpoint goes through the same helper",
    "V2-306": "a wg-quick Endpoint goes through the same helper",
    "V2-119": "a stuck start exits through an injectable hook that main points at emergencyExit",
    # --- agent 3 fix wave (rev/3_V3-fixes.md + A3 wave, PR variant b) ---
    # Same commit as the fixes themselves; the probe stays the receipt.
    "V2-104": "the gate sweep re-checks idle under g.mu before detaching",
    "V2-105": "all 14 winipcfg files carry a windows build constraint",
    "V2-106": "single backslashes in the raw registry path",
    "V2-108": "Restart waits for the fact of exit (3 s, bounded) and does not fake a start",
    "V2-113": "the gate bridge defaults to 0.0.0.0 like Xray itself",
    "V2-114": "the gate error names the inbound (tag or #i)",
    "V2-115": "networksetup Index results are bound-checked before slicing",
    "V2-206": "the session keeps its random bridgeSecret across swaps",
    "V2-307": "the updater tolerates a release asset without a pre-release suffix",
    "V2-302": "unreachable-without-reject no longer falls through to the reject (A3-01)",
    "V2-312": "the fullConfig branch is restored (A3-05)",
    "V2-315": "the crash classifier knows a kill from a crash (A3-10)",
    "V2-316": "the bucket expression floors instead of truncating (A3-02)",
    "V2-319": "the dead second return is gone (A3-09)",
}


def _flip(name: str, expect: str) -> str:
    """In `present` mode a fixed card is expected to be *absent*."""
    if expect != "present":
        return expect
    for ident in FIXED_IN_TREE:
        # exact id, so "Q-05" does not also flip "Q-05-REFUTED"
        if re.match(re.escape(ident) + r"(?![\w-])", name):
            return "fixed"
    return expect


@dataclass
class Result:
    group: str
    name: str
    ok: bool
    detail: str = ""
    skipped: bool = False


@dataclass
class Report:
    results: list[Result] = field(default_factory=list)

    def add(self, group: str, name: str, ok: bool, detail: str = "", skipped: bool = False) -> None:
        self.results.append(Result(group, name, ok, detail, skipped))

    def failed(self) -> list[Result]:
        return [r for r in self.results if not r.ok and not r.skipped]

    def skipped(self) -> list[Result]:
        return [r for r in self.results if r.skipped]


# --------------------------------------------------------------------------
# primitives


# Inputs the gate itself depends on exit.
#
# A probe written as `read(x) or ""` + regex cannot tell "the pattern is gone"
# from "the file is gone", so on an empty tree it passes while checking nothing.
# Verity's M-1 measured 15 of 113 doing exactly that (rev/02_V6.md §2.4, and I
# reproduced 21 on this tree). Patching fifteen probes one by one would fix the
# fifteen and leave the sixteenth to the next person, so the recording happens
# in the primitives: everything the gate reads is noted here, and one probe at
# the end fails if any of it was missing.
_MISSING: list[str] = []

# Paths a probe may legitimately find absent, e.g. one that asserts a file must
# not exist. Empty today — V2-403 uses `.exists()` directly rather than `read`.
ABSENT_OK: set[str] = set()


def read(rel: str) -> str | None:
    path = ROOT / rel
    if not path.exists():
        if rel not in ABSENT_OK:
            _MISSING.append(rel)
        return None
    return path.read_text(errors="replace")


def code_only(text: str) -> str:
    """Drop comments before looking for a call.

    A probe that greps for `log.Fatalf` in a file which *explains* log.Fatalf
    matches the explanation (this bit me once already, and V2-118 is the second
    time it would have: the fix documents what it removed).
    """
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return "\n".join(line.split("//")[0] for line in text.splitlines())


def count(rel: str, pattern: str) -> int:
    text = read(rel)
    if text is None:
        return -1
    return len(re.findall(pattern, text))


def probe_count(report: Report, group: str, name: str, rel: str, pattern: str,
                expected: int, expect: str) -> None:
    """Exact count of `pattern` in `rel`.

    `expected` is the baseline count. In `fixed` mode an expected 0 flips to
    "must be >= 1" (the marker of a fix), which is the same convention as
    tools/verify/run_all.py so one mental model covers both scripts.
    """
    expect = _flip(name, expect)
    got = count(rel, pattern)
    if got < 0:
        report.add(group, name, False, f"{rel} does not exist")
        return
    if expect == "present":
        ok = got == expected
        detail = f"{got} hit(s) in {rel} (baseline {expected})"
    else:
        ok = got >= 1 if expected == 0 else got == 0
        detail = f"{got} hit(s) in {rel} (fixed expects {'>=1' if expected == 0 else '0'})"
    report.add(group, name, ok, detail)


def probe(report: Report, group: str, name: str, ok: bool, detail: str, expect: str = "present") -> None:
    """Boolean probe whose truth value *is* the finding (or the refutation)."""
    expect = _flip(name, expect)
    report.add(group, name, ok if expect == "present" else not ok, detail)


# --------------------------------------------------------------------------
# group R — refutations from rev/4_V2.md §4


def check_refutations(report: Report, verbose: bool) -> None:
    # R-01/R-02  `*_windows.go` is its own build constraint, so nothing of the
    # sort compiles on Linux and the "project will not build" claim is false.
    goos = {"server_windows.go": f"{CORE}/server_windows.go",
            "dns_manager_windows.go": f"{CORE}/internal/boxdns/dns_manager_windows.go"}
    ok, detail = True, []
    for name, rel in goos.items():
        text = read(rel)
        if text is None:
            ok = False
            detail.append(f"{rel}: missing")
            continue
        # A windows-only file may carry an explicit tag; what matters is that it
        # cannot reach a Linux build: the `_windows` suffix guarantees that.
        detail.append(f"{name}: suffix _windows -> windows-only")
    report.add("R", "R-01/02 *_windows.go is a GOOS constraint, not a missing tag", ok,
               "; ".join(detail))

    # R-03  Windows never reads IsPrivileged: Configs.cpp takes Windows_IsInAdmin().
    cfg = read(f"{PC}/src/global/Configs.cpp") or ""
    win_branch = re.search(
        r"#ifdef Q_OS_WIN\s*\n\s*admin = Windows_IsInAdmin\(\);", cfg) is not None
    mobile_uses = sum(count(rel, "IsPrivileged") for rel in _walk(f"{MOB}", ".kt"))
    report.add("R", "R-03 IsPrivileged is dead on Windows (Windows_IsInAdmin instead)",
               win_branch and mobile_uses == 0,
               f"Configs.cpp windows branch={win_branch}, mobile refs={mobile_uses}")

    # R-04  closeMonitor uses a 10 s timeout and the context is cancelled right
    # after Start(), so the log.Fatal branch is unreachable.
    timeout = read("SOURCE_CODE/core/third_party/sing-box/constant/timeout.go") or ""
    ten = re.search(r"FatalStopTimeout\s*=\s*10\s*\*\s*time\.Second", timeout) is not None
    run = read(f"{CORE}/internal/boxmain/cmd_run.go") or ""
    ordered = re.search(r"err = instance\.Start\(\)\s*\n\s*finishStart\(\)", run) is not None
    report.add("R", "R-04 closeMonitor is 10s and its ctx is cancelled after Start", ten and ordered,
               f"FatalStopTimeout=10s: {ten}, finishStart() after Start(): {ordered}")

    # R-05  core_running never leaves the GUI thread.
    refs = []
    for rel in _walk(f"{PC}/src", ".cpp") + _walk(f"{PC}/include", ".h"):
        text = read(rel) or ""
        if "core_running" in text:
            refs.append(rel)
    allowed = {
        f"{PC}/include/database/SettingsRepo.h",  # the field declaration
        f"{PC}/src/sys/Process.cpp",
        f"{PC}/src/ui/mainWindow/mainwindow_setup.cpp",
        f"{PC}/src/ui/mainWindow/mainwindow_profile_lifecycle.cpp",
        f"{PC}/src/ui/mainWindow/mainwindow_swap.cpp",
    }
    stray = [r for r in refs if r not in allowed]
    report.add("R", "R-05 core_running is GUI-thread only", not stray,
               f"{len(refs)} file(s); stray: {stray or 'none'}")

    # R-06  nativeEventFilter runs in the GUI message loop, not a native pool.
    handler = read(f"{PC}/src/sys/windows/eventHandler.cpp") or ""
    in_filter = "windows_generic_MSG" in handler and "cleanUpFunc(0)" in handler
    report.add("R", "R-06 PowerOffTaskkillFilter runs on the GUI thread", in_filter,
               "nativeEventFilter(windows_generic_MSG) -> cleanUpFunc")

    # R-07  go.mod >= 1.22 means per-iteration loop variables are on.
    gomod = read(f"{CORE}/go.mod") or ""
    m = re.search(r"^go (\d+)\.(\d+)", gomod, re.M)
    version = f"{m.group(1)}.{m.group(2)}" if m else "?"
    ge = bool(m) and (int(m.group(1)) > 1 or int(m.group(2)) >= 22)
    report.add("R", "R-07 go.mod enables per-iteration loop vars (>=1.22)", ge, f"go {version}")

    # R-08  the "log from worker threads" family is safe by construction.
    log_cpp = read(f"{PC}/src/ui/mainWindow/mainwindow_log.cpp") or ""
    queued = "QMutexLocker locker(&logMutex)" in log_cpp and "logQueue.enqueue" in log_cpp
    report.add("R", "R-08a append_log is a locked queue, not a direct widget write", queued,
               "QMutexLocker + logQueue.enqueue")

    runner = read(f"{PC}/src/ui/mainWindow/TestRunner.cpp") or ""
    shared = "std::make_shared<ResultSink>" in runner and "QMutexLocker lock(&mu_)" in runner
    report.add("R", "R-08b ResultSink lifetime is refcounted and de-duplicated", shared,
               "make_shared + QMutexLocker")

    dbh = read(f"{PC}/include/database/Database.h") or ""
    swallows = re.search(r"void exec\(const std::string& sql, Args&&\.\.\. args\) \{\s*try \{(.*?)\} catch \(std::exception& e\) \{\s*NotifyError", dbh, re.S)
    report.add("R", "R-08c Database::exec catches, so AddBatch cannot throw out", swallows is not None,
               "exec() wraps exec0() in try/catch -> NotifyError")

    json_sql = 0
    for rel in _walk(f"{PC}/src/database", ".cpp"):
        json_sql += count(rel, r"json_extract|json_each")
    report.add("R", "R-08d SQLITE_OMIT_JSON is harmless: no json1 use in SQL", json_sql == 0,
               f"{json_sql} json1 call(s)")

    bl = read(f"{PC}/src/database/BlacklistRepo.cpp") or ""
    guarded = "profile->outbound == nullptr) return false" in bl
    report.add("R", "R-08e hasServerIdentity drops a null outbound, so no null-deref", guarded,
               "profile->outbound == nullptr -> return false")

    # R-09  the checkpoint does not silently "succeed" while readers exist.
    dbcpp = read(f"{PC}/src/database/Database.cpp") or ""
    early = re.search(r"if \(const int readers = openReaders\.load\(\); readers > 0\)", dbcpp) is not None
    report.add("R", "R-09 checkpointWal returns false while a reader is open", early,
               "openReaders > 0 -> return false (writeCount not reset)")

    # R-10  --wf-raw is a global option, so a missing --new is not a broken command.
    zap = read(f"{PC}/src/configs/zapret/ZapretManager.cpp") or ""
    raw_at = zap.find('args << "--wf-raw=" + filter;')
    udp_at = zap.find("if (!udpPorts.isEmpty() && !preset.udpArgs.isEmpty())")
    ordered = 0 <= raw_at < udp_at
    report.add("R", "R-10 Zapret always starts with global --wf-raw", ordered,
               f"--wf-raw at {raw_at}, udp group at {udp_at}")

    # R-11  traffic buckets come from the wall clock, so the truncation bug in
    # bucketExpr cannot be reached (no pre-1970 rows) -> severity stays L.
    mgr = read(f"{PC}/src/stats/traffic/TrafficStatsManager.cpp") or ""
    epoch = "QDateTime::currentSecsSinceEpoch()" in mgr
    report.add("R", "R-11 bucket_start is a live epoch, so V2-316 stays L", epoch,
               "TrafficStatsManager uses currentSecsSinceEpoch()")

    # R-12  round 2: `close(osSignals)` in the same defer means the Wait goroutine
    # is woken with (nil, false) and exits — no leak per Create() (refutes BUG-7).
    single_defer = re.search(
        r"defer func\(\) \{\s*\n\s*signal\.Stop\(osSignals\)\s*\n\s*close\(osSignals\)",
        run) is not None
    report.add("R", "R-12 close(osSignals) unblocks the Wait goroutine (no leak in Create)",
               single_defer, "signal.Stop + close in one defer -> receive returns (nil,false)")

    # R-13  `coerceAtLeast(0)` on both deltas: a counter reset after Stop/Start
    # yields 0, never a huge spike (refutes V2-N2).
    vpn = read(f"{MOB}/service/src/main/kotlin/app/phantom/service/PhantomVpnService.kt") or ""
    guarded = re.search(r"\(now\.first - up\)\.coerceAtLeast\(0\)", vpn) is not None \
        and re.search(r"\(now\.second - down\)\.coerceAtLeast\(0\)", vpn) is not None
    report.add("R", "R-13 stats deltas are clamped, so no spike after Stop/Start", guarded,
               "coerceAtLeast(0) on both up and down")

    # R-14  stopLocked() clears `running` first, so a retire timer that fires
    # after Stop() sees running != current and does nothing (refutes V2-N3).
    core = "SOURCE_CODE/core/server/mobile/phantomcore"
    swap = read(f"{core}/swap.go") or ""
    api = read(f"{core}/api.go") or ""
    order = "running = nil" in api and swap.find("if running == current") > 0
    report.add("R", "R-14 retire timer is a no-op after Stop (running = nil first)", order,
               "api.go sets running = nil; swap.go guards on running == current")


# --------------------------------------------------------------------------
# group V2 — the canonical findings, by severity block


def check_findings(report: Report, verbose: bool, expect: str) -> None:
    P = lambda name, rel, pattern, n: probe_count(report, "V2", name, rel, pattern, n, expect)

    # --- core (V2-101 … V2-115)
    # Was the headline card: dispatch logged fatal straight from the moment the
    # socket dropped. Phrased as the defect so FIXED_IN_TREE flips it.
    probe(report, "V2", "V2-101 no graceful shutdown: fatal exits bypass Stop()",
          count(f"{CORE}/dispatch.go", r'log\.Fatal\(') > 0,
          f"dispatch log.Fatal={count(f'{CORE}/dispatch.go', r'log[.]Fatal[(]')}", expect)
    P("V2-102 response frame written in two calls", f"{CORE}/dispatch.go",
      r"conn\.Write\(header\[:\]\)", 1)
    P("V2-102 second write ignores its error", f"{CORE}/dispatch.go",
      r"conn\.Write\(data\) //nolint:errcheck", 1)
    probe(report, "V2", "V2-103 box published/closed without a reader refcount",
          "func currentBox() *boxbox.Box" in (read(f"{CORE}/server.go") or "")
          and "setBoxInstance(nil, nil)" in (read(f"{CORE}/server.go") or ""),
          "currentBox() + setBoxInstance(nil,nil)", expect)
    P("V2-104 sweep checks active outside the mutex", f"{CORE}/internal/xray/gate.go",
      r"g\.active\.Load\(\) > 0[\s\S]{0,300}?g\.mu\.Lock\(\)", 1)
    leaks = _windows_leaks()
    build_leaks = [f for f in leaks if not f.endswith("_test.go")]
    test_leaks = [f for f in leaks if f.endswith("_test.go")]
    # 11 files need the fix in total. Only 9 of them break any *single* build:
    # types_32.go and types_64.go are mutually exclusive arch variants, so a
    # linux/amd64 build compiles 9 of the 10 and ignores types_32.go. The
    # toolchain (rev/4_V4.md §2) confirmed linux=9, windows=0. Keeping the file
    # count at 10+1 because that is what a fix has to touch; the probe names say
    # what each count actually means.
    # types_32.go carries `//go:build 386 || arm`; every other leak is built on
    # amd64. Counting by tag, not by file name: types_64.go *is* active here.
    active = [f for f in build_leaks
              if not re.search(r"//go:build .*\b386\b", read(f) or "")]
    probe(report, "V2", "V2-105 winipcfg: 10 build files need a windows constraint",
          len(build_leaks) == 10, f"{len(build_leaks)} non-test file(s) without a windows constraint", expect)
    probe(report, "V2", "V2-105 winipcfg: 9 of them break linux/amd64 (arch variants are exclusive)",
          len(active) == 9, f"{len(active)} active on one arch: {sorted(os.path.basename(x) for x in active)}", expect)
    probe(report, "V2", "V2-105 winipcfg breaks `go test ./...` (1 file)",
          len(test_leaks) == 1, f"{len(test_leaks)} test file(s): {[os.path.basename(x) for x in test_leaks]}", expect)
    probe(report, "V2", "V2-106 raw-string path keeps its doubled separators",
          _separator_forms()["dns"] == 2,
          "dns_manager: raw string -> 2 real backslashes in the path", expect)
    # The card (rev/4_V2.md §3) cites netsh.go's interpreted string as the
    # CORRECT contrast - single separator is what the registry wants - so
    # "netsh == 1" is not itself the defect. The defect shape is the two files
    # disagreeing; after the fix both compile to one real separator.
    probe(report, "V2", "V2-106 netsh.go and the raw string disagree on separators",
          _separator_forms()["dns"] != _separator_forms()["netsh"],
          f"separator counts differ: dns_manager={_separator_forms()['dns']} netsh={_separator_forms()['netsh']}", expect)
    P("V2-107 signal.Notify inside the library Create()", f"{CORE}/internal/boxmain/cmd_run.go",
      r"signal\.Notify\(osSignals, os\.Interrupt, syscall\.SIGTERM, syscall\.SIGHUP\)", 1)
    P("V2-108 Restart waits only 500 ms", f"{PC}/src/sys/Process.cpp",
      r"waitForFinished\(500\)", 1)
    probe(report, "V2", "V2-108 Restart clears `started` before Start(), so Qt refuses a live core",
          re.search(r"waitForFinished\(500\);\s*\n\s*started = false;\s*\n\s*Start\(\);",
                    read(f"{PC}/src/sys/Process.cpp") or "") is not None,
          "started = false -> Start() -> QProcess::start on a running process", expect)
    # Rescoped after agent-3's question in the round-2 reply thread: the
    # `NetGuard::Release -> return` shape is the *design* terminal state (design
    # 3.5), not the defect. With no restart coming, nothing would ever release
    # the hold, and leaving it held would keep the machine offline until the
    # safety timer. The defect this probe should catch is the opposite one: the
    # branch leaving the guard held because nobody wrote the release.
    #
    # The old name described the release as the bug, which is why it read as
    # "fail-closed or redesign" to a reviewer. Named V2-108a so the `fixed` flip
    # does not swallow the two live V2-108 probes above.
    rate_branch = re.search(r'Core exits too frequently[\s\S]{0,600}?return;',
                            read(f"{PC}/src/sys/Process.cpp") or "")
    probe(report, "V2", "V2-108a the rate-limit branch leaves the guard held",
          rate_branch is not None and "NetGuard::Release" not in rate_branch.group(0),
          "too-frequent branch lifts the WFP hold before returning (design 3.5)", expect)
    P("V2-109 a fresh http.Transport per CDP call", f"{CORE}/internal/browsercdp/browsercdp.go",
      r"client := &http\.Client\{Transport: &http\.Transport\{Proxy: nil\}\}", 1)
    P("V2-110 Sprintf over a user-supplied argument", f"{CORE}/server.go",
      r"fmt\.Sprintf\(arg, extraConfPath\)", 1)
    P("V2-111 parentcheck exits fatally on a readlink race", f"{CORE}/parentcheck/parentcheck.go",
      r'log\.Fatalf\("parent check: cannot read parent executable', 1)
    P("V2-112 heap profile temp file leaks on error", f"{CORE}/main.go",
      r"os\.CreateTemp\(\"\", \"throne-core-heap-\*\.pprof\"\)", 1)
    P("V2-114 gate refuses an inbound without a fixed port, without naming it",
      f"{CORE}/internal/xray/gate.go", r"inbound without a fixed port cannot be gated", 1)
    P("V2-115 darwin display name slices on a possibly -1 index",
      f"{CORE}/internal/sys/set_dns_darwin.go", r'deviceSpan\[:strings\.Index\(deviceSpan, "\\n"\)\]', 1)

    # --- mobile (V2-201 … V2-219)
    P("V2-201 LAN accepts connections without a cap", f"{PC}/src/sync/LanSyncService.cpp",
      r"while \(server_ != nullptr && server_->hasPendingConnections\(\)\)", 1)
    probe(report, "V2", "V2-201 no connection limit constant exists",
          count(f"{PC}/include/sync/LanSyncService.h", r"MaxConnections|kMaxConns") == 0,
          "no kMaxConns in header", expect)
    P("V2-202 PC device id is random per launch", f"{PC}/src/sync/LanSyncService.cpp",
      r"selfId_ = QUuid::createUuid\(\)", 1)
    P("V2-202 spec promises a stable id", "DOCUMENTATION/LAN_SYNC.md",
      r"постоянный идентификатор устройства", 1)
    probe(report, "V2", "V2-203 serve() catches only IOException",
          _serve_catch(), "serve() has no catch (e: Exception)", expect)
    P("V2-204 mobile refuses a peer before asking when no code is set",
      f"{MOB}/sub/src/main/kotlin/app/phantom/sub/sync/LanSyncService.kt",
      r"if \(remoteCode\.isBlank\(\)\)", 1)
    P("V2-205 resolver timeout answers without cancelling the query",
      f"{MOB}/service/src/main/kotlin/app/phantom/service/LocalResolver.kt",
      r"if \(!done\.await\(TIMEOUT_SECONDS, TimeUnit\.SECONDS\)\) ctx\.errorCode\(RCODE_SERVFAIL\)", 1)
    probe(report, "V2", "V2-206 bridge secret chain collapses to the literal",
          'bridgeSecret: String = "phantom"' in (read(f"{MOB}/config/src/main/kotlin/app/phantom/config/gen/ConfigGenerator.kt") or "")
          and re.search(r"current = Session\(serverId, running\.autoModeId, next, generation\)",
                        read(f"{MOB}/service/src/main/kotlin/app/phantom/service/CoreController.kt") or "") is not None,
          "default \"phantom\" + Session(..., next, ...)", expect)
    P("V2-211 non-null assertion on the core stats payload",
      f"{MOB}/service/src/main/kotlin/app/phantom/service/PhantomVpnService.kt",
      r'stats\["up"\]!!\.jsonPrimitive\.long', 1)
    P("V2-212 broadcast list computed once, outside the loop",
      f"{MOB}/sub/src/main/kotlin/app/phantom/sub/sync/LanSyncService.kt",
      r"val targets = broadcastAddresses\(\)\n\s*while \(running\.value\)", 1)
    P("V2-214 ss:// without a port silently uses 8388",
      f"{MOB}/config/src/main/kotlin/app/phantom/config/parse/ShadowsocksParser.kt",
      r"parsed\.port \?: 8388", 1)
    probe(report, "V2", "V2-216 Redactor covers HTTP secrets and UUIDs only",
          count(f"{MOB}/service/src/main/kotlin/app/phantom/service/log/Redactor.kt",
                r"private_key|preshared|shortId|password") == 0
          and count(f"{MOB}/service/src/main/kotlin/app/phantom/service/log/Redactor.kt", r"Regex") == 5,
          "5 masks (cookie/auth/authSapisid/url/uuid), no protocol credential", expect)
    P("V2-217 rule-sets downloaded without integrity data",
      f"{MOB}/service/src/main/kotlin/app/phantom/service/ruleset/RuleSetManager.kt",
      r"sha256|SHA256|signature", 0)

    # --- PC (V2-301 … V2-319)
    P("V2-301 NetGuard gives up silently when engage() fails",
      f"{PC}/src/sys/windows/NetGuard.cpp", r"if \(!engage\(\)\) return;", 1)
    probe(report, "V2", "V2-301 the give-up is not reported to the caller",
          re.search(r"void Hold\(const QString &reason\) \{[\s\S]{0,200}?if \(!engage\(\)\) return;",
                    read(f"{PC}/src/sys/windows/NetGuard.cpp") or "") is not None
          and "bool Hold" not in (read(f"{PC}/include/sys/NetGuard.h") or ""),
          "Hold() returns void", expect)
    P("V2-302 Unreachable falls through to the error reject",
      f"{PC}/src/testing/pipeline/stages/ServiceCheckStage.cpp",
      r"if \(outcome\.verdict == Verdict::Unreachable\) \{[\s\S]{0,500}?result\.undecided\.insert\(profileID\);\n\s*\}\n\s*if \(outcome\.status >= 400\)", 1)
    P("V2-303 debug mode logs the whole core config", f"{CORE}/server.go",
      r'log\.Println\("Start:", \*in\.CoreConfig\)', 1)
    P("V2-304 PC DNS parser splits IPv6 on ':'", f"{PC}/src/configs/generate.cpp",
      r'auto spl = addr\.split\(":"\)', 1)
    P("V2-305 WARP endpoint split on the first colon", f"{PC}/src/configs/generate.cpp",
      r'SubStrBefore\(settings\.warp_ep, ":"\)', 1)
    P("V2-306 WireGuard Endpoint split on ':'", f"{PC}/src/configs/outbounds/wireguard.cpp",
      r"parts\.last\(\)\.trimmed\(\)\.toInt\(\)", 1)
    P("V2-307 update check indexes spl[1] unchecked", f"{PC}/src/ui/mainWindow/mainwindow_system.cpp",
      r"spl\[1\]", 4)
    P("V2-308 RPC casts dataLen to int", f"{PC}/src/api/RPC.cpp",
      r"static_cast<int>\(dataLen\)", 1)
    P("V2-309 JSON splitter ignores quotes", f"{PC}/src/configs/sub/GroupUpdater.cpp",
      r"int JsonEndIdx\(const QString &str, int begin\)", 1)
    P("V2-310 config built on the UI thread", f"{PC}/src/ui/mainWindow/mainwindow_profile_lifecycle.cpp",
      r"BuildSingBoxConfig", 2)
    P("V2-312 fullConfig branch commented out", f"{PC}/src/configs/sub/GroupUpdater.cpp",
      r"// if \(hasInbound && hasOutbound\) return SingBoxSubType::fullConfig;", 1)
    P("V2-315 crash classifier has no 'we killed it' flag", f"{PC}/src/sys/Process.cpp",
      r"const bool crashed = exitStatus == CrashExit \|\| exitCode != 0;", 1)
    P("V2-316 bucket expression truncates instead of flooring",
      f"{PC}/src/database/TrafficStatsRepo.cpp",
      r'"\(\(bucket_start \+ \(" \+ off \+ "\)\) / " \+ b', 1)
    P("V2-317 PC announce goes only to the limited broadcast address",
      f"{PC}/src/sync/LanSyncService.cpp", r"QHostAddress::Broadcast", 1)
    P("V2-318 build.ps1 pins NDK 30.0.14904198", f"{CORE}/mobile/phantomcore/build.ps1",
      r"30\.0\.14904198", 1)
    P("V2-318 docs promise r25c or newer", "DOCUMENTATION/BUILD_INSTRUCTIONS.md",
      r"r25c", 1)
    P("V2-319 dead second return", f"{CORE}/internal/boxdns/dns_manager_windows.go",
      r"return nil\n\t\treturn nil", 1)

    # --- V2-101 fix (leader, round 4): every exit must run the teardown
    # The card was "no graceful shutdown on the fatal exits". The probes below
    # describe the *defect*, so in `present` mode they flip (see FIXED_IN_TREE).
    # Residual `log.Fatal` calls are counted on purpose: the ipc/ and
    # parentcheck/ ones fire before anything is installed on the machine, so
    # they are outside the card rather than a hole left in it.
    process_files = [f"{CORE}/main.go", f"{CORE}/dispatch.go", f"{CORE}/server.go"]
    fatal_in_process = sum(count(rel, r"\blog\.Fatalln?f?\(") for rel in process_files)
    probe(report, "V2", "V2-101 a fatal path exits without running the teardown",
          fatal_in_process > 0, f"{fatal_in_process} log.Fatal in main/dispatch/server", expect)
    exits = count(f"{CORE}/shutdown.go", r"os\.Exit\(")
    exit_callers = count(f"{CORE}/shutdown.go", r"emergencyExit\(") - 1  # minus the definition
    probe(report, "V2", "V2-101 no emergency exit, and os.Exit is not confined to one helper",
          not (exits == 1 and count(f"{CORE}/shutdown.go", r"func emergencyExit\(") == 1),
          f"{exits} os.Exit, {exit_callers} emergencyExit call sites in shutdown.go", expect)
    probe(report, "V2", "V2-101 the fatal paths do not go through emergencyExit",
          count(f"{CORE}/dispatch.go", r"emergencyExit\(") == 0
          and count(f"{CORE}/main.go", r"emergencyExit\(") == 0,
          "0 emergencyExit in dispatch.go/main.go", expect)

    # Second half of the card: the teardown cannot run if the core is SIGKILLed,
    # so the child must die with us at the kernel level.
    probe(report, "V2", "V2-101 the extra process outlives a SIGKILLed core",
          count(f"{CORE}/internal/process/deathsig_linux.go", r"Pdeathsig") == 0,
          "PR_SET_PDEATHSIG -> SIGTERM on linux; darwin/freebsd still rely on the teardown", expect)

    # Exit codes are a contract with the GUI: Process.cpp:60 logs non-zero as
    # an error and zero as a clean stop, so "we could not start" reported as 0
    # turns a failed launch into a clean shutdown (raised in rev/2_REVIEW_V4.md §1).
    startup_zero = count(f"{CORE}/main.go", r"emergencyExit\(0, \"(THRONE_CORE_SOCKET not set|find parent|failed to connect to GUI socket)")
    probe(report, "V2", "V2-101 a failed start exits 0, so the GUI logs it as a clean stop",
          startup_zero > 0 or count(f"{CORE}/shutdown.go", r"exitCodeStartup") == 0,
          f"{startup_zero} startup failure(s) still exit 0; exitCodeStartup in shutdown.go: "
          f"{count(f'{CORE}/shutdown.go', r'exitCodeStartup')}", expect)

    # Signals: until now "every exit" meant every exit the core chose.
    probe(report, "V2", "V2-101 SIGTERM kills the core outside the teardown",
          count(f"{CORE}/shutdown.go", r"signal\.Notify") == 0
          or count(f"{CORE}/main.go", r"installSignalTeardown\(\)") == 0,
          "os/signal handler installed from RunCore", expect)
    # Count the call, not the word: "SIGTERM" also appears in three messages, so
    # swapping the signal for SIGKILL left this probe green (rev/2_REVIEW_final_ack.md N1).
    sigs = re.findall(r"Process\.Signal\(([^)]*)\)",
                      read(f"{CORE}/shutdown_signal_test.go") or "")
    probe(report, "V2", "V2-101 the signal handler is not covered by a test",
          not any("SIGTERM" in s for s in sigs),
          f"Process.Signal(...) in shutdown_test.go: {sigs or 'none'}", expect)

    # The teardown has to be the same one Stop runs, not a second copy: one
    # definition, reached from both the RPC and the exit.
    probe(report, "V2", "V2-101 Stop does not share a teardown with the exit path",
          count(f"{CORE}/server.go", r"teardownAllLocked\(\)") == 0
          and count(f"{CORE}/shutdown.go", r"func teardownAllLocked\(") == 0,
          "no shared teardownAllLocked", expect)
    # Parse the function, do not measure a character window: an earlier version
    # of this probe used {0,400} and silently changed meaning when a comment grew.
    sh_txt = read(f"{CORE}/shutdown.go") or ""
    ta = re.search(r"func teardownAll\(\) \{[\s\S]*?\n\}", sh_txt)
    ta_takes_locks = ta is not None and "retireMu.Lock()" in ta.group(0)
    exits_via_hook = "teardownOnExit()" in sh_txt
    probe(report, "V2", "V2-101 teardownAll is not reachable from emergencyExit",
          not (ta_takes_locks and exits_via_hook),
          f"teardownAll takes retireMu: {ta_takes_locks}; exit calls the hook: {exits_via_hook}", expect)
    # Lock order. Stop and teardownAll both take lifecycleMu before retireMu;
    # teardownAll additionally holds teardownMu outside both. A teardown path
    # that grabbed retireMu first would deadlock against a concurrent Stop.
    sh = read(f"{CORE}/shutdown.go") or ""
    order_ok = (sh.find("lifecycleMu.Lock()") < sh.find("cancelPendingRetires()")
                < sh.find("retireMu.Lock()")) if "lifecycleMu.Lock()" in sh else False
    probe(report, "V2", "V2-101 the exit path takes the locks in a different order than Stop",
          not order_ok, "teardownAll: teardownMu -> lifecycleMu -> retireMu" if order_ok
          else "lock order not visible in shutdown.go", expect)

    # The watchdog panics in its own goroutine: main()'s recover never sees it.
    wm = re.search(r"func watchMemory\(\) \{[\s\S]*?\n\}", read(f"{CORE}/main.go") or "")
    probe(report, "V2", "V2-101 a panic in the memory watchdog aborts without a teardown",
          wm is None or "recover()" not in wm.group(0), "watchMemory has no recover", expect)

    # A test that can only pass proves nothing: the receipt is a test that
    # observes the teardown from a child process, because emergencyExit never
    # returns to the caller.
    st = read(f"{CORE}/shutdown_test.go") or ""
    probe(report, "V2", "V2-101 nothing proves the exit runs the teardown",
          "SHUTDOWN_TEST_CHILD" not in st or "exec.Command" not in st,
          "shutdown_test.go re-executes itself to observe the exit", expect)
    probe(report, "V2", "V2-101 the deadline is not exercised",
          "emergencyTeardownTimeout" not in st, "a wedged teardown is covered", expect)

    # The stand has to work on a machine that is not this one: a hard-coded
    # tree makes "it built" a statement about somebody else's checkout
    # (rev/2_REVIEW_V4.md §3).
    # These two guard the harness itself, not the project: a stand that only
    # works in one checkout turns "it built" into a claim about somebody else's
    # tree (rev/2_REVIEW_V4.md §3). Phrased as the defect, so expect=fixed.
    fr = read("rev/toolchain/fix_replaces.py") or ""
    probe(report, "Q", "Q-H1 stand reads a hard-coded checkout path",
          'CORE = "/home/user/PHANTOM' in fr,
          "CORE from CORE= env or resolved from __file__", "fixed")
    # V2-118 (round 2, from Verity's addition to agent-1's L-1): a library that
    # calls log.Fatalf takes the retry policy away from its caller. The exit
    # code happened to match exitCodeStartup — os.Exit(1) vs the constant 1 —
    # which is exactly why it went unnoticed.
    ipc_src = code_only("".join(read(f"{CORE}/ipc/{name}") or ""
                                 for name in ("ipc_unix.go", "ipc_windows.go", "peer.go")))
    probe(report, "V2", "V2-118 ipc exits the process instead of returning an error",
          "log.Fatalf" in ipc_src or "os.Exit(" in ipc_src,
          f"ConnectIPC returns errors: {len(ipc_src.splitlines())} lines of code scanned")
    probe(report, "V2", "V2-118 the caller retries a socket that belongs to another process",
          "ipc.IsPeerMismatch(err)" not in code_only(read(f"{CORE}/main.go") or ""),
          "main.go stops retrying when the peer pid is not the parent's")

    # V2-119 (round 2, from agent-3's correction to L-1): closeMonitor is the one
    # log.Fatal that is reachable from the product *after* resources may already
    # be half-installed. It cannot call emergencyExit - boxmain cannot import
    # package main - so the policy travels as a hook the product installs.
    stuck_src = code_only(read(f"{CORE}/internal/boxmain/cmd_run.go") or "")
    # Only closeMonitor's own body: the default value of the hook legitimately
    # calls log.Fatal for the CLI product, and matching the whole file would
    # flag that default as the defect.
    mon = re.search(r"func closeMonitor\([^)]*\)\s*\{[\s\S]*?\n\}", stuck_src)
    mon_body = mon.group(0) if mon else ""
    probe(report, "V2", "V2-119 closeMonitor exits the process itself",
          "log.Fatal(" in mon_body,
          "closeMonitor calls the Fatalf hook; main points it at emergencyExit" if mon_body
          else "closeMonitor not found — probe is looking at nothing")
    probe(report, "V2", "V2-119 the product does not install the exit hook",
          "boxmain.Fatalf =" not in code_only(read(f"{CORE}/main.go") or ""),
          "RunCore points boxmain.Fatalf at emergencyExit before the first Create()")

    # V2-304/305/306 share one fix and one probe. The defect shape is "cut on the
    # first colon", which is what all three sites did; the fix is the helper in
    # global/HostPort.h plus three call sites that use it. One probe, because a
    # single site left behind is the same bug (rev/4_V7.md §9).
    hp = code_only(read("SOURCE_CODE/pc/include/global/HostPort.h") or "")
    gen_src = code_only(read(f"{PC}/src/configs/generate.cpp") or "")
    wg_src = code_only(read(f"{PC}/src/configs/outbounds/wireguard.cpp") or "")
    # Name the exact old shape per site. Matching the whole file for `SubStrBefore`
    # flagged legitimate uses (the user-agent version, for one), which is how this
    # probe first came out red on a fixed tree.
    naive = []
    if 'addr.split(":")' in gen_src:
        naive.append("DNS")
    if 'warp_ep.contains(":")' in gen_src:
        naive.append("WARP")
    if 'value.split(":")' in wg_src:
        naive.append("Endpoint")
    uses = gen_src.count("SplitHostPort(") >= 2 and "SplitHostPort(" in wg_src
    disp = code_only(read(f"{CORE}/dispatch.go") or "")
    frame_src = disp[disp.find("func writeFrame"):] if "func writeFrame" in disp else ""
    one_write = ("func writeFrame" in disp and "conn.Write(header[:])" not in disp
                 and "frame := make([]byte, 9+len(data))" in disp
                 and "conn.Write(frame)" in frame_src)
    dropped = "conn.Close()" in disp and "io.ErrShortWrite" in disp
    tested = read(f"{CORE}/dispatch_frame_test.go") is not None
    gate = code_only(read(f"{CORE}/internal/xray/gate.go") or "")
    take = gate[gate.find("func (g *Gate) takeIdle"):] if "func (g *Gate) takeIdle" in gate else ""
    take = take[:take.find("\n}")] if take else ""
    lock_first = take.find("g.mu.Lock()") < take.find("g.active.Load()") if "g.mu.Lock()" in take and "g.active.Load()" in take else False
    tested = read(f"{CORE}/internal/xray/gate_idle_test.go") is not None
    # V2-309. The old splitter counted every brace; the fix has to know it is inside a
    # string, and the dead second counter must not be left behind for the bug to return.
    scan = code_only(read(f"{PC}/include/configs/sub/JsonScan.h") or "")
    aware = ("inString" in scan and "escaped" in scan and "ObjectEnd" in scan)
    adapter = code_only(read(f"{PC}/src/configs/sub/GroupUpdater.cpp") or "")
    wired = "JsonScan::SplitTopLevel" in adapter and "JsonEndIdx" not in adapter
    tested = read(f"{PC}/tests/JsonScanTest.cpp") is not None
    # V2-319 (info). go vet on GOOS=windows flagged the second `return nil` as
    # unreachable; the log line printed the nil error as if it were the reason.
    dnsmgr = code_only(read(f"{CORE}/internal/boxdns/dns_manager_windows.go") or "")
    dead = "return nil\n\t\treturn nil" in dnsmgr
    quiet = '"parent exited: %v %v"' not in (code_only(read(f"{CORE}/main.go") or ""))
    probe(report, "V2", "V2-319 unreachable return and a parent-exit line printing <nil>",
          not (quiet and not dead),
          f"no doubled return: {not dead}, exit line no longer prints the nil error: {quiet}")

    probe(report, "V2", "V2-309 a brace inside a JSON string ends the object early",
          not (aware and wired and tested),
          f"string-aware scan: {aware}, Disect wired to it: {wired}, test present: {tested}")

    # V2-316. The old fragment divided straight away; a floor needs the remainder
    # normalised into [0, b) first, which is what the modulo pair is for.
    bucket = code_only(read(f"{PC}/include/database/BucketExpr.h") or "")
    floors = ("% " in bucket and "BucketExpr" in bucket
              and "((bucket_start + (" not in bucket.replace(" ", ""))
    no_old = '"/ " + b' not in bucket.split("rem")[0].split("return")[-1] if "return" in bucket else True
    used = (code_only(read(f"{PC}/src/database/TrafficStatsRepo.cpp") or "").count("BucketExpr(") >= 2)
    tested = read(f"{PC}/tests/TrafficStatsBucketTest.cpp") is not None
    probe(report, "V2", "V2-316 bucket boundary truncates instead of flooring (pre-1970 rows)",
          not (floors and used and tested),
          f"floor expression: {floors}, both call sites: {used}, sqlite test: {tested}")

    probe(report, "V2", "V2-104 idle instance taken out from under a live connection",
          not (lock_first and tested),
          f"lock precedes the counters: {lock_first}, test present: {tested}")

    probe(report, "V2", "V2-102 response frame is written in two writes, the second unchecked",
          not (one_write and dropped and tested),
          f"single-write frame: {one_write}, torn frame drops the conn: {dropped}, test present: {tested}")

    probe(report, "V2", "V2-304 host/port is cut on the first colon (IPv6 loses its groups)",
          not hp or not uses or bool(naive),
          f"helper: {bool(hp)}, three call sites use it: {uses}, still naive: {naive or 'none'}")

    # Q-02/Q-03 (rev/4_V2.md §7.5.1) were read off "couldn't find remote ref <12 hex>", which is
    # what git says for an abbreviated sha, not for a deleted revision. A probe cannot reach the
    # network, so what is pinned here is the property that made the reading wrong: every pin the
    # stand fetches must first be widened to 40 chars through the API.
    stand = code_only(read("tools/verify/go/github_only_build.sh") or "")
    stand_ok = ("gh api" in stand and "--jq .sha" in stand
                and "slug=googleapis/go-genproto" in stand
                and '${#full} -eq 40' in stand)
    probe(report, "Q", "Q-02/Q-03 the pins are read as full 40-char shas, not as refs",
          stand_ok,
          f"api widening present in tools/verify/go/github_only_build.sh: {stand_ok}")

    # The stand used to invent an empty module for anything it could not find (`auto_stub`),
    # which turns "the stand is blind" into "the product is broken" — the exact failure mode
    # §6.1 warns about. It must fetch at the pinned version, and say STUB loudly when it cannot.
    fetches = ("fetch_missing" in stand and "resolve_deps" in stand
               and "the build is no longer honest" in stand)
    probe(report, "Q", "Q-H3 the stand fetches deps instead of inventing empty modules",
          fetches,
          f"fetch-first resolution present in tools/verify/go/github_only_build.sh: {fetches}")

    probe(report, "Q", "Q-H2 stand replaces a module nothing clones",
          "qpack" not in (read("rev/toolchain/fetch_go_deps.sh") or ""),
          "fetch_go_deps.sh clones qpack, which build_core_main.sh replaces", "fixed")

    # --- docs / build (V2-401 … V2-404)
    probe(report, "V2", "V2-401 VERIFICATION cites test files nobody executes",
          _unexecuted_tests(), "Kotlin/Go test suites are in the doc, not in the gate", expect)
    P("V2-402 docs build a target that does not exist", "DOCUMENTATION/BUILD_INSTRUCTIONS.md",
      r"ninja PHANTOM", 1)
    probe(report, "V2", "V2-402 CMake declares the target as Throne",
          "qt_add_executable(Throne" in (read(f"{PC}/CMakeLists.txt") or ""),
          "qt_add_executable(Throne ...)", expect)
    probe(report, "V2", "V2-403 the updater binary is not shipped",
          not (ROOT / "PC_CLEAN_BUILD" / "updater.exe").exists()
          and not (ROOT / "PC_CLEAN_BUILD" / "updater").exists(),
          "no updater in PC_CLEAN_BUILD", expect)
    P("V2-404 README says Go 1.22 while go.mod says 1.26", "README.md", r"Go 1\.22", 3)

    # --- V2-301 fix 2 (round 4): a refusal must not be masked by the rate limit
    # rev/2_REVIEW_V3.md L: the guard check sat after the rate limit, so the
    # "too frequently" message won and the security message was lost.
    proc = read(f"{PC}/src/sys/Process.cpp") or ""
    guard_pos = proc.find("if (!guard_held)")
    rate_pos = proc.find("Core exits too frequently")
    probe(report, "V2", "V2-301 a refused guard is masked by the 'core exits too frequently' branch",
          not (0 <= guard_pos < rate_pos),
          f"guard check at {guard_pos}, rate-limit message at {rate_pos}", expect)

    # Agent 2's hygiene note: neither early return used to clear the pending-start
    # flag. No reachable outcome was found, so this is hygiene, but it is cheap.
    armed = count(f"{PC}/src/sys/Process.cpp", r"start_profile_when_core_is_up = -1;")
    probe(report, "V2", "V2-301-2 both early returns leave start_profile_when_core_is_up armed",
          armed < 2, f"{armed} of 2 early returns clear it (rev/2_OPINION_V4.md)", expect)

    # N4 from rev/2_REVIEW_V5.md: the positional probe above answers "which
    # string comes first", not "is the restart suppressed". Verity deleted the
    # return, kept the message, and it stayed green - i.e. it missed exactly the
    # defect the card is about.
    #
    # Parsing the block, not measuring a window: the first `}` closes the refusal,
    # so a return inside it is the whole question. (His suggested regex assumed
    # the assignment follows the block immediately; in this file the rate-limit
    # branch sits between them, and the comment below the guard contains the same
    # identifier, so an adjacency regex would match the wrong thing.)
    gb = re.search(r"if \(!guard_held\) \{([^}]*)\}", read(f"{PC}/src/sys/Process.cpp") or "")
    refusal_returns = gb is not None and "return;" in gb.group(1)
    probe(report, "V2", "V2-301 a refused guard falls through to the restart",
          not refusal_returns,
          f"the refusal block returns before falling through: {refusal_returns}", expect)

    # --- V2-301 fix (leader, round 3): the guard must be able to refuse
    ng_h = read(f"{PC}/include/sys/NetGuard.h") or ""
    probe(report, "V2", "V2-301 Hold still returns void (caller cannot see a refusal)",
          "void Hold(const QString &reason);" in ng_h,
          "header signature", expect)
    probe(report, "V2", "V2-301 core-exit path restarts without checking the hold",
          re.search(r'started_id >= 0\) NetGuard::Hold\("core exited"\);',
                    read(f"{PC}/src/sys/Process.cpp") or "") is not None,
          "unguarded restart in stateChanged(NotRunning)", expect)
    # Phrased as the defect: *no* fail-closed branch after a refused hold.
    probe(report, "V2", "V2-301 no fail-closed branch after a refused hold",
          "automatic restart refused" not in (read(f"{PC}/src/sys/Process.cpp") or ""),
          "setTimeout(Restart) runs whatever the guard returned", expect)

    # --- round 2: re-graded cards and the absorbed A5-N11
    red = read(f"{MOB}/service/src/main/kotlin/app/phantom/service/log/Redactor.kt") or ""
    probe(report, "V2", "V2-216 Redactor has no rule for key/URI-password secrets",
          "PRIVATE KEY" not in red and "trojan" not in red.lower() and "vmess" not in red.lower(),
          f"redactor rules: {'cookie, auth, url, uuid' if red else 'file missing'}", expect)
    probe(report, "V2", "V2-216 Redactor is applied on every logged line",
          count(f"{MOB}/service/src/main/kotlin/app/phantom/service/AarCoreApi.kt",
                r"Redactor\.redact") >= 3,
          "AarCoreApi redacts on log/error paths", expect)
    rsm = read(f"{MOB}/service/src/main/kotlin/app/phantom/service/ruleset/RuleSetManager.kt") or ""
    probe(report, "V2", "V2-217 rule-sets are fetched without any integrity check",
          bool(rsm) and not re.search(r"(?i)sha256|signature|integrity|expectHash", rsm),
          "no sha256/signature/integrity in RuleSetManager", expect)
    probe(report, "V2", "V2-217 no https-only guard on the rule-set URL",
          bool(rsm) and not re.search(r"(?i)https", rsm),
          "no scheme check in RuleSetManager", expect)
    probe(report, "V2", "V-M08 mobile DNS split uses lastIndexOf(':') (IPv6 breaks)",
          re.search(r"val colon = rest\.lastIndexOf\(':'\)", read(
              f"{MOB}/config/src/main/kotlin/app/phantom/config/gen/Dns.kt") or "") is not None,
          "lastIndexOf(':') treats the last hextet as a port", expect)
    # V-P04: the poller path cannot crash the UI — buildHtml takes the mutex and
    # the widget write is marshalled. `expect` is inverted on purpose: the
    # *absence* of a direct setHtml is what makes the H rating wrong.
    mv = read(f"{PC}/src/ui/mainWindow/mainwindow_view.cpp") or ""
    dg = read(f"{PC}/src/ui/utils/DataViewHtmlGenerator.cpp") or ""
    probe(report, "V2", "V-P04 -> M: buildHtml is mutexed and setHtml is marshalled",
          "QMutexLocker lk(&mu_)" in dg
          and re.search(r"runOnUiThread\(\[=, this\] \{\s*ui->data_view->setHtml\(html\);", mv) is not None,
          "QMutexLocker in buildHtml + runOnUiThread for setHtml", expect)
    lsp = read(f"{PC}/src/sync/LanSyncProtocol.cpp") or ""
    probe(report, "V2", "V2-220 pairing code comes from mt19937(random_device()), not a CSPRNG",
          "std::mt19937 generator(entropy())" in lsp,
          "32-bit seed, no CSPRNG -> deterministic on MinGW builds", expect)
    probe(report, "V2", "V-L06 IsAuthorized skips the code while the window is open",
          re.search(r"if \(pairingWindowOpen\) return true;", lsp) is not None,
          "pairing window short-circuits the code check", expect)
    probe(report, "V2", "V-L06 IsAuthorized is not out-of-bounds (size check first)",
          re.search(r"expectedCode\.size\(\) != providedCode\.size\(\)\) return false;",
                    lsp) is not None,
          "size equality precedes the loop", expect)


def _walk(rel: str, suffix: str) -> list[str]:
    base = ROOT / rel
    if not base.is_dir():
        if rel not in ABSENT_OK:
            _MISSING.append(rel + "/")
        return []
    out = []
    for dirpath, _dirnames, filenames in os.walk(base):
        if "third_party" in dirpath or "3rdparty" in dirpath:
            continue
        for name in filenames:
            if name.endswith(suffix):
                out.append(os.path.relpath(os.path.join(dirpath, name), ROOT))
    return sorted(out)


def _separator_forms() -> dict:
    """V2-106: same source shape, different result, because one is a raw string.

    In `dns_manager_windows.go` the key path sits in backticks, so the two
    backslashes written there are two real backslashes. In `netsh.go` the same
    two characters sit in a quoted string, so Go collapses them to one.
    """
    def backslashes(rel: str) -> int:
        for line in (read(rel) or "").splitlines():
            if "CurrentControlSet" not in line:
                continue
            m = re.match(r".*?SYSTEM(\\+)", line)
            return len(m.group(1)) if m else -1
        return -1

    dns_src = read(f"{CORE}/internal/boxdns/dns_manager_windows.go") or ""
    netsh_src = read(f"{CORE}/internal/boxdns/winipcfg/netsh.go") or ""
    dns_n = backslashes(f"{CORE}/internal/boxdns/dns_manager_windows.go")
    netsh_n = backslashes(f"{CORE}/internal/boxdns/winipcfg/netsh.go")
    raw = "`SYSTEM" in dns_src            # raw string: no escaping
    quoted = '"SYSTEM' in netsh_src        # interpreted string: escaping applies
    return {
        "dns": dns_n if raw else -1,       # how many survive into the path
        "netsh": netsh_n // 2 if quoted and netsh_n > 0 else -1,
    }


def _serve_catch() -> bool:
    """V2-203: inside serve(), the only handler is IOException."""
    text = read(f"{MOB}/sub/src/main/kotlin/app/phantom/sub/sync/LanSyncService.kt") or ""
    start = text.find("private suspend fun serve(socket: Socket)")
    if start < 0:
        return False
    end = text.find("private fun readRequest", start)
    body = text[start:end if end > 0 else len(text)]
    return ("catch (e: IOException)" in body) and ("catch (e: Exception)" not in body)


def _unexecuted_tests() -> bool:
    """V2-401: the acceptance doc points at test files, the gate runs none of them."""
    doc = read("DOCUMENTATION/VERIFICATION.md") or ""
    gate = read("tools/verify/run_all.py") or ""
    cited = any(name in doc for name in
                ("ConfigGeneratorTest.kt", "server_swap_test.go", "SpeedFloorPlanTest.cpp"))
    runs_kotlin = "gradlew" in gate or "gradlew" in gate
    runs_core_go = re.search(r"go test[^\n]*SOURCE_CODE", gate) is not None
    return cited and not runs_kotlin and not runs_core_go


def _windows_leaks() -> list[str]:
    """Go files that import x/sys/windows but are not restricted to Windows."""
    out = []
    for rel in _walk(CORE, ".go"):
        text = read(rel) or ""
        if "golang.org/x/sys/windows" not in text:
            continue
        name = os.path.basename(rel)
        if name.endswith("_windows.go"):
            continue  # the suffix is the constraint
        m = re.search(r"//go:build (.+)", text)
        if m and re.search(r"\bwindows\b", m.group(1)):
            continue
        out.append(rel)
    return out



def check_quarantine(report: Report, verbose: bool) -> None:
    """Q-01…Q-04: found by building, not by reading (rev/4_V4.md).

    These live outside the frozen 58-card registry (rule R-1) and are listed in
    `rev/4_V2.md` §7.5. Each probe fails as soon as the defect is fixed, which
    makes it an acceptance test for the fix.
    """
    gen = ROOT / CORE / "gen"
    generated = sorted(p.name for p in gen.glob("*.go")) if gen.is_dir() else []
    # The defect is "the package is not complete": either the .proto is gone or
    # nothing was generated from it. Testing only `not generated` let the probe
    # stay green with libcore.proto deleted, because FIXED_IN_TREE flips the
    # expectation to "the defect is absent" - and a missing .proto does not make
    # the package more complete (rev/4_V7.md §8).
    has_proto = (gen / "libcore.proto").is_file()
    probe(report, "Q", "Q-01 `gen` package has no generated Go files (needs protoc)",
          not has_proto or not generated,
          f"libcore.proto: {'yes' if has_proto else 'MISSING'}, generated: {generated or 'none'}",
          "present")
    # A committed file is not enough: it has to be the whole binding, or the
    # build fails one symbol later. Count what the .proto declares.
    pb = read(f"{CORE}/gen/libcore.pb.go") or ""
    grpc = read(f"{CORE}/gen/libcore_grpc.pb.go") or ""
    # Through read(), not open(): the one direct call here made a missing
    # libcore.proto kill the script with FileNotFoundError before check_inputs
    # could report it, so the probe sat outside the gate that exists to catch
    # exactly this (rev/4_V7.md §8, Verity's L).
    rpcs = re.findall(r"^\s*rpc (\w+)\(", read(f"{CORE}/gen/libcore.proto") or "", re.M)
    covered = [r for r in rpcs if f"_{r}_FullMethodName" in grpc]
    probe(report, "Q", "Q-01 the committed bindings miss part of the service",
          not rpcs or len(covered) < len(rpcs),
          f"{len(covered)} of {len(rpcs)} rpc methods have a FullMethodName; "
          f"{pb.count('type ') } type declarations in libcore.pb.go", "fixed")

    swap = read(f"{CORE}/server_swap.go") or ""
    probe(report, "Q", "Q-02 imports github.com/xtls/xray-core/throne (absent from the public fork)",
          "github.com/xtls/xray-core/throne" in swap and "xthrone.NewResolver" in swap,
          "server_swap.go imports a package that only exists in the author's private fork", "present")

    mod = read(f"{CORE}/go.mod") or ""
    dead = {
        "github.com/throneproj/xray-core": "735fffaa66af",
        "github.com/sagernet/sing-tun": "d67734281390",
        "github.com/sagernet/gliderssh": "2194faca5648",
    }
    present = [f"{m}@{v[:12]}" for m, v in dead.items() if v in mod]
    probe(report, "Q", "Q-03 go.mod pins revisions that no longer exist upstream",
          len(present) >= 2, f"dead pins still in go.mod: {present}", "present")

    # --- Q-05…Q-10: found by compiling the desktop client (rev/4_V5.md) ----
    # A .ui form using the legacy class name "Line" is NOT a defect: uic maps it
    # onto QFrame itself. This probe pins that down so it is not re-reported.
    uis = _walk(PC, ".ui")
    line_users = [p for p in uis if 'class="Line"' in (read(p) or "")]
    probe(report, "Q", "Q-05-REFUTED `Line` in a form is a uic-supported QFrame alias",
          len(line_users) == 2 and not any("class Line" in (read(f) or "")
                                           for f in _walk(PC, ".h")),
          "uic maps Line->QFrame (customwidgetsinfo.cpp:166); the forms are fine", "present")

    thr = read(f"{PC}/include/ui/mainWindow/TestRunner.h") or ""
    trc = read(f"{PC}/src/ui/mainWindow/TestRunner.cpp") or ""
    definitions = re.findall(r"void TestRunner::runUrlTests\((.{0,400}?)\)\s*\{", trc, re.S)
    probe(report, "Q", "Q-05 runUrlTests: definition is one parameter short",
          "bool allowAutoClear = true);" in thr and len(definitions) == 1
          and "allowAutoClear" not in definitions[0],
          f"header declares allowAutoClear; definition takes {len(definitions)} form(s)", "present")

    mwh = read(f"{PC}/include/ui/mainwindow.h") or ""
    mwp = read(f"{PC}/src/ui/mainWindow/mainwindow_pipeline.cpp") or ""
    body = re.search(r"bool MainWindow::pipeline_request_stop\(\) \{([\s\S]{0,400}?)\n\}", mwp)
    probe(report, "Q", "Q-06 static pipeline_request_stop touches the non-static testRunner",
          "static bool pipeline_request_stop();" in mwh and body is not None
          and "testRunner" in body.group(1),
          "declared static, body dereferences a member", "present")

    ec = read(f"{PC}/src/ui/profile/edit_chain.cpp") or ""
    probe(report, "Q", 'Q-07 `"Nothing in "%1"` - %1 escaped the string literal',
          re.search(r'tr\("Nothing in "%1"', ec) is not None,
          "string literal % int: will not compile and the text lost its placeholder", "present")

    chain = read(f"{PC}/src/ui/mainWindow/mainwindow_chain.cpp") or ""
    iface = read(f"{PC}/include/ui/mainwindow_interface.h") or ""
    probe(report, "Q", "Q-08 chain.cpp takes the interface header and loses testRunner",
          "mainwindow_interface.h" in chain and "MW_INTERFACE" in iface and "testRunner" in chain,
          "MW_INTERFACE hides mainwindow.h's private section, chain.cpp needs it", "present")

    proto = read(f"{CORE}/gen/libcore.proto") or ""
    urlresp = re.search(r"message URLTestResp \{([^}]*)\}", proto)
    # `Test` returns TestResp{repeated URLTestResp}; `cancelled` exists only on
    # SpeedTestResult, so the same expression is legal in the speed-test path.
    once = re.search(r"bool TestRunner::probeTargetOnce\([\s\S]*?\n\}", trc)
    once_body = once.group(0) if once else ""
    probe(report, "Q", "Q-10 probeTargetOnce reads `cancelled` off a URLTestResp",
          "res.cancelled.value()" in once_body and urlresp is not None
          and "cancelled" not in urlresp.group(1)
          and "optional bool cancelled" in proto,
          "URLTestResp has "
          + (str(len(re.findall(r"optional ", urlresp.group(1)))) if urlresp else "?")
          + " fields, none of them `cancelled`", "present")

    srscall = [f for f in _walk(PC, ".cpp") if "#include <srslist.h>" in (read(f) or "")]
    probe(report, "Q", "Q-09 srslist.h is included but absent from the repository",
          len(srscall) == 3 and not any(Path(f).name.startswith("srslist")
                                        for f in _walk(PC, ".h") + _walk(PC, ".hpp")),
          f"{len(srscall)} translation units include it; fetched from an unpinned URL", "present")

    wt = read(f"{CORE}/internal/boxdns/winipcfg/winipcfg_test.go") or ""
    wraps = len(re.findall(r"%w", wt))
    bad_w = len(re.findall(r"(?:t\.)?Errorf\([^\n]*%w", wt))
    probe(report, "Q", "Q-04 `%w` in testing.Errorf prints %!w(...) instead of an error",
          bad_w >= 10, f"{bad_w} Errorf calls with %w (of {wraps} %w in the file)", "present")


# --------------------------------------------------------------------------
# main


def check_inputs(report: Report) -> None:
    """The gate must see every input it was written against (M-1).

    Runs last, after every probe has had its say, so the list is complete even
    when a group is skipped by `--only`.
    """
    missing = sorted(set(_MISSING))
    report.add(
        "G",
        "every input the gate reads exists",
        not missing,
        "all inputs present" if not missing
        else f"{len(missing)} missing, e.g. {missing[:4]} — probes below may be passing on nothing",
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--expect", choices=["present", "fixed"], default="present")
    parser.add_argument("--only", choices=["R", "V2", "Q"], default=None)
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args()

    report = Report()
    _MISSING.clear()
    if args.only in (None, "R"):
        check_refutations(report, args.verbose)
    if args.only in (None, "Q"):
        check_quarantine(report, args.verbose)
    if args.only in (None, "V2"):
        check_findings(report, args.verbose, args.expect)
        for ident, why in NEEDS_RUNTIME.items():
            report.add("V2", f"{ident} needs runtime", False, why, skipped=True)

    check_inputs(report)

    width = max(len(r.name) for r in report.results) + 2
    current = None
    for result in report.results:
        if result.group != current:
            current = result.group
            print(f"\n[{current}]")
        mark = "SKIP" if result.skipped else ("ok  " if result.ok else "FAIL")
        print(f"  {mark} {result.name.ljust(width)} {result.detail}")

    failed = report.failed()
    print(
        f"\n{len(report.results) - len(failed) - len(report.skipped())} passed, "
        f"{len(failed)} failed, {len(report.skipped())} skipped "
        f"(expect={args.expect})"
    )
    if FIXED_IN_TREE:
        print("fixed in tree: " + ", ".join(sorted(FIXED_IN_TREE)))
    if failed:
        print("\nFAIL means the consensus document and the code disagree. "
              "Re-open the matching V2-* card or the matching R objection; do not edit the probe first.")
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main())
