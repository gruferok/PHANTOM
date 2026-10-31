#!/usr/bin/env python3
"""Machine checks for the PHANTOM repository and its fix plan.

Nothing here asks a human to look at anything. Every check is a command whose
exit status is the answer, so the same script serves three purposes:

  * keep FIX_PLAN_2026-10-25 internally consistent (group A);
  * prove that each defect the plan describes is still in the code (group B,
    default mode) — or that it is gone (`--expect=fixed`);
  * run the checks that need real toolchains (group C), skipping only when the
    tool is genuinely absent from the machine.

Usage:
    python3 tools/verify/run_all.py                  # plan + baseline defects
    python3 tools/verify/run_all.py --expect=fixed   # after the fixes land
    python3 tools/verify/run_all.py --only=A         # one group (A, B, C)
    python3 tools/verify/run_all.py --verbose

Exit code is 0 only when every selected check has the expected outcome.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PLAN = ROOT / "FIX_PLAN_2026-10-25"
VERIFICATION = ROOT / "REVIEW_VERIFICATION_2026-10-25"
GO_DIR = ROOT / "tools" / "verify" / "go"

# Files the plan proposes to create. A `файл:строка` reference to one of these
# is not an error: there is nothing yet to point at.
PLANNED = {
    "LinkInteropTest.cpp", "LinkInteropTest.kt", "TlsParseTest.cpp", "TlsParseTest.kt",
    "LanSyncAttempts.h", "LanSyncAttempts.cpp", "LanSyncAttemptsTest.cpp",
    "LanSyncServiceTest.kt", "lan_pc_fuzz.cpp", "DatabaseTransactionTest.cpp",
    "WorkerPoolTest.cpp", "UiThreadGuardTest.cpp", "GeoAssetValidateTest.cpp",
    "DataDirTest.cpp", "RulesTest.kt", "XrayBridgeTest.kt", "DnsTest.kt",
    "server_test.go", "dispatch_test.go", "test_utils_test.go", "common_test.go",
    "LINK_FORMATS.md", "lan_pc_fuzz.go", "DatabaseConcurrencyTest.cpp",
    "BundleApplyResult.kt", "BundleApplyResult.h",
    "Makefile", "version.properties", "libcore.pb.go", "libcore_grpc.pb.go",
    "bundle-v1.json", "phantomcore-build.txt", "tools.go",
}

# Waves whose table row legitimately includes budget that is not a card:
# W0 pays for the CI jobs, W2 for the shared link corpus (D1).
WAVE_EXTRAS = {"W0": 1.5, "W2": 2.0}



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

    def add(self, *args, **kwargs):
        self.results.append(Result(*args, **kwargs))

    def failed(self) -> list[Result]:
        return [r for r in self.results if not r.ok and not r.skipped]

    def skipped(self) -> list[Result]:
        return [r for r in self.results if r.skipped]


# --------------------------------------------------------------------------
# helpers


def run(cmd: list[str], cwd: Path | None = None) -> tuple[int, str]:
    proc = subprocess.run(
        cmd, cwd=str(cwd or ROOT), capture_output=True, text=True, timeout=900
    )
    return proc.returncode, (proc.stdout + proc.stderr).strip()


def has(tool: str) -> bool:
    return shutil.which(tool) is not None


def plan_files() -> list[Path]:
    return sorted(PLAN.glob("0*.md")) + [PLAN / "README.md"]


def file_index() -> dict[str, list[Path]]:
    index: dict[str, list[Path]] = {}
    for path in ROOT.rglob("*"):
        if not path.is_file():
            continue
        if ".git/" in str(path) or "/build/" in str(path):
            continue
        index.setdefault(path.name, []).append(path)
    return index


# --------------------------------------------------------------------------
# group A — plan consistency


REF = re.compile(
    r"`([A-Za-z0-9_./\-\u2026]+\.(?:cpp|h|hpp|kt|kts|go|md|py|cmake|json|proto|yml|ps1))"
    r"(?::(\d+(?:\s*[-,]\s*\d+)*))`"
)


def check_line_refs(report: Report, verbose: bool) -> None:
    index = file_index()
    total = 0
    bad: list[str] = []
    for plan in plan_files():
        for match in REF.finditer(plan.read_text()):
            name, lines = match.group(1), match.group(2)
            base = name.split("/")[-1]
            if lines is None:
                continue
            total += 1
            candidates = index.get(base, [])
            if not candidates:
                if base in PLANNED:
                    continue
                bad.append(f"{plan.name}: {match.group(0)} — no such file")
                continue
            parts = name.split("/")

            def suffix_score(candidate: Path) -> int:
                score = 0
                cand_parts = candidate.parts
                while (
                    score < min(len(parts), len(cand_parts))
                    and parts[-1 - score] == cand_parts[-1 - score]
                ):
                    score += 1
                return score

            chosen = max(candidates, key=suffix_score)
            length = len(chosen.read_text(errors="replace").splitlines())
            for number in re.findall(r"\d+", lines):
                if int(number) > length:
                    bad.append(f"{plan.name}: {match.group(0)} — {number} > {length}")
    report.add(
        "A",
        f"line refs ({total} with line numbers)",
        not bad,
        "; ".join(bad[:8]) if bad else "every reference is inside its file",
    )


def check_fences(report: Report, verbose: bool) -> None:
    bad = []
    for plan in plan_files():
        count = plan.read_text().count("\n```")
        if count % 2:
            bad.append(f"{plan.name}: {count} fences")
    report.add("A", "code fence parity", not bad, "; ".join(bad) or "all even")


def cards() -> list[tuple[str, str, str, str]]:
    """(file, id, wave, estimate) for every card; estimate is '' for stubs."""
    out = []
    for plan in plan_files():
        text = plan.read_text()
        for block in re.split(r"(?m)^## ", text)[1:]:
            head = block.splitlines()[:3]
            ident = re.match(r"((?:V-[XPLMBCD]|N)\d+)", block)
            if not ident:
                continue
            joined = "\n".join(head)
            wave = re.search(r"волна \*\*(W\d)\*\*", joined)
            estimate = re.search(r"оценка \*\*([SML])\*\*", joined)
            out.append(
                (
                    plan.name,
                    ident.group(1),
                    wave.group(1) if wave else "",
                    estimate.group(1) if estimate else "",
                )
            )
    return out


def check_estimates(report: Report, verbose: bool) -> None:
    scale = {"S": 0.5, "M": 1.5, "L": 4.0}
    per_wave: dict[str, float] = {}
    counted = 0
    for _file, _ident, wave, estimate in cards():
        if wave and estimate:
            per_wave[wave] = per_wave.get(wave, 0) + scale[estimate]
            counted += 1
    total = round(sum(per_wave.values()), 2)

    # The tables in README.md and 09-ORDER.md must agree with the cards.
    bad = []
    for doc in (ROOT / "FIX_PLAN_2026-10-25" / "README.md", PLAN / "09-ORDER.md"):
        text = doc.read_text()
        for wave, value in per_wave.items():
            row = re.search(rf"^\| {wave} \| ([\d,]+) \|", text, re.M)
            if not row:
                bad.append(f"{doc.name}: no row for {wave}")
                continue
            stated = float(row.group(1).replace(",", "."))
            expected = value + WAVE_EXTRAS.get(wave, 0.0)
            if abs(stated - expected) > 0.001:
                bad.append(f"{doc.name}: {wave} says {stated}, cards+extras = {expected}")
        stated_total = re.search(r"^\| \*\*Итого\*\* \| \*\*([\d,]+)\*\*", text, re.M)
        if stated_total:
            # total = cards + 2 (the shared link corpus, D1) + 1.5 (CI)
            expected = total + 3.5
            if abs(float(stated_total.group(1).replace(",", ".")) - expected) > 0.001:
                bad.append(f"{doc.name}: total {stated_total.group(1)} != {expected}")
    report.add(
        "A",
        f"effort sums ({counted} cards, {total} days)",
        not bad,
        "; ".join(bad) or "README and 09-ORDER match the card headers",
    )


def confirmed_ids() -> set[str]:
    text = (VERIFICATION / "01-CONFIRMED.md").read_text()
    return set(re.findall(r"\b((?:V-[XPLMBCD]|N)\d+)\b", text))


def check_coverage(report: Report, verbose: bool) -> None:
    plan_ids = {ident for _f, ident, _w, _e in cards()}
    report_ids = confirmed_ids()
    missing = sorted(report_ids - plan_ids)
    # N1..N5 are the plan's own additions and V-P15 the deliberate duplicate
    # kept for parity with the report, so neither can be "not in the report".
    extra = [e for e in sorted(plan_ids - report_ids) if not e.startswith("N") and e != "V-P15"]
    ok = not missing and not extra
    report.add(
        "A",
        f"card coverage ({len(plan_ids)} cards vs {len(report_ids)} report IDs)",
        ok,
        "" if ok else f"missing from plan: {missing}; not in report: {extra}",
    )


def check_doc_paths(report: Report, verbose: bool) -> None:
    bad = []
    pattern = re.compile(r"`((?:DOCUMENTATION|KNOWLEDGE_AND_MEMORY|SOURCE_CODE|docs)/[A-Za-z0-9_./\-]+)`")
    for plan in plan_files():
        for match in pattern.finditer(plan.read_text()):
            if "..." in match.group(1):
                continue  # abbreviated path in prose, not a file reference
            path = ROOT / match.group(1)
            if path.exists():
                continue
            if match.group(1).split("/")[-1] in PLANNED:
                continue
            bad.append(f"{plan.name}: {match.group(1)}")
    report.add("A", "documented paths exist", not bad, "; ".join(sorted(set(bad))[:8]) or "all present")


def check_no_customer_verification(report: Report, verbose: bool) -> None:
    """The plan must not delegate acceptance to a human.

    The rule the project now follows: anything a machine can check is checked by
    a machine. Manual steps are allowed only where a device or a human decision is
    genuinely involved, and then they are phrased as a product decision, not as a
    test the customer runs.
    """
    forbidden = [
        (re.compile(r"Ручная приёмка"), "table column 'Ручная приёмка'"),
        (re.compile(r"ручн(ая|ый|ой|ого) (проверк|прогон|сценари)"), "manual test run"),
        (re.compile(r"заказчик", re.I), "customer-run verification"),
        (re.compile(r"проверьте вручную", re.I), "'check by hand'"),
        (re.compile(r"что проверить руками", re.I), "'checklist of hand checks'"),
    ]
    bad = []
    # The rule covers the project, not only the plan: no manual checklists.
    for leftover in ("DOCUMENTATION/MANUAL_TEST_CHECKS_PC.md",
                     "DOCUMENTATION/MANUAL_TEST_CHECKS_MOBILE.md"):
        if (ROOT / leftover).exists():
            bad.append(f"{leftover}: manual checklist file still exists")
    targets = plan_files() + sorted((ROOT / "DOCUMENTATION").glob("*.md"))
    for doc in targets:
        text = doc.read_text()
        for pattern, label in forbidden:
            for match in pattern.finditer(text):
                line = text.count("\n", 0, match.start()) + 1
                bad.append(f"{doc.name}:{line}: {label}")
    report.add(
        "A",
        "no verification delegated to the customer",
        not bad,
        "; ".join(bad[:8]) or "no manual-acceptance rules left",
    )


# --------------------------------------------------------------------------
# group B — the defects, as markers in the code
#
# Each entry: (id, file, regex, semantic, expected hits now). `expect='present'`
# means "the defect is still there" and is what `--expect=baseline` asserts;
# `--expect=fixed` asserts zero hits.

MARKERS = [
    ("V-P09", "SOURCE_CODE/pc/src/sys/linux/LinuxCap.cpp", r"system\(", "shell exec with root", 1),
    ("V-P09", "SOURCE_CODE/pc/src/sys/macos/MacOS.cpp", r"system\(", "shell exec with root", 1),
    ("V-P11", "SOURCE_CODE/pc/src/configs/zapret/ZapretManager.cpp", r"QHostInfo::fromName", "blocking DNS", 1),
    ("V-P12", "SOURCE_CODE/pc/src/configs/sub/clash.cpp", r"catch \(\.\.\.\) \{\s*i\.value = 0;", "number error -> 0", 1),
    ("V-P12", "SOURCE_CODE/pc/src/configs/common/Outbound.cpp", r"bool outbound::ParseFromClash[\s\S]{0,400}?return true;", "ParseFromClash always true", 1),
    ("V-P13", "SOURCE_CODE/pc/src/configs/common/utils.cpp", r"if \(list\.size\(\)%2 != 0\) \{\s*return \{\};", "headers dropped silently", 1),
    ("V-P14", "SOURCE_CODE/pc/src/database/Database.cpp", r"none of them reached the table", "insert error swallowed", 2),
    ("V-P10", "SOURCE_CODE/pc/src/configs/generate.cpp", r"QDir\(QDir::currentPath\(\)\)", "path from CWD", 1),
    ("V-L04", "SOURCE_CODE/pc/src/configs/import/BundleImporter.cpp", r"report\.activeRouteChanged = true;", "flag set", 1),
    ("V-L04", "SOURCE_CODE/pc/src/configs/import/BundleImporter.cpp", r"routeChosenByUser", "flag read (absent = defect)", 0),
    ("V-L08", "SOURCE_CODE/pc/src/sync/LanSyncService.cpp", r"QHostAddress::Broadcast", "single global broadcast", 1),
    ("V-D01", "SOURCE_CODE/core/server/gen/libcore.proto", r'option go_package = "\./;gen";', "placeholder import path", 1),
    ("V-D02", "SOURCE_CODE/mobile/.gitignore", r"app/libs/\*\.aar", "aar excluded from git", 1),
    ("V-D04", "SOURCE_CODE/pc/cmake/myproto.cmake", r"PROTO_HDRS core/server/gen/libcore\.proto", "wrong proto path", 1),
    ("N3", "SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/gen/ConfigGenerator.kt", r'bridgeSecret: String = "phantom"', "working default secret", 1),
    ("V-M12", "SOURCE_CODE/mobile/service/src/main/kotlin/app/phantom/service/CoreController.kt", r"UnsupportedServerException \(WireGuard\) lands here", "refusal surfaced to the user", 1),
    # N6/N7 — measured against real Qt 6.12, see tools/verify/qt/link_parse.py
    ("N6", "SOURCE_CODE/pc/src/configs/outbounds/wireguard.cpp", r'rawReserved\.split\("-"\)', "reserved split only by dash", 1),
    ("N6", "SOURCE_CODE/pc/src/configs/outbounds/wireguard.cpp", r"if \(val > 0\) reserved\.append\(val\);", "zero reserved byte dropped", 1),
    ("N7", "SOURCE_CODE/pc/src/configs/outbounds/wireguard.cpp", r'queryItemValue\("private_key"\)', "query read in PrettyDecoded", 1),
    # N8 — measured by actually building the core: with_ech breaks the compile, Go 1.27 breaks the link
    ("N8", "DOCUMENTATION/BUILD_INSTRUCTIONS.md", r"with_ech", "deprecated build tag in the documented command", 1),
    ("N8", "SOURCE_CODE/core/server/go.mod", r"(?m)^toolchain ", "toolchain pin (absent = defect)", 0),
]


# Cards already fixed in *this* tree.
#
# The two global modes describe a tree that is entirely unfixed (baseline) or
# entirely fixed (fixed). A tree in between — the normal state while fixes land
# one review at a time — is neither, and before this set existed the default run
# went red the moment the first fix was committed: `V-D01` is fixed in round 2
# while twenty other cards are not, so neither mode could be green (rev/4_V7.md
# §8, Verity's blocker). Entries here are expected to be gone in *both* modes,
# which keeps `--expect=fixed` meaningful for everything else.
#
# Same idea as FIXED_IN_TREE in rev/verify_v2.py; add an id in the same commit
# that lands its fix.
FIXED_IN_TREE: set[str] = {"V-D01"}


def check_markers(report: Report, verbose: bool, expect: str) -> None:
    for ident, rel, regex, what, baseline_hits in MARKERS:
        path = ROOT / rel
        if not path.exists():
            report.add("B", f"{ident} {what}", False, f"{rel} does not exist")
            continue
        hits = len(re.findall(regex, path.read_text(errors="replace")))
        if ident in FIXED_IN_TREE:
            # The fix has landed here, so the marker must be gone whichever mode
            # the caller runs (a marker of the "must not exist yet" shape flips
            # to "must be there").
            ok = hits >= 1 if baseline_hits == 0 else hits == 0
            detail = f"{hits} hit(s) in {rel} (fixed in tree, expects {'>=1' if baseline_hits == 0 else '0'})"
        elif expect == "baseline":
            ok = hits == baseline_hits
            detail = f"{hits} hit(s) in {rel} (baseline expects {baseline_hits})"
        elif baseline_hits == 0:
            # Marker of the shape "this must not exist yet": after the fix the
            # replacement is expected to be there, so zero hits is the failure.
            ok = hits >= 1
            detail = f"{hits} hit(s) in {rel} (fixed expects >= 1)"
        else:
            ok = hits == 0
            detail = f"{hits} hit(s) in {rel} (fixed expects 0)"
        report.add("B", f"{ident} {what}", ok, detail)


def check_generated_go(report: Report, verbose: bool, expect: str) -> None:
    """V-D01: is the generated package in the tree?

    In `baseline` mode the defect is its absence (`go build ./gen` fails, which
    is what round 4 measured). In `fixed` mode — and always, once V-D01 is in
    FIXED_IN_TREE — the expectation is the opposite: the files have to be there.
    The old docstring stated only the first half and so misdescribed what a
    green run means in the other mode (rev/4_V7.md §4.4, Verity's L).
    """
    gen = ROOT / "SOURCE_CODE" / "core" / "server" / "gen"
    go_files = sorted(p.name for p in gen.glob("*.go"))
    # "Some .go file exists" is not the same as "the package builds". With
    # libcore.pb.go deleted and doc.go left behind, bool(go_files) is still True
    # and this check stayed green on half a package — the same vacuity M-1 was
    # about, one layer up (rev/4_V7.md §4.4, Verity's L-1). Name both bindings.
    want = {"libcore.pb.go", "libcore_grpc.pb.go"}
    have = set(go_files)
    if "V-D01" in FIXED_IN_TREE:
        ok = want <= have
        detail = (f"bindings present: {sorted(want & have)}" if ok
                  else f"missing: {sorted(want - have)} (have {go_files})")
    elif expect == "baseline":
        ok = not go_files
        detail = "no generated .go files" if ok else f"generated files present: {go_files}"
    else:
        ok = bool(go_files)
        detail = f"generated files: {go_files}" if ok else "no generated .go files"
    report.add("B", "V-D01 generated gen package", ok, detail)


# --------------------------------------------------------------------------
# group C — real toolchains


def check_go(report: Report, verbose: bool) -> None:
    if not has(("go")):
        report.add("C", "go tests (tools/verify/go)", False, "go toolchain absent", skipped=True)
        return
    code, out = run(["go", "test", "./..."], cwd=GO_DIR)
    report.add("C", "go tests (tools/verify/go)", code == 0, out.splitlines()[-1] if out else "")
    if verbose and code:
        print(out)


def check_go_vet(report: Report, verbose: bool) -> None:
    if not has("go"):
        report.add("C", "go vet", False, "go toolchain absent", skipped=True)
        return
    code, out = run(["go", "vet", "./..."], cwd=GO_DIR)
    report.add("C", "go vet", code == 0, out or "clean")


def check_cmake(report: Report, verbose: bool) -> None:
    """V-D04: prove which relative proto path resolves, with real CMake."""
    if not has("cmake"):
        report.add("C", "cmake proto path arithmetic", False, "cmake absent", skipped=True)
        return
    tmp = Path("/tmp/phantom-verify-cmake")
    if tmp.exists():
        shutil.rmtree(tmp)
    (tmp / "pc").mkdir(parents=True)
    (tmp / "core" / "server" / "gen").mkdir(parents=True)
    real = ROOT / "SOURCE_CODE" / "core" / "server" / "gen" / "libcore.proto"
    (tmp / "core" / "server" / "gen" / "libcore.proto").symlink_to(real)
    (tmp / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.20)\nproject(p NONE)\nadd_subdirectory(pc)\n"
    )
    (tmp / "pc" / "CMakeLists.txt").write_text(
        'foreach(_rel IN ITEMS "core/server/gen/libcore.proto" "../core/server/gen/libcore.proto")\n'
        '  get_filename_component(_abs "${_rel}" ABSOLUTE)\n'
        '  if(EXISTS "${_abs}")\n'
        '    message(STATUS "FOUND ${_rel}")\n'
        "  else()\n"
        '    message(STATUS "MISSING ${_rel}")\n'
        "  endif()\n"
        "endforeach()\n"
    )
    code, out = run(["cmake", "-S", str(tmp), "-B", str(tmp / "b")])
    found = re.findall(r"FOUND (\S+)", out)
    ok = code == 0 and found == ["../core/server/gen/libcore.proto"]
    report.add(
        "C",
        "cmake proto path arithmetic",
        ok,
        f"resolves: {found}" if found else out.splitlines()[-1:] or "no output",
    )


def check_proto(report: Report, verbose: bool) -> None:
    """V-D01: what protoc-gen-go accepts and where it writes.

    The plugin is built from a pinned protobuf-go tag into /tmp once; if the
    network is unavailable the check is reported as skipped rather than failing,
    because the plugin is not part of this repository.
    """
    plugin = Path("/tmp/protoc-gen-go")
    try:
        import grpc_tools.protoc  # noqa: F401
    except Exception:
        report.add("C", "protoc / go_package layout", False, "grpcio-tools absent", skipped=True)
        return
    if not plugin.exists():
        if not has("go"):
            report.add("C", "protoc / go_package layout", False, "protoc-gen-go absent", skipped=True)
            return
        src = Path("/tmp/protobuf-go")
        if not src.exists():
            code, _ = run(
                ["git", "clone", "-q", "--depth", "1", "--branch", "v1.36.11",
                 "https://github.com/protocolbuffers/protobuf-go.git", str(src)]
            )
            if code != 0:
                report.add("C", "protoc / go_package layout", False, "cannot fetch protobuf-go", skipped=True)
                return
        env = dict(os.environ, GOFLAGS="-mod=mod", GOPROXY="off")
        proc = subprocess.run(
            ["go", "build", "-o", str(plugin), "./cmd/protoc-gen-go"],
            cwd=str(src), capture_output=True, text=True, env=env, timeout=900,
        )
        if proc.returncode != 0:
            report.add("C", "protoc / go_package layout", False, proc.stderr.strip()[-200:], skipped=True)
            return

    work = Path("/tmp/phantom-verify-proto")
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True)
    real = (ROOT / "SOURCE_CODE" / "core" / "server" / "gen" / "libcore.proto").read_text()
    (work / "old.proto").write_text(real)
    (work / "new.proto").write_text(
        real.replace('option go_package = "./;gen";', 'option go_package = "ThroneCore/gen;gen";')
    )
    results = {}
    for name in ("old", "new"):
        out_dir = work / f"out_{name}"
        out_dir.mkdir()
        code, _out = run([
            sys.executable, "-m", "grpc_tools.protoc", "-I", str(work),
            f"--go_out={out_dir}", f"--plugin=protoc-gen-go={plugin}", f"{name}.proto",
        ])
        results[name] = (code, sorted(str(p.relative_to(out_dir)) for p in out_dir.rglob("*.go")))
    # Measured facts (FIX_PLAN_2026-10-25/07-BUILD-DOCS.md, V-D01): both import
    # paths are accepted; with the default `paths=import` the difference is the
    # output directory only.
    ok_layout = (
        results["old"][0] == 0
        and results["new"][0] == 0
        and results["old"][1] == ["old.pb.go"]
        and results["new"][1] == ["ThroneCore/gen/new.pb.go"]
    )
    report.add(
        "C",
        "protoc / go_package layout",
        ok_layout,
        f"old -> {results['old'][1]}, new -> {results['new'][1]}",
    )

    # The decisive half: a *second* proto that imports this one carries the
    # import path into generated Go. With "./;gen" that import is relative, and
    # the Go toolchain refuses relative imports in module mode.
    verdict = {}
    for name in ("old", "new"):
        importer = work / f"user_{name}.proto"
        importer.write_text(
            'syntax = "proto2";\n'
            f'package user_{name};\n'
            f'option go_package = "example.com/x/{name};user_{name}";\n'
            f'import "{name}.proto";\n'
            f'message User_{name} {{ optional libcore.EmptyReq e = 1; }}\n'
        )
        out_dir = work / f"imp_{name}"
        out_dir.mkdir()
        code, _out = run([
            sys.executable, "-m", "grpc_tools.protoc", "-I", str(work),
            f"--go_out=paths=source_relative:{out_dir}",
            f"--plugin=protoc-gen-go={plugin}",
            f"user_{name}.proto",
        ])
        generated = (out_dir / f"user_{name}.pb.go")
        imports = generated.read_text() if generated.exists() else ""
        relative = re.search(r'^\t(?:\w+ )?"(\./[^"]*)"', imports, re.M)
        usable = re.search(r'^\t(?:\w+ )?"([A-Za-z0-9_.\-]+/[^"]*)"', imports, re.M)
        if relative:
            verdict[name] = "relative import " + relative.group(1)
        elif usable:
            verdict[name] = "module import " + usable.group(1)
        else:
            verdict[name] = "no import of the generated package"
    ok_import = verdict["old"].startswith("relative import") and verdict["new"] == "module import ThroneCore/gen"
    report.add(
        "C",
        "go_package: importer sees a usable path",
        ok_import,
        f"old: {verdict['old']}; new: {verdict['new']}",
    )
    # And prove the Go toolchain itself rejects what the old path produces.
    if ok_import:
        mod = work / "mod"
        (mod / "user_old").mkdir(parents=True)
        shutil.copy(work / "imp_old" / "user_old.pb.go", mod / "user_old" / "user_old.pb.go")
        (mod / "go.mod").write_text("module example.com/x\n\ngo 1.22\n")
        _code, out = run(["go", "build", "./..."], cwd=mod)
        report.add(
            "C",
            "go build rejects the relative import",
            "relative import paths are not supported" in out,
            "as expected" if "relative import paths are not supported" in out else out[:160],
        )


# --------------------------------------------------------------------------


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--expect", choices=["baseline", "fixed"], default="baseline")
    parser.add_argument("--only", choices=["A", "B", "C"], default=None)
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args()

    report = Report()
    if args.only in (None, "A"):
        check_line_refs(report, args.verbose)
        check_fences(report, args.verbose)
        check_estimates(report, args.verbose)
        check_coverage(report, args.verbose)
        check_doc_paths(report, args.verbose)
        check_no_customer_verification(report, args.verbose)
    if args.only in (None, "B"):
        check_markers(report, args.verbose, args.expect)
        check_generated_go(report, args.verbose, args.expect)
    if args.only in (None, "C"):
        check_go(report, args.verbose)
        check_go_vet(report, args.verbose)
        check_cmake(report, args.verbose)
        check_proto(report, args.verbose)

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
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main())
