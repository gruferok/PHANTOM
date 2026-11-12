# sing-box, PHANTOM's local copy

This is the sing-box fork PhantomCore builds against, kept in the repository so it
can be patched. `core/server/go.mod` points at it:

    replace github.com/sagernet/sing-box => ../third_party/sing-box

## Where it came from

The Go module `github.com/Throneproj/sing-box v1.11.16-0.20260814233756-6193086833dd`,
copied out of the module cache
(`C:\Users\Miia\go\pkg\mod\github.com\!throneproj\sing-box@v1.11.16-0.20260814233756-6193086833dd`)
on 2026-09-14. That is the exact version the core was pinned to and had been built
and tested against.

It is a copy of plain files rather than a git submodule because the commit the
pseudo-version names, `6193086833dd`, no longer exists in
`https://github.com/Throneproj/sing-box`: the branch it was on has been rewritten.
Every current branch tip differs from the module (`origin/stable` is a 1.11 tree
without certificate providers at all; `origin/testing` and `origin/wip/1.14.0` have
moved on), and no reachable commit carries the module's `box.go`, so a submodule
could not have been pinned to what the core actually builds against.

`PHANTOM-VERSION` holds that pseudo-version. With a local `replace`, `go list -m`
reports the version on the `require` line of `core/server/go.mod` (`v1.13.16`, a
number nobody builds), not the fork's, so the build scripts read this file into
`constant.Version` instead (`script/dev/build_core.ps1`, `script/build_go.sh`) and
fall back to `go list -m` only when the file is missing.

## PHANTOM's patches

Everything else is upstream, untouched. Each patch is marked in the source with a
`// PHANTOM:` comment, so `grep -rn "PHANTOM:" .` lists them all.

1. `route/router.go`, `dns/router.go` — `ReplaceRules`: replace the route and DNS
   rules of a running instance. The rule slices move behind an
   `atomic.Pointer`, so a matcher reads one consistent snapshot. Used by the
   core's `ReplaceRules` RPC (hot swap, design 3.6). The core enables it with the
   `phantom_fork_rules` build tag, which the build scripts set when this patch is
   present.
2. `route/network.go` — a default-interface change no longer closes every
   connection when `default_interface` is set and has not changed: same adapter
   index and the same addresses as at start (backlog item 4).

Known limit of `ReplaceRules`, on purpose: a rule-set that had no referencing rule
at start is emptied by `Cleanup()` (and a remote one again after every update while
unreferenced). A later `ReplaceRules` that references it starts a rule that matches
nothing until the set's next reload. PHANTOM's generator only emits rule-sets that
some rule uses, and a changed rule-set list means a full restart, so the case cannot
arise from the GUI; a hand-written config is on its own.

## Updating it

Copy a newer module out of the cache over this directory, re-apply the patches
(`grep -rn "PHANTOM:"` on the old tree first), update `PHANTOM-VERSION`, and run
`go mod tidy` in `core/server`.
