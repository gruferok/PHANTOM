//go:build !debug

package parentcheck

import (
	"log"
	"os"
	"path/filepath"
	"strings"
)

func CheckParentProcess() {
	parentPath, err := getParentExePath(ParentPID)
	if err != nil {
		log.Fatalf("parent check: cannot read parent executable: %v", err)
	}
	parentPath = resolveFinalPath(parentPath)

	selfPath, err := os.Executable()
	if err != nil {
		log.Fatalf("parent check: cannot read own executable: %v", err)
	}
	selfPath = resolveFinalPath(selfPath)

	selfDir := filepath.Dir(selfPath)
	parentDir := filepath.Dir(parentPath)
	parentBase := filepath.Base(parentPath)

	if !strings.EqualFold(parentDir, selfDir) ||
		!strings.EqualFold(parentBase, expectedParentBase(filepath.Base(selfPath))) {
		log.Fatalf("parent check failed: unexpected parent %q, selfPath is %q", parentPath, selfPath)
	}
}

// The GUI allowed to launch the core is the one sitting beside it and named
// after it: PhantomCore.exe is started by PHANTOM.exe.
//
// Derived from our own filename rather than hard-coded, because a hard-coded
// name turns any rebrand into a core that refuses to start with a message
// nobody connects to the rename - which is exactly what happened once. The
// comparison is case-insensitive on every platform for the same reason; the
// half of this check that carries the weight is "same directory", and anyone
// who can write there can replace the GUI outright.
func expectedParentBase(selfBase string) string {
	ext := filepath.Ext(selfBase) // ".exe" on Windows, empty elsewhere
	stem := strings.TrimSuffix(selfBase, ext)
	return strings.TrimSuffix(stem, "Core") + ext
}
