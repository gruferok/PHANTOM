"""Point protoc-gen-go-grpc's module at the local clones, so it builds offline.

`cmd/protoc-gen-go-grpc` inside grpc-go is its own module, and its go.sum names
module versions this sandbox cannot fetch (only github.com is reachable). The
clone in /tmp/mods/grpc-go carries the matching source, so every requirement is
replaced with a local path. Rewriting is idempotent: existing `replace` lines are
dropped first.
"""
import os
import pathlib

ADDS = {
    "google.golang.org/grpc": "/tmp/mods/grpc-go",
    "google.golang.org/protobuf": "/tmp/mods/protobuf-go",
    "google.golang.org/genproto/googleapis/rpc": "/tmp/mods/genproto/googleapis/rpc",
    "golang.org/x/net": "/tmp/mods/golang-net",
    "golang.org/x/sys": "/tmp/mods/golang-sys",
    "golang.org/x/text": "/tmp/mods/golang-text",
}

gomod = pathlib.Path(__file__).resolve().parent / ".." / ".." / ".."
target = pathlib.Path("/tmp/mods/grpc-go/cmd/protoc-gen-go-grpc/go.mod")
if not target.exists():
    raise SystemExit(f"no go.mod at {target}: run fetch_go_deps.sh first")

lines = [l for l in target.read_text().split("\n") if not l.startswith("replace ")]
missing = []
for mod, path in ADDS.items():
    if os.path.isdir(path):
        lines.append(f"replace {mod} => {path}")
    else:
        missing.append(path)

target.write_text("\n".join(lines) + "\n")
print(f"rewrote {target}" + (f"; missing clones: {missing}" if missing else ""))
