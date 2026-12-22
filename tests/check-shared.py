#!/usr/bin/env python3
"""The test of the shared library build/libtinyzim.so.

Usage:
    tests/check-shared.py exports <libtinyzim.so> <tinyzim.h>
    tests/check-shared.py run <libtinyzim.so> <tinyzim.h>

It needs Python 3 and its standard library only (ctypes), and nm and a C
compiler (the variable CC, default "cc").

exports: the sorted names of the functions that "nm -D --defined-only"
gives are equal to the sorted names of the functions that the header
declares. A defined symbol that is not a function (for example data) fails
too. The message names each extra symbol, for example an internal tz__
function, and each function of the header that the library does not export.

run: loads the library with ctypes, and loads each file tests/shared_*.py
(in the order of the names) as one part. Each part has a function run(t);
t is the object Test below. A part declares each function that it calls
with t.fn(), and each struct of the header that it uses with t.struct().
After all parts:
  * each struct of the header has a ctypes copy (t.struct). The script reads
    the forms "typedef struct <tag> { ... } <name>;",
    "typedef struct { ... } <name>;", and
    "typedef enum <tag> { ... } <name>;". The rule for all other forms: each
    "{" of the header (with no comments and no preprocessor lines) must
    belong to extern "C", or to a struct or an enum that the script reads.
    Each other "{", for example of a union, of an enum with no tag, or of a
    function with a body, is a failure of the two commands, and the message
    has the text around it. The script does not expand macros: it does not
    see a "{" that only a #define has. t.struct
    compares the copy at once, before a call uses it: the fields of the
    header in the same order, and the size and the offset of each field
    equal to the values of a small C program that this script writes and
    compiles. The size of each enum of the header is the size of
    ctypes.c_int.
  * each function that the header declares was called at least one time,
    by the parts together. So a later issue adds a new part for its
    new functions, and changes no part that exists.

Exit codes: 0 when each check passes; 1 when a check fails, or for a bad
command line.
"""
import ctypes
import glob
import importlib.util
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TESTS = os.path.join(ROOT, "tests")


# ------------------------------------------------------------ the header

class Header:
    """The names that the public header declares: functions, structs (with
    their fields), enums (with their constants), and #define numbers."""

    def __init__(self, path):
        with open(path, encoding="utf-8") as f:
            raw = f.read()
        self.defines = {}
        for m in re.finditer(r"^\s*#\s*define\s+(\w+)\s+(\d+)u?\s*$", raw,
                             re.M):
            self.defines[m.group(1)] = int(m.group(2))
        # The comments. One pass, which also reads the strings: a "/*" in a
        # "//" comment or in a string does not start a comment.
        text = re.sub(r"/\*.*?\*/|//[^\n]*|\"(?:\\.|[^\"\\\n])*\"",
                      lambda m: " " if m.group(0)[0] == "/" else m.group(0),
                      raw, flags=re.S)
        # The lines of the preprocessor, with their continuation lines.
        text = re.sub(r"^\s*#(?:[^\n]*\\\n)*[^\n]*", " ", text, flags=re.M)
        # The position of each "{" that the script reads.
        read = {m.end() - 1
                for m in re.finditer(r"\bextern\s*\"C\"\s*\{", text)}
        self.structs = {}
        for m in re.finditer(r"\btypedef\s+struct\b\s*(?:\w+\s*)?(\{)([^{}]*)\}"
                             r"\s*(\w+)\s*;", text):
            read.add(m.start(1))
            fields = []
            for decl in m.group(2).split(";"):
                decl = decl.strip()
                if not decl:
                    continue
                for part in decl.split(","):
                    f = re.search(r"(\w+)\s*(?:\[[^\]]*\]\s*)*$", part.strip())
                    if f is None:
                        raise ValueError("cannot read a field of %s: %r"
                                         % (m.group(3), decl))
                    fields.append(f.group(1))
            self.structs[m.group(3)] = fields
        self.enums = {}
        self.constants = {}
        for m in re.finditer(r"\btypedef\s+enum\s+(\w+)\s*(\{)([^{}]*)\}"
                             r"\s*(\w+)\s*;", text):
            read.add(m.start(2))
            names = []
            value = -1
            for item in m.group(3).split(","):
                item = item.strip()
                if not item:
                    continue
                name, _, expr = item.partition("=")
                name = name.strip()
                value = int(expr.strip(), 0) if expr.strip() else value + 1
                names.append(name)
                self.constants[name] = value
            self.enums[m.group(4)] = names
        # Each other "{" of the header: a failure, so that no type of the
        # header stays with no check. The text: from the end of the
        # declaration before it to the end of its own declaration, or to the
        # next "{".
        for m in re.finditer(r"\{", text):
            if m.start() not in read:
                start = 1 + max(text.rfind(c, 0, m.start()) for c in ";{}")
                end = re.compile(r"\{[^{}]*(?:\}[^;{}]*;?)?").match(
                    text, m.start()).end()
                raise ValueError(
                    "cannot read this struct, union, enum, or function body "
                    "of the header; write a type as \"typedef struct <tag> "
                    "{ ... } <name>;\" or \"typedef enum <tag> { ... } "
                    "<name>;\": %s" % " ".join(text[start:end].split()))
        # Each name tz_<...> before "(": a function. Function pointer types
        # ("(*name)") and macros (removed above) do not match.
        self.functions = sorted(set(re.findall(r"\b(tz_\w+)\s*\(", text)))


# ------------------------------------------------------------ exports

FUNCTION_TYPES = "TWi"


def cmd_exports(lib, header_path):
    header = Header(header_path)
    try:
        out = subprocess.run(["nm", "-D", "--defined-only", lib],
                             capture_output=True, text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError) as exc:
        print("FAIL: nm -D --defined-only %s: %s" % (lib, exc),
              file=sys.stderr)
        return 1
    functions, others = set(), []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) != 3:
            continue
        kind, name = parts[1], parts[2].split("@")[0]
        if kind in FUNCTION_TYPES:
            functions.add(name)
        else:
            others.append("%s (%s)" % (name, kind))
    want = set(header.functions)
    extra = sorted(functions - want)
    absent = sorted(want - functions)
    fails = 0
    if extra:
        print("FAIL: %s exports %d functions that include/tinyzim.h does not "
              "declare: %s" % (lib, len(extra), " ".join(extra)),
              file=sys.stderr)
        fails += 1
    if absent:
        print("FAIL: %s does not export %d functions of the header: %s"
              % (lib, len(absent), " ".join(absent)), file=sys.stderr)
        fails += 1
    if others:
        print("FAIL: %s exports %d symbols that are not functions: %s"
              % (lib, len(others), " ".join(sorted(others))),
              file=sys.stderr)
        fails += 1
    if not want:
        print("FAIL: no function found in %s" % header_path, file=sys.stderr)
        fails += 1
    if fails:
        return 1
    print("check-shared: exports: ok: the %d exported functions of %s are "
          "equal to the %d functions of %s"
          % (len(functions), lib, len(want), header_path))
    return 0


# ------------------------------------------------------------ run

class Function:
    """A function of the library. A call records its name."""

    def __init__(self, test, name, cfn):
        self.test = test
        self.name = name
        self.cfn = cfn

    def __call__(self, *args):
        self.test.called.add(self.name)
        return self.cfn(*args)


class Test:
    """The object that each part gets."""

    def __init__(self, lib_path, header):
        self.lib_path = lib_path
        self.cdll = ctypes.CDLL(lib_path)
        self.header = header
        # The value of each enum constant and each #define number of the
        # header, for example t.const["TZ_ERR_NOT_FOUND"].
        self.const = dict(header.defines)
        self.const.update(header.constants)
        self.root = ROOT
        self.called = set()
        self.functions = {}
        self.structs = {}
        self.fails = 0

    def fail(self, message):
        print("FAIL: %s" % message, file=sys.stderr)
        self.fails += 1

    def note(self, message):
        print("check-shared: %s" % message)

    def fn(self, name, restype, argtypes):
        """Declares the function name of the header, and gives it. Two
        parts can declare one function with the same types."""
        if name not in self.header.functions:
            raise ValueError("%s is not a function of the header" % name)
        old = self.functions.get(name)
        if old is not None:
            if old.cfn.restype != restype or list(old.cfn.argtypes) != list(argtypes):
                raise ValueError("%s is declared again with different types"
                                 % name)
            return old
        cfn = getattr(self.cdll, name)
        cfn.restype = restype
        cfn.argtypes = list(argtypes)
        f = Function(self, name, cfn)
        self.functions[name] = f
        return f

    def struct(self, cls, c_name):
        """Records the ctypes copy cls of the struct c_name of the header,
        and compares its size and the offset of each field with the C
        compiler now, before a call uses it. A difference stops the part
        (ValueError). Gives cls."""
        old = self.structs.get(c_name)
        if old is not None and old is not cls:
            raise ValueError("two ctypes copies of %s" % c_name)
        if old is None:
            if not check_struct(self, cls, c_name):
                raise ValueError("the ctypes copy of %s is not equal to the "
                                 "struct of the header" % c_name)
            self.structs[c_name] = cls
        return cls

    def valid_files(self):
        """The valid files of data/files.txt (or $TINYZIM_LIST), as in
        tests/check-content.sh: the name does not start with "invalid." and
        does not end with ".embedded.multi". Each item is (<folder>/<file>,
        the path in $TINYZIM_DATA). Fails when TINYZIM_DATA is not set or
        a file is absent."""
        data = os.environ.get("TINYZIM_DATA")
        if not data or not os.path.isdir(data):
            self.fail("TINYZIM_DATA is not set or is not a folder. Set it to "
                      "the folder of the test files, and run "
                      "scripts/get-data.sh.")
            return []
        lst = os.environ.get("TINYZIM_LIST") or os.path.join(
            ROOT, "data", "files.txt")
        files = []
        with open(lst, encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if not line or line.startswith("#"):
                    continue
                url = line.split()[0]
                rel = "/".join(url.split("/")[-2:])
                name = rel.split("/")[-1]
                if name.startswith("invalid.") or name.endswith(".embedded.multi"):
                    continue
                path = os.path.join(data, rel)
                if not os.path.isfile(path):
                    self.fail("absent: %s; run scripts/get-data.sh" % path)
                    continue
                files.append((rel, path))
        if not files:
            self.fail("no valid file in %s" % lst)
        return files

    def zimref(self, command, path):
        """The lines (bytes, with no end of line) of "ref/zimref.py
        <command> <path>", or None after a failure."""
        p = subprocess.run([sys.executable, os.path.join(ROOT, "ref", "zimref.py"),
                            command, path], capture_output=True)
        if p.returncode != 0:
            self.fail("zimref.py %s %s: exit code %d: %s"
                      % (command, path, p.returncode,
                         p.stderr.decode(errors="replace")[:300]))
            return None
        return p.stdout.splitlines()


def load_parts(t):
    if TESTS not in sys.path:
        sys.path.insert(0, TESTS)
    parts = []
    for path in sorted(glob.glob(os.path.join(TESTS, "shared_*.py"))):
        name = os.path.splitext(os.path.basename(path))[0]
        spec = importlib.util.spec_from_file_location(name, path)
        module = importlib.util.module_from_spec(spec)
        # A later part can import an earlier part ("import shared_core")
        # and get this module, not a second copy.
        sys.modules[name] = module
        spec.loader.exec_module(module)
        if not callable(getattr(module, "run", None)):
            t.fail("%s has no function run(t)" % path)
            continue
        parts.append((name, module))
    return parts


def c_values(t, lines):
    """Compiles and runs a C program whose main has the lines; each line
    prints "<key> <number>". Gives a dict, or None after a failure."""
    text = "\n".join(["#include <stddef.h>", "#include <stdio.h>",
                      '#include "tinyzim.h"', "int main(void)", "{"]
                     + lines + ["    return 0;", "}", ""])
    cc = os.environ.get("CC") or "cc"
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "layout.c")
        exe = os.path.join(tmp, "layout")
        with open(src, "w", encoding="utf-8") as f:
            f.write(text)
        p = subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-I", os.path.join(ROOT, "include"), src, "-o",
                            exe], capture_output=True, text=True)
        if p.returncode != 0:
            t.fail("%s cannot compile the layout program: %s"
                   % (cc, p.stderr[:500]))
            return None
        out = subprocess.run([exe], capture_output=True, text=True,
                             check=True).stdout
    return dict((k, int(v)) for k, v in
                (line.split() for line in out.splitlines()))


def check_struct(t, cls, name):
    """The size and the offset of each field of the struct name, in ctypes
    and in C. True when they are equal."""
    fields = [f[0] for f in cls._fields_]
    if name not in t.header.structs:
        t.fail("t.struct names %s, which is not a struct of the header" % name)
        return False
    if fields != t.header.structs[name]:
        t.fail("the fields of %s in ctypes are %s; in the header: %s"
               % (name, fields, t.header.structs[name]))
        return False
    lines = ['    printf("%s %%zu\\n", sizeof(%s));' % (name, name)]
    want = {name: ctypes.sizeof(cls)}
    for field in fields:
        key = "%s.%s" % (name, field)
        lines.append('    printf("%s %%zu\\n", offsetof(%s, %s));'
                     % (key, name, field))
        want[key] = getattr(cls, field).offset
    got = c_values(t, lines)
    if got is None:
        return False
    bad = [k for k in want if got.get(k) != want[k]]
    for k in bad:
        t.fail("%s: %s in ctypes, %s in C" % (k, want[k], got.get(k)))
    return not bad


def check_layout(t):
    """After the parts: each struct of the header has a ctypes copy, and
    the size of each enum is the size of ctypes.c_int."""
    h = t.header
    for name in sorted(set(h.structs) - set(t.structs)):
        t.fail("the struct %s of the header has no ctypes copy (t.struct)"
               % name)
    lines = ['    printf("%s %%zu\\n", sizeof(%s));' % (name, name)
             for name in sorted(h.enums)]
    got = c_values(t, lines)
    if got is None:
        return
    bad = [n for n in h.enums if got.get(n) != ctypes.sizeof(ctypes.c_int)]
    for n in bad:
        t.fail("the size of the enum %s in C is %s, not the size of c_int "
               "(%d)" % (n, got.get(n), ctypes.sizeof(ctypes.c_int)))
    names = sorted(t.structs)
    if not bad and set(names) == set(h.structs):
        n_fields = sum(len(h.structs[n]) for n in names)
        t.note("layout: the size and the %d field offsets of %d structs (%s), "
               "and the size of %d enums, in ctypes are equal to the C "
               "compiler" % (n_fields, len(names), " ".join(names),
                             len(h.enums)))


def cmd_run(lib, header_path):
    header = Header(header_path)
    t = Test(os.path.abspath(lib), header)
    parts = load_parts(t)
    if not parts:
        t.fail("no part tests/shared_*.py")
    for name, module in parts:
        before = t.fails
        try:
            module.run(t)
        except Exception as exc:  # a failure of the part, not of the test
            t.fail("%s: %s: %s" % (name, type(exc).__name__, exc))
        t.note("part %s: %s" % (name, "ok" if t.fails == before else "FAIL"))
    check_layout(t)
    absent = sorted(set(header.functions) - t.called)
    if absent:
        t.fail("%d functions of the header were not called by a part "
               "tests/shared_*.py: %s" % (len(absent), " ".join(absent)))
    else:
        t.note("calls: the parts (%d) called each of the %d functions of the "
               "header" % (len(parts), len(header.functions)))
    if t.fails:
        print("check-shared: FAIL: %d failed" % t.fails, file=sys.stderr)
        return 1
    print("check-shared: ok")
    return 0


def main(argv):
    if len(argv) != 4 or argv[1] not in ("exports", "run"):
        print("usage: tests/check-shared.py exports|run <libtinyzim.so> "
              "<tinyzim.h>", file=sys.stderr)
        return 1
    if argv[1] == "exports":
        return cmd_exports(argv[2], argv[3])
    return cmd_run(argv[2], argv[3])


if __name__ == "__main__":
    sys.exit(main(sys.argv))
