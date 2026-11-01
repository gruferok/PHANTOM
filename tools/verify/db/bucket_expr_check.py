#!/usr/bin/env python3
"""A3-02 (rev/3.md): run the repo's real bucket expression against real SQLite.

The expression is built by the repository's own C++ (BucketExpr.cpp, the same
translation unit the stats repos embed), printed by a tiny harness compiled with
g++, and then executed by this script in an in-memory SQLite database over
epochs that include 0, negative values and modern timestamps, for offsets on
both sides of UTC. The expected value is Python's floor division, which is what
"local calendar boundary" means.

Usage:
    python3 tools/verify/db/bucket_expr_check.py
Exits 0 only when every (bucket, offset, epoch) lands where floor says.
"""

from __future__ import annotations

import shutil
import sqlite3
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
PC = ROOT / "SOURCE_CODE" / "pc"

HARNESS = r"""
#include "include/database/BucketExpr.h"
#include <cstdio>
int main() {
    const long long cases[][2] = {
        {60, 0}, {300, 0}, {3600, 0}, {86400, 0},
        {3600, -18000}, {86400, -18000}, {86400, -28800}, {3600, -39600},
        {3600, 12600}, {86400, 54000}, {86400, 43200}, {3600, 19800},
    };
    for (const auto& c : cases)
        std::printf("%lld %lld %s\n", c[0], c[1], Configs::trafficBucketExpr(c[0], c[1]).c_str());
    return 0;
}
"""

# Epochs chosen to hit every interesting case: 0 and small values (negative
# after a west offset), exact bucket boundaries, boundary-1 (the row that used
# to land one bucket late), negative epochs, and a modern timestamp.
EPOCHS = [
    -200000, -86400, -68401, -68400, -68399, -3600, -61, -60, -1,
    0, 1, 59, 60, 3599, 3600, 18000, 17999, 68400, 86399, 86400,
    1767225600,  # 2026-01-01T00:00:00Z
]


def main() -> int:
    if shutil.which("g++") is None:
        print("bucket expr floors: g++ absent", "(skipped)")
        return 0

    work = Path(tempfile.mkdtemp(prefix="phantom-bucket-expr-"))
    try:
        (work / "harness.cpp").write_text(HARNESS)
        binary = work / "harness"
        compile_cmd = [
            "g++", "-std=c++20", "-I", str(PC),
            str(work / "harness.cpp"), str(PC / "src" / "database" / "BucketExpr.cpp"),
            "-o", str(binary),
        ]
        proc = subprocess.run(compile_cmd, capture_output=True, text=True)
        if proc.returncode != 0:
            print("bucket expr floors: harness did not compile")
            print(proc.stderr)
            return 1
        out = subprocess.run([str(binary)], capture_output=True, text=True)
        if out.returncode != 0:
            print("bucket expr floors: harness failed")
            return 1

        db = sqlite3.connect(":memory:")
        checked = 0
        wrong = []
        for line in out.stdout.splitlines():
            bucket_s, offset_s, expr = line.split(" ", 2)
            bucket, offset = int(bucket_s), int(offset_s)
            for epoch in EPOCHS:
                got = db.execute(
                    f"SELECT {expr} FROM (SELECT ? AS bucket_start)", (epoch,)
                ).fetchone()[0]
                want = ((epoch + offset) // bucket) * bucket - offset
                checked += 1
                if got != want:
                    wrong.append(f"bucket={bucket} offset={offset} epoch={epoch}: got {got}, want {want}")

        if wrong:
            print(f"bucket expr floors: {len(wrong)} of {checked} wrong (first: {wrong[0]})")
            return 1
        print(f"bucket expr floors: {checked} (bucket, offset, epoch) cases match floor division")
        return 0
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
