"""Iteratively resolve whatever is still unreachable in /tmp/go.review.mod.

Kept next to the harness it belongs to: fetch_go_deps.sh writes the known-good
replaces, this script absorbs the ones added since (a new dependency in the
tree, or a module the earlier run never reached).

Two outcomes, and the difference matters for honesty in the report:
  * a module that exists on GitHub -> clone it and replace with the clone;
  * a module on a domain this sandbox cannot reach and that nothing on linux
    compiles -> an empty stub, listed in /tmp/stubs.txt.
"""
import os
import re
import subprocess

MOD = "/tmp/go.review.mod"
MODS = "/tmp/mods"
STUBS = "/tmp/stubs"
# The tree this script works on. Never hard-coded: on another machine a fixed
# path either fails or, worse, reads somebody else's checkout and reports a
# build of a different tree. Override with CORE=..., else two levels up from
# this file (rev/toolchain/ -> repository root).
CORE = os.environ.get("CORE") or os.path.join(
    os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
    "SOURCE_CODE", "core", "server")
ENV = {**os.environ, "GOPROXY": "off", "GOFLAGS": "-mod=mod", "GOSUMDB": "off",
       "GOPRIVATE": "*", "GOTOOLCHAIN": "local"}

CLONE = {
    "go4.org/mem": ("go4org/mem", "go4org-mem"),
    "go4.org/netipx": ("go4org/netipx", "go4org-netipx"),
    "github.com/sagernet/sing-box": None,  # vendored in the repo already
}

os.makedirs(STUBS, exist_ok=True)
cloned, stubbed = [], []


def set_replace(path, target):
    lines = open(MOD, encoding="utf-8").read().split("\n")
    kept = [l for l in lines if not re.match(rf"replace\s+{re.escape(path)}(\s|$)", l)]
    kept.append(f"replace {path} => {target}")
    open(MOD, "w", encoding="utf-8").write("\n".join(kept) + "\n")


def make_stub(path):
    slug = re.sub(r"[^\w]+", "_", path)
    d = os.path.join(STUBS, slug)
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, "go.mod"), "w").write(f"module {path}\n\ngo 1.20\n")
    pkg = path.rsplit("/", 1)[-1].replace("-", "_").replace(".", "_")
    if pkg in ("v1", "v2", "v3", "v4", "v5"):
        pkg = "stub"
    open(os.path.join(d, pkg + ".go"), "w").write(
        f"// Review-only stub for {path}: domain unreachable, unused by linux builds.\npackage {pkg}\n")
    return d


for attempt in range(40):
    r = subprocess.run(["go", "build", "-modfile=" + MOD, "./..."],
                       cwd=CORE, capture_output=True, text=True, env=ENV)
    if r.returncode == 0:
        print(f"BUILD OK after {attempt} rounds")
        break
    paths = re.findall(r'unrecognized import path "([^"]+)"', r.stderr)
    if not paths:
        print("no more vanity errors; remaining output:")
        print("\n".join(l for l in r.stderr.split("\n") if l.strip())[-2000:])
        break
    for p in dict.fromkeys(paths):
        if p in CLONE:
            if CLONE[p] is None:
                continue
            repo, dest = CLONE[p]
            d = os.path.join(MODS, dest)
            if not os.path.isdir(d):
                subprocess.run(["git", "clone", "-q", "--depth", "1",
                                "https://github.com/" + repo, d], check=True)
            set_replace(p, d)
            cloned.append(p)
            print("clone", p, "->", d)
        else:
            d = make_stub(p)
            set_replace(p, d)
            stubbed.append(p)
            print("stub ", p)

open("/tmp/stubs.txt", "w").write("\n".join(sorted(set(stubbed))) + "\n")
print("cloned:", len(set(cloned)), "stubbed:", len(set(stubbed)))
