# Build helpers for the PHANTOM core (Go module `ThroneCore`).
#
# Run everything from this directory — it is the module root (`go.mod` lives
# here), and the proto paths below are relative to it.
#
#   make proto    regenerate gen/*.pb.go from gen/libcore.proto
#   make check    verify the committed bindings are up to date, then build+vet
#   make build    compile the core for the host platform
#
# The generated files are checked in (Q-01 in rev/4_V2.md): a fresh clone must
# compile without protoc, because protoc is not a dependency of the Go build.

PROTOC          ?= protoc
PROTOC_GEN_GO   ?= protoc-gen-go
PROTOC_GEN_GRPC ?= protoc-gen-go-grpc

# Versions the committed files were generated with. `make proto` warns when the
# local plugins differ; a different protoc-gen-go rewrites the version header
# and turns every `make check` into noise.
PROTOC_GEN_GO_WANT   ?= v1.36.11
PROTOC_GEN_GRPC_WANT ?= 1.6.2

PROTO_DIR := gen
PROTO     := $(PROTO_DIR)/libcore.proto
GENERATED := $(PROTO_DIR)/libcore.pb.go $(PROTO_DIR)/libcore_grpc.pb.go
GO_TAGS   ?= phantom_fork_rules

.PHONY: all proto check build fmt clean-proto versions

all: build

versions:
	@echo "protoc             $$($(PROTOC) --version 2>/dev/null) (want 3.21.x or newer)"
	@echo "protoc-gen-go      $$($(PROTOC_GEN_GO) --version 2>/dev/null) (want $(PROTOC_GEN_GO_WANT))"
	@echo "protoc-gen-go-grpc $$($(PROTOC_GEN_GRPC) --version 2>/dev/null) (want $(PROTOC_GEN_GRPC_WANT))"

proto:
	@command -v $(PROTOC) >/dev/null || { \
		echo "protoc not found. protoc is only needed to regenerate the bindings,"; \
		echo "not to build — see DOCUMENTATION/BUILD_INSTRUCTIONS.md, 'Генерация protobuf'."; \
		exit 1; }
	@command -v $(PROTOC_GEN_GO) >/dev/null || { echo "protoc-gen-go not found"; exit 1; }
	@command -v $(PROTOC_GEN_GRPC) >/dev/null || { echo "protoc-gen-go-grpc not found"; exit 1; }
	@got=$$($(PROTOC_GEN_GO) --version 2>/dev/null | awk '{print $$2}'); \
	if [ -n "$$got" ] && [ "$$got" != "$(PROTOC_GEN_GO_WANT)" ]; then \
		echo "warning: protoc-gen-go is $$got, the committed files say $(PROTOC_GEN_GO_WANT)"; \
	fi
	$(PROTOC) -I $(PROTO_DIR) \
		--go_out=$(PROTO_DIR) --go_opt=paths=source_relative \
		--go-grpc_out=$(PROTO_DIR) --go-grpc_opt=paths=source_relative \
		$(PROTO)

# Fails when libcore.proto changed but the bindings were not regenerated.
# Same idea as a CI "proto-up-to-date" job; there is no CI in this repository,
# so this target is the check of record.
check: proto
	@git diff --exit-code --stat -- $(GENERATED) \
		|| { echo "gen/*.pb.go is out of date: run 'make proto' and commit the result"; exit 1; }
	go build -tags "$(GO_TAGS)" ./...
	go vet -tags "$(GO_TAGS)" ./...

build:
	go build -tags "$(GO_TAGS)" -o PhantomCore .

fmt:
	gofmt -l -w .

clean-proto:
	rm -f $(GENERATED)
