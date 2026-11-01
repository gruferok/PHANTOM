#!/usr/bin/env python3
"""Turns a qtbase source tarball into an include tree good enough for -fsyntax-only.

Qt normally gets these from configure (qconfig.h, *-config.h, *exports.h,
qtdeprecationdefinitions.h) and from syncqt (the <Module>/<Class> forwarding
headers). We reproduce just enough of both to compile Qt-consuming sources and
check them for errors, without building Qt itself.

Usage:
    curl -sL https://codeload.github.com/qt/qtbase/tar.gz/refs/tags/v6.8.3 | tar xz
    python3 rev/toolchain/setup_qt_headers.py /tmp/qtbase-6.8.3 /tmp/qtinclude
"""
import os, re, sys, pathlib

QT = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "/tmp/qtbase").resolve()
OUT = pathlib.Path(sys.argv[2] if len(sys.argv) > 2 else "/tmp/qtinclude").resolve()
MODULES = {"QtCore": ["corelib"], "QtGui": ["gui"], "QtWidgets": ["widgets"],
           "QtNetwork": ["network"], "QtDBus": ["dbus"], "QtTest": ["testlib"]}
INFIX = {"QtCore": "CORE", "QtGui": "GUI", "QtWidgets": "WIDGETS",
         "QtNetwork": "NETWORK", "QtDBus": "DBUS", "QtTest": "TEST"}
SKIP_DIRS = ("doc", "tests", "3rdparty", "example", "snippets")
# Only definitions, not forward declarations: `class QApplication;` ends with a
# semicolon and must not create QtGui/QApplication (it would shadow the real one).
# The class name may be preceded by arbitrary macro noise (QT6_ONLY(Q_CORE_EXPORT),
# Q_DECL_HIDDEN, ...), so allow any run of macro-ish tokens before it.
CLS = re.compile(
    # non-greedy: a greedy prefix eats "QTextStream" and then matches "QT" of
    # QT_TEXT_STREAM_FINAL as if it were the class name.
    r"^\s*(?:class|struct)\s+(?:[A-Za-z_][A-Za-z0-9_]*(?:\([^)]*\))?\s+)*?"
    r"(Q[A-Z][A-Za-z0-9]*)([^;\n]*)$", re.M)   # no underscore: QT_TEXT_STREAM_FINAL is not a class

def rel(p):  # relative to the include root, e.g. ../qtbase/src/corelib/text/qstring.h
    return os.path.relpath(p, OUT).replace(os.sep, "/")

created = 0
for mod, srcs in MODULES.items():
    inc = OUT / mod
    inc.mkdir(parents=True, exist_ok=True)
    files = [p for s in srcs for p in (QT / "src" / s).rglob("*.h")
             if not any(x in p.parts for x in SKIP_DIRS)]
    by_stem = {p.stem: p for p in files}
    for path in sorted(files, key=lambda p: p.name.endswith("_p.h")):
        private = path.name.endswith("_p.h")
        up = "../../" if private else "../"
        targets = [(inc / ("private" if private else "") / path.name, path, private)]
        if not private:
            # <Module>/<Class> only when a header of that name exists; a bare
            # `class QApplication;` forward declaration in some other header must
            # not shadow QtWidgets/QApplication (that is how qApp went missing).
            for cls, _rest in set(CLS.findall(path.read_text(errors="ignore"))):
                real = by_stem.get(cls.lower())
                if real is not None:
                    targets.append((inc / cls, real, False))
                elif not _rest.strip().endswith(";"):
                    # defined here under a different file name: qmutex.h -> QMutexLocker
                    targets.append((inc / cls, path, False))
            # aliases that are not classes: qpair.h has `using QPair = std::pair<...>`
            for alias in set(re.findall(r"^\s*using\s+(Q[A-Z][A-Za-z0-9_]*)\s*=",
                                        path.read_text(errors="ignore"), re.M)):
                targets.append((inc / alias, path, False))
            if path.stem.startswith("q"):  # qvector.h -> QVector, qglobal.h -> QtGlobal
                rest = path.stem[1:]
                targets.append((inc / ("Q" + rest[0].upper() + rest[1:]), path, False))
                targets.append((inc / ("Qt" + rest[0].upper() + rest[1:]), path, False))
        for dest, src, priv in targets:
            if dest.exists():
                continue
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_text(f'#include "{up}{rel(src)}"\n')
            created += 1
    # Module master header: `#include <QtDBus>` must pull in the module's classes,
    # not just its version header.
    public = sorted(p.name for p in inc.iterdir()
                    if p.is_file() and not p.name.endswith(".h") and p.name != mod)
    (inc / mod).write_text("".join(f'#include "{n}"\n' for n in public))
    created += 1

# --- what configure would generate -----------------------------------------
# Every feature the public headers test must have a value: QT_CONFIG(x) is
# (1/QT_FEATURE_x == 1), so an undefined feature is a division by zero. Turn
# them all on: we are syntax checking, not reproducing one specific configure.
names = set()
pat = re.compile(r"QT_(?:REQUIRE_)?CONFIG\(([a-z0-9_]+)\)|QT_FEATURE_([a-z0-9_]+)")
for p in (QT / "src").rglob("*.h"):
    if any(x in p.parts for x in SKIP_DIRS):
        continue
    for a, b in pat.findall(p.read_text(errors="ignore")):
        names.add(a or b)
for cfg in (QT / "src").rglob("configure.cmake"):
    if any(x in cfg.parts for x in SKIP_DIRS):
        continue
    names.update(re.findall(r'qt_feature\("([a-z0-9_]+)"', cfg.read_text(errors="ignore")))
names.discard("feature")
(OUT / "QtCore/qconfig.h").write_text(
    "// generated by rev/toolchain/setup_qt_headers.py\n"
    + "".join(f"#define QT_FEATURE_{n} 1\n" for n in sorted(names)))

dep = (QT / "src/corelib/global/qtdeprecationdefinitions.h.in").read_text()
dep = dep.replace("@QT_DISABLE_DEPRECATED_UP_TO@", "0x050000").replace(
    "@QT_WARN_DEPRECATED_UP_TO@", "0x050000")
(OUT / "QtCore/qtdeprecationdefinitions.h").write_text(dep)

for mod, infix in INFIX.items():
    low = mod[2:].lower()
    exp = (QT / "cmake/modulecppexports.h.in").read_text()
    exp = exp.replace("@header_base_name_upper@", f"QT{infix}EXPORTS").replace(
        "@module_define_infix@", infix)
    (OUT / mod / f"qt{low}exports.h").write_text(exp)
    (OUT / mod / f"qt{low}-config.h").write_text(
        f"#ifndef QT_{low.upper()}_CONFIG_H\n#define QT_{low.upper()}_CONFIG_H\n"
        f"#define QT{infix}_LIB\n#endif\n")
    # qtconfiginclude.h is generated by configure; qglobal.h reaches the version
    # macros only through it.
    (OUT / mod / "qtconfiginclude.h").write_text(
        f'#include <{mod}/qconfig.h>\n#include <{mod}/qt{low}version.h>\n')
    (OUT / mod / f"qt{low}version.h").write_text(
        f"#ifndef QT_{low.upper()}VERSION_H\n#define QT_{low.upper()}VERSION_H\n"
        "#define QT_VERSION_MAJOR 6\n#define QT_VERSION_MINOR 8\n#define QT_VERSION_PATCH 3\n"
        '#define QT_VERSION_STR "6.8.3"\n#endif\n')
print(f"{created} forwarding headers, {len(names)} features -> {OUT}")
