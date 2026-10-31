// Package gen holds the Go bindings for libcore.proto — the protocol the PC
// client and the core speak over their IPC socket.
//
// The .pb.go files here are generated and committed, not gitignored (Q-01 in
// rev/4_V2.md). They used to be excluded, and since `dispatch.go` and
// `server.go` both import this package, the core did not compile from a fresh
// clone at all: `go build` answered `package ThroneCore/gen is not in std`, and
// nothing in the repository said that protoc had to run first.
//
// Committing them also keeps protoc out of the build path. protoc and its two
// Go plugins are needed only when libcore.proto changes, which is a different
// and much rarer event than building the core.
//
// Regenerate after editing libcore.proto:
//
//	make proto
//
// from this module's root (SOURCE_CODE/core/server). `make check` regenerates
// and then fails if the result differs from what is committed. The versions the
// current files were produced with are pinned in the Makefile and repeated in
// the header of each generated file; the C++ side is generated separately by
// CMake (SOURCE_CODE/pc/cmake/myproto.cmake) and ignores go_package.
package gen
