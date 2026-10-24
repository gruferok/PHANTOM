//go:build phantomcore_tools

package phantomcore

// gomobile bind needs golang.org/x/mobile/bind in this module; the import keeps
// `go mod tidy` from dropping it. The tag is never set in a build.
import _ "golang.org/x/mobile/bind"
