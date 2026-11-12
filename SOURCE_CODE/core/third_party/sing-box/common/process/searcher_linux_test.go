//go:build linux

package process

import (
	"errors"
	"os"
	"path/filepath"
	"testing"
)

func TestFindProcessPathByInode(t *testing.T) {
	procRoot := t.TempDir()
	uid := uint32(os.Getuid())

	// A process without a resolvable exe and with another socket must not make
	// the targeted lookup fail or require building a complete UID map.
	firstFDPath := filepath.Join(procRoot, "100", "fd")
	if err := os.MkdirAll(firstFDPath, 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink("socket:[1001]", filepath.Join(firstFDPath, "3")); err != nil {
		t.Fatal(err)
	}

	targetProcessPath := filepath.Join(procRoot, "101")
	targetFDPath := filepath.Join(targetProcessPath, "fd")
	if err := os.MkdirAll(targetFDPath, 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink("socket:[1002]", filepath.Join(targetFDPath, "4")); err != nil {
		t.Fatal(err)
	}
	const targetPath = "/opt/phantom/target-application"
	if err := os.Symlink(targetPath, filepath.Join(targetProcessPath, "exe")); err != nil {
		t.Fatal(err)
	}

	processPath, err := findProcessPathByInode(procRoot, 1002, uid)
	if err != nil {
		t.Fatal(err)
	}
	if processPath != targetPath {
		t.Fatalf("expected %q, got %q", targetPath, processPath)
	}
}

func TestFindProcessPathByInodeNotFound(t *testing.T) {
	procRoot := t.TempDir()
	uid := uint32(os.Getuid())
	fdPath := filepath.Join(procRoot, "100", "fd")
	if err := os.MkdirAll(fdPath, 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink("socket:[2001]", filepath.Join(fdPath, "3")); err != nil {
		t.Fatal(err)
	}

	if _, err := findProcessPathByInode(procRoot, 2002, uid); !errors.Is(err, ErrNotFound) {
		t.Fatalf("expected ErrNotFound for an unknown inode, got %v", err)
	}
	if _, err := findProcessPathByInode(procRoot, 2001, uid+1); !errors.Is(err, ErrNotFound) {
		t.Fatalf("expected ErrNotFound for another UID, got %v", err)
	}
}
