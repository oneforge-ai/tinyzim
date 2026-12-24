#!/usr/bin/env python3
import hashlib
import os
import re
import resource
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from mkzim import NONE, XZ, ZSTD, archive, cluster, content, deprecated  # noqa: E402

INVALID_FILE_TIMEOUT = 10
TIMEOUT = 120
NAMES = b"_tinyzim_names.tsv"
REDIRECTS = b"_tinyzim_redirects.tsv"
OLD_USER_NAMESPACES = (b"-", b"A", b"I", b"J")
ESCAPE = re.compile(rb"\\x([0-9a-f]{2})")
SMALL_FILES_BEFORE_THE_LINK = 5000
U_UMLAUT = b"\xc3\xbc"


def unescape(field):
    return ESCAPE.sub(lambda m: bytes([int(m.group(1), 16)]), field)


def rows(data):
    return [tuple(unescape(f) for f in line.split(b"\t"))
            for line in data.split(b"\n")[:-1]]


def sha(data):
    return hashlib.sha256(data).hexdigest()


def redirect(ns, path, target):
    return (struct.pack("<HBcII", 0xFFFF, 0, ns, 0, target)
            + path + b"\0\0")


def tree(top):
    found = {}
    top = os.fsencode(top)
    for folder, folders, files in os.walk(top):
        for name in folders + files:
            path = os.path.join(folder, name)
            key = os.path.relpath(path, top)
            if os.path.islink(path):
                found[key] = ("link", os.readlink(path))
            elif os.path.isdir(path):
                found[key] = ("folder",)
            else:
                with open(path, "rb") as f:
                    found[key] = ("file", sha(f.read()))
    return found


class Test:
    def __init__(self, tool, tmp):
        self.tool, self.tmp = os.path.abspath(tool), tmp
        self.fails = 0
        self.cases = 0

    def fail(self, text):
        self.fails += 1
        if self.fails <= 20:
            print("FAIL: %s" % text, file=sys.stderr)

    def equal(self, what, got, expected):
        if got != expected:
            self.fail("%s: %.400r, expected %.400r" % (what, got, expected))

    def new_case(self, name):
        self.cases += 1
        outer = os.path.join(self.tmp, "case-%d" % self.cases)
        return Case(self, name, outer)


class Case:
    def __init__(self, test, name, outer):
        self.test, self.name, self.outer = test, name, outer
        self.top = os.path.join(outer, "a", "b", "c")
        self.out = os.path.join(self.top, "out")
        os.makedirs(self.top)

    def save(self, data, name="in.zim"):
        path = os.path.join(self.top, name)
        with open(path, "wb") as f:
            f.write(data)
        return path

    def check_end(self, code, err, expected):
        if b"Sanitizer" in err or b"runtime error" in err:
            self.test.fail("%s: a sanitizer report: %.600r" % (self.name, err))
        elif code not in expected:
            self.test.fail("%s: exit code %d, expected %r; stderr: %.300r"
                           % (self.name, code, expected, err))
        elif code != 0 and (err.count(b"\n") != 1
                            or not err.startswith(b"tinyzim: ")):
            self.test.fail("%s: stderr is not one line of the tool: %.300r"
                           % (self.name, err))
        elif code == 0 and err:
            self.test.fail("%s: stderr after exit code 0: %.300r"
                           % (self.name, err))

    def run(self, path, expected=(0,), says=b"", timeout=TIMEOUT, **more):
        before = self.outside()
        try:
            p = subprocess.run([self.test.tool, "extract", path, self.out],
                               capture_output=True, timeout=timeout, **more)
        except subprocess.TimeoutExpired:
            self.test.fail("%s: no end in %d s" % (self.name, timeout))
            return b""
        self.check_end(p.returncode, p.stderr, expected)
        if says not in p.stderr:
            self.test.fail("%s: stderr %.300r has no %r"
                           % (self.name, p.stderr, says))
        after = self.outside()
        for changed in sorted(set(before.items()) ^ set(after.items())):
            self.test.fail("%s: a change out of the folder: %r"
                           % (self.name, changed))
        return p.stdout

    def outside(self):
        inside = os.fsencode(os.path.relpath(self.out, self.outer))
        return {path: item for path, item in tree(self.outer).items()
                if path != inside and not path.startswith(inside + b"/")}

    def list(self, name):
        path = os.path.join(os.fsencode(self.out), name)
        if not os.path.isfile(path):
            self.test.fail("%s: no file %s" % (self.name, name.decode()))
            return []
        with open(path, "rb") as f:
            return rows(f.read())

    def check_files(self, expected):
        found = tree(self.out)
        for path, item in found.items():
            if item[0] == "link":
                self.test.fail("%s: a symbolic link: %r" % (self.name, path))
        got = {path: item[1] for path, item in found.items()
               if item[0] == "file" and path not in (NAMES, REDIRECTS)}
        for path in sorted(set(got) | set(expected)):
            if got.get(path) != expected.get(path):
                self.test.fail("%s: the file %.200r: sha256 %s, expected %s"
                               % (self.name, path, got.get(path),
                                  expected.get(path)))


def made(entries, kind=ZSTD, **more):
    ordered = sorted(entries, key=lambda e: (e[0], e[1]))
    return archive([content(ns, path, b"", 0, i)
                    for i, (ns, path, _) in enumerate(ordered)],
                   [cluster([e[2] for e in ordered], kind)], **more)


def names_case(t, name, paths, renamed, ns=b"C", **more):
    case = t.new_case(name)
    ordered = sorted(paths)
    data = {p: b"content %d" % i for i, p in enumerate(ordered)}
    folder = b"" if ns == b"C" else ns + b"/"
    where = {p: folder + renamed.get(p, p).replace(b"#", b"%d" % i)
             for i, p in enumerate(ordered)}
    case.run(case.save(made([(ns, p, data[p]) for p in paths], **more)))
    case.check_files({where[p]: sha(data[p]) for p in paths})
    t.equal("%s: the list of names" % name, case.list(NAMES),
            [(ns, p, where[p]) for p in ordered if p in renamed])


def test_hostile_paths(t):
    same = b"n" * 255
    paths = [b"../x", b"/etc/x", b"a/../../x", b"a//b", b"C++", b"C++/CLI",
             b"C++ x", b"..", b".", b"", b"d/", b"d/..", b"./x", b"...",
             b"a/...b", b"x", same + b"a" * 45, same + b"b" * 45]
    etc_x = os.path.lexists("/etc/x")
    for ns, minor in ((b"C", 1), (b"A", 0)):
        ordered = sorted(paths)
        cut = {p: (b"_tinyzim_%d_" % ordered.index(p) + p)[:255]
               for p in paths if p.startswith(same)}
        names_case(t, "the hostile paths in %s" % ns.decode(), paths, {
            b"../x": b"_tinyzim_#_x",
            b"/etc/x": b"_tinyzim_#_x",
            b"a/../../x": b"a/_tinyzim_#_x",
            b"a//b": b"a/_tinyzim_#_b",
            b"C++": b"_tinyzim_#_C++",
            b"..": b"_tinyzim_#_..",
            b".": b"_tinyzim_#_.",
            b"": b"_tinyzim_#_",
            b"d/": b"d/_tinyzim_#_",
            b"d/..": b"d/_tinyzim_#_..",
            b"./x": b"_tinyzim_#_x",
            **cut}, ns, minor=minor)
    t.equal("/etc/x exists", os.path.lexists("/etc/x"), etc_x)


def test_long_names(t):
    long_folder = b"f" * 300
    deep = b"d/" * 3000 + b"end"
    umlauts = U_UMLAUT * 150 + b".html"
    room = 255 - len("_tinyzim_0_") - len(".html")
    names_case(t, "a part of 255 bytes", [b"n" * 255, b"g" * 255 + b"/x"], {})
    names_case(t, "a folder of 300 bytes",
               [long_folder + b"/x", long_folder + b"/y"],
               {long_folder + b"/x": b"_tinyzim_#_x",
                long_folder + b"/y": b"_tinyzim_#_y"})
    names_case(t, "3000 folders", [deep],
               {deep: b"d/" * 512 + b"_tinyzim_#_end"})
    names_case(t, "a long name with an extension", [umlauts],
               {umlauts: b"_tinyzim_#_" + U_UMLAUT * (room // 2) + b".html"})


def test_reserved_names(t):
    names_case(t, "the names of the tool",
               [NAMES, REDIRECTS, b"_tinyzim_3_x", b"../x", b"_tinyzim_f/y",
                b"_tinyzim"],
               {NAMES: b"_tinyzim_#_" + NAMES,
                REDIRECTS: b"_tinyzim_#_" + REDIRECTS,
                b"_tinyzim_3_x": b"_tinyzim_#__tinyzim_3_x",
                b"_tinyzim_f/y": b"_tinyzim_#_y",
                b"../x": b"_tinyzim_#_x"})


def test_folders_and_files(t):
    names_case(t, "a file with the name of a folder, on each level",
               [b"a", b"a!", b"a/b", b"a/b c", b"a/b/c", b"a/b/c/d", b"a0",
                b"ab", b"ab/c"],
               {b"a": b"_tinyzim_#_a", b"a/b": b"a/_tinyzim_#_b",
                b"a/b/c": b"a/b/_tinyzim_#_c", b"ab": b"_tinyzim_#_ab"})
    names_case(t, "bytes that ls escapes",
               [b"tab\there", b"line\nend", b"back\\slash", b"\xff\xfe",
                b"../new\nline"],
               {b"../new\nline": b"_tinyzim_#_new\nline"})


def test_namespaces(t):
    entries = [(ns, b"same", b"content " + ns)
               for ns in (b"-", b"A", b"B", b"I", b"J", b"M", b"U", b"X")]
    case = t.new_case("the old namespaces")
    case.run(case.save(made(entries, minor=0)))
    case.check_files({ns + b"/same": sha(b"content " + ns)
                      for ns in OLD_USER_NAMESPACES})
    case = t.new_case("the new namespaces")
    case.run(case.save(made(entries + [(b"C", b"same", b"content C")])))
    case.check_files({b"same": sha(b"content C")})


def test_redirects(t):
    case = t.new_case("the redirects")
    entries = [
        content(b"C", b"D", b"", 0, 0),
        redirect(b"C", b"D/E", 0),
        content(b"C", b"F", b"", 0, 1),
        content(b"C", b"F/G", b"", 0, 2),
        redirect(b"C", b"chain", 5),
        redirect(b"C", b"chain-2\t", 2),
        redirect(b"C", b"loop", 7),
        redirect(b"C", b"loop-2", 6),
        redirect(b"C", b"meta", 9),
        content(b"M", b"Title", b"", 0, 3),
        redirect(b"W", b"mainPage", 0),
        deprecated(b"Z"),
    ]
    stdout = case.run(case.save(archive(
        entries, [cluster([b"D", b"F", b"G", b"T"])])))
    case.check_files({b"D": sha(b"D"), b"_tinyzim_2_F": sha(b"F"),
                      b"F/G": sha(b"G")})
    t.equal("the names with redirects", case.list(NAMES),
            [(b"C", b"F", b"_tinyzim_2_F")])
    t.equal("the list of redirects", case.list(REDIRECTS), [
        (b"C", b"D/E", b"C", b"D", b"D"),
        (b"C", b"chain", b"C", b"chain-2\t", b"_tinyzim_2_F"),
        (b"C", b"chain-2\t", b"C", b"F", b"_tinyzim_2_F"),
        (b"C", b"loop", b"C", b"loop-2", b""),
        (b"C", b"loop-2", b"C", b"loop", b""),
        (b"C", b"meta", b"M", b"Title", b""),
        (b"W", b"mainPage", b"C", b"D", b"D"),
    ])
    t.equal("stdout", stdout, b"files 3\nchanged names 1\nredirects 7\n")


def test_contents(t):
    blobs = [b"", bytes(range(256)) * 1000, b"not used", b"shared " * 30000,
             b"end"]
    places = [(1, 4), (0, 3), (0, 1), (0, 3), (1, 0), (0, 3), (0, 0)]
    for kind in (NONE, XZ, ZSTD):
        case = t.new_case("the contents with the compression %d" % kind)
        entries = [content(b"C", b"p%d" % i, b"", c, b)
                   for i, (c, b) in enumerate(places)]
        case.run(case.save(archive(entries, [cluster(blobs, kind)] * 2)))
        case.check_files({b"p%d" % i: sha(blobs[b])
                          for i, (_, b) in enumerate(places)})
    case = t.new_case("an archive with no entry")
    case.run(case.save(archive([], [])))
    case.check_files({})


def test_defects(t):
    entries = [content(b"C", b"b", b"", 0, 0), content(b"C", b"a", b"", 0, 1)]
    for name, order in (("not in order", (0, 1)), ("two times", (1, 1))):
        case = t.new_case("the paths %s" % name)
        case.run(case.save(archive([entries[i] for i in order],
                                   [cluster([b"1", b"2"])])), (2,),
                 b"the path pointer list is not in order")
        t.equal("a folder after a defect", os.path.exists(case.out), False)
    case = t.new_case("a blob that is not in the cluster")
    case.run(case.save(archive([content(b"C", b"a", b"", 0, 5)],
                               [cluster([b"1"])])), (2,), b"the cluster 0")
    blob = b"".join(hashlib.sha256(b"%d" % i).digest() for i in range(6000))
    for kind in (XZ, ZSTD):
        good = made([(b"C", b"a", blob)], kind)
        at = good.index(blob[100000:100016])
        case = t.new_case("a changed byte with the compression %d" % kind)
        case.run(case.save(good[:at] + bytes([good[at] ^ 1]) + good[at + 1:]),
                 (2,), b"the cluster 0")


def test_folder(t):
    data = made([(b"C", b"x", b"X")])
    case = t.new_case("an empty folder")
    os.mkdir(case.out)
    path = case.save(data)
    case.run(path)
    case.check_files({b"x": sha(b"X")})
    case.name = "a folder that is not empty"
    before = tree(case.out)
    case.run(path, (2,), b"it is not empty")
    t.equal("a folder that is not empty", tree(case.out), before)
    case = t.new_case("a file in place of the folder")
    case.save(b"text", "out")
    case.run(case.save(data), (2,), b"cannot use the folder")
    case = t.new_case("a folder with no parent")
    case.out = os.path.join(case.top, "absent", "out")
    case.run(case.save(data), (2,), b"cannot use the folder")
    case = t.new_case("an archive that is absent")
    case.run(os.path.join(case.top, "absent.zim"), (2,), b"open")
    t.equal("a folder with no archive", os.path.exists(case.out), False)
    for args in ((), ("a",), ("a", "b", "c")):
        p = subprocess.run([t.tool, "extract", *args], capture_output=True,
                           timeout=TIMEOUT)
        t.equal("the exit code of a wrong use", p.returncode, 64)


def limit_file_size():
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (1000, 1000))


def test_write_error(t):
    case = t.new_case("a file that the tool cannot write")
    case.run(case.save(made([(b"C", b"large\nfile", b"x" * 100000)])), (2,),
             b"cannot write", preexec_fn=limit_file_size)


def wait_for(path, process):
    end = time.monotonic() + TIMEOUT
    while time.monotonic() < end and process.poll() is None:
        if os.path.exists(path):
            return True
    return False


def test_symbolic_link(t, path, target_name):
    case = t.new_case("a symbolic link in the way of %s" % path.decode())
    outside = os.path.join(case.top, "outside")
    link = os.path.join(case.out, "z")
    os.mkdir(outside)
    count = SMALL_FILES_BEFORE_THE_LINK
    entries = [content(b"C", b"s%05d" % i, b"", 0, i) for i in range(count)]
    entries.append(content(b"C", path, b"", 1, 0))
    data = archive(entries, [cluster([b""] * count), cluster([b"secret"])])
    p = subprocess.Popen([t.tool, "extract", case.save(data), case.out],
                         stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    try:
        started = wait_for(os.path.join(case.out, "s00000"), p)
        p.send_signal(signal.SIGSTOP)
        if not started or os.path.lexists(link):
            t.fail("%s: the test made its link too late" % case.name)
        else:
            os.symlink(os.path.join(outside, target_name), link)
        p.send_signal(signal.SIGCONT)
        err = p.communicate(timeout=TIMEOUT)[1]
    finally:
        if p.poll() is None:
            p.kill()
            p.wait()
    case.check_end(p.returncode, err, (2,))
    t.equal("%s: the files out of the folder" % case.name, tree(outside), {})


def data_files():
    folder = os.environ.get("TINYZIM_DATA")
    if not folder:
        sys.exit("FAIL: TINYZIM_DATA is not set")
    with open(os.path.join(ROOT, "data", "files.txt")) as f:
        lines = [line.split() for line in f
                 if line.strip() and not line.startswith("#")]
    names = ["/".join(line[0].split("/")[-2:]) for line in lines]
    for name in names:
        if not os.path.isfile(os.path.join(folder, name)):
            sys.exit("FAIL: absent: %s; run scripts/get-data.sh" % name)
    return folder, names


def reference(command, path):
    p = subprocess.run([sys.executable, "-B",
                        os.path.join(ROOT, "ref", "zimref.py"), command, path],
                       capture_output=True, check=True)
    return p.stdout


def has_new_namespaces(path):
    fields = dict(line.split(b" ", 1)
                  for line in reference("info", path).splitlines())
    return (int(fields[b"majorVersion"]), int(fields[b"minorVersion"])) >= (6, 1)


def test_valid_file(t, folder, name):
    case = t.new_case(name)
    path = os.path.join(folder, name)
    new = has_new_namespaces(path)
    user = (b"C",) if new else OLD_USER_NAMESPACES
    case.run(path)
    changed = {(ns, p): new_path for ns, p, new_path in case.list(NAMES)}
    dump = [row for row in rows(reference("dump", path)) if row[0] in user]
    expected = {}
    for ns, p, _, digest in dump:
        usual = p if new else ns + b"/" + p
        expected[changed.get((ns, p), usual)] = digest.decode()
    t.equal("%s: the number of names" % name, len(expected), len(dump))
    case.check_files(expected)
    listed = case.list(REDIRECTS)
    t.equal("%s: the redirects" % name, [row[:2] for row in listed],
            [row[1:3] for row in rows(reference("list", path))
             if row[4].startswith(b"-> ")])
    for row in listed:
        if row[4] and row[4] not in expected:
            t.fail("%s: the redirect %r names no file: %r"
                   % (name, row[1], row[4]))
    shutil.rmtree(case.out)
    return len(dump)


def test_data_files(t):
    folder, names = data_files()
    valid = invalid = contents = 0
    for name in names:
        base = os.path.basename(name)
        if base.startswith("invalid."):
            case = t.new_case(name)
            case.run(os.path.join(folder, name), (0, 1, 2),
                     timeout=INVALID_FILE_TIMEOUT)
            invalid += 1
        elif not base.endswith(".embedded.multi"):
            contents += test_valid_file(t, folder, name)
            valid += 1
    if not valid or not invalid or not contents:
        t.fail("%d valid files, %d invalid files, %d contents"
               % (valid, invalid, contents))
    return ("%d contents of %d valid files, each one file with the sha256 of "
            "zimref.py dump; %d invalid files end with exit code 0, 1, or 2"
            % (contents, valid, invalid))


def main(argv):
    if len(argv) != 2 or not os.access(argv[1], os.X_OK):
        print("usage: tests/check-extract.py <tinyzim program>",
              file=sys.stderr)
        return 1
    tmp = tempfile.mkdtemp(prefix="check-extract-")
    t = Test(argv[1], tmp)
    try:
        test_hostile_paths(t)
        test_long_names(t)
        test_reserved_names(t)
        test_folders_and_files(t)
        test_namespaces(t)
        test_redirects(t)
        test_contents(t)
        test_defects(t)
        test_folder(t)
        test_write_error(t)
        test_symbolic_link(t, b"z", "new")
        test_symbolic_link(t, b"z/x", "")
        summary = test_data_files(t)
    finally:
        shutil.rmtree(tmp)
    if t.fails:
        print("check-extract: FAIL: %d failures" % t.fails, file=sys.stderr)
        return 1
    print("check-extract: ok: %d cases; %s" % (t.cases, summary))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
