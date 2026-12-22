#!/usr/bin/env python3
import hashlib
import os
import random
import re
import struct
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
TESTS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(TESTS)
sys.path.insert(0, TESTS)
sys.path.insert(0, os.path.join(ROOT, "ref"))
import zimref  # noqa: E402
import mkzim  # noqa: E402
from mkzim import NONE, XZ, ZSTD, archive, cluster, content  # noqa: E402

HEADER_LIST = os.path.join(ROOT, "data", "files-carry-on.txt")
GET_HEADER = "DATA_LIST_NAME=files-carry-on.txt scripts/get-data.sh"
STRING_LENGTHS = (1, 127, 128, 129)
SEED = 530
MUTATIONS = 300
TIMEOUT = 600


class Failure(Exception):
    pass


def save(folder, name, data):
    path = os.path.join(folder, name)
    with open(path, "wb") as f:
        f.write(data)
    return path


def redirect(ns, path, target):
    return (0xFFFF).to_bytes(2, "little") + b"\0" + ns + bytes(4) \
        + target.to_bytes(4, "little") + path + b"\0\0"


def build(entries, clusters, main=None, **more):
    ordered = sorted(entries, key=lambda e: (e[0], e[1]))
    number = {(ns, path): i for i, (ns, path, _) in enumerate(ordered)}
    blobs = []
    for ns, path, what in ordered:
        if what[0] == "to":
            blobs.append(redirect(ns, path, number[what[1]]))
        else:
            blobs.append(content(ns, path, what[1], what[2], what[3]))
    if main is not None:
        more["main"] = number[main]
    return archive(blobs, clusters, **more)


def at(cluster_number, blob, title=b""):
    return ("at", title, cluster_number, blob)


def to(ns, path):
    return ("to", (ns, path))


def make_fixtures(folder):
    rng = random.Random(SEED)
    page = b"<html><body>the page</body></html>" * 40
    big = rng.randbytes(3 * 1024 * 1024 // 2)
    bigxz = bytes(rng.choices(b"abcdefgh \n", k=5 * 1024 * 1024 // 4))
    for name, data in (("page.bin", page), ("big.bin", big),
                       ("bigxz.bin", bigxz)):
        save(folder, name, data)

    entries = [
        (b"C", b"badblob", at(0, 9)),
        (b"C", b"big", at(1, 1)),
        (b"C", b"bigxz", at(2, 1)),
        (b"C", b"empty", at(0, 0)),
        (b"C", b"loop1", to(b"C", b"loop2")),
        (b"C", b"loop2", to(b"C", b"loop1")),
        (b"C", b"page", at(0, 1, b"The page")),
        (b"C", b"redirect", to(b"C", b"page")),
        (b"C", b"redirect2", to(b"C", b"redirect")),
        (b"C", b"tail", at(1, 2)),
        (b"M", b"Title", at(0, 2)),
        (b"W", b"mainPage", to(b"C", b"page")),
    ]
    clusters = [
        cluster([b"", page, b"Test archive title"], NONE),
        cluster([b"before" * 1000, big, b"after"], ZSTD),
        cluster([b"before" * 1000, bigxz], XZ),
    ]
    save(folder, "new.zim",
         build(entries, clusters, main=(b"C", b"redirect")))

    one = [(b"C", b"page", at(0, 0))]
    save(folder, "nomain.zim", build(one, [cluster([page])]))
    save(folder, "wmain.zim",
         build(one + [(b"W", b"mainPage", to(b"C", b"page"))],
               [cluster([page])]))

    old = [(b"A", b"page", at(0, 0)),
           (b"A", b"redirect", to(b"A", b"page")),
           (b"I", b"image", at(0, 1))]
    save(folder, "old.zim",
         build(old, [cluster([page, b"image"])], main=(b"A", b"page"),
               major=5, minor=0))

    blobs = [b"x"] * 9000
    large = {b"edge": 8191, b"next": 8192, b"tail": 8999}
    for name, number in large.items():
        blobs[number] = rng.randbytes(1024 * 1024 + number)
        save(folder, name.decode() + ".bin", blobs[number])
    save(folder, "many.zim",
         build([(b"C", name, at(0, number)) for name, number in large.items()],
               [cluster(blobs, ZSTD)]))

    one = [(b"C", b"a", at(0, 0))]
    size = 200000
    before = build(one, [cluster([rng.randbytes(size)])])
    old_end = struct.pack("<II", 8, 8 + size)
    if before.count(old_end) != 1:
        raise Failure("the blob offsets of before.zim are not unique")
    save(folder, "before.zim", before)
    save(folder, "after.zim",
         before.replace(old_end, struct.pack("<II", 8, 8 + 100)))

    whole = cluster([rng.randbytes(1024 * 1024)], ZSTD)
    save(folder, "cut.zim", build(one, [whole[:len(whole) // 2]]))
    save(folder, "checksum.zim",
         build(one, [whole[:-1] + bytes([whole[-1] ^ 1])]))


def with_mime(data, mime):
    old, new = b"text/html\0\0", mime + b"\0\0"
    shift = len(new) - len(old)
    out = bytearray(data[:-16])
    if out[80:80 + len(old)] != old:
        raise Failure("the MIME type list of mkzim is not at 80")
    entries, clusters = struct.unpack_from("<II", out, 24)
    path_list, title_list, cluster_list = struct.unpack_from("<QQQ", out, 32)
    if title_list != mkzim.NO_TITLE_LIST:
        raise Failure("with_mime reads no title pointer list")
    for start, count in ((path_list, entries), (cluster_list, clusters)):
        pointers = struct.unpack_from("<%dQ" % count, out, start)
        struct.pack_into("<%dQ" % count, out, start,
                         *(p + shift for p in pointers))
    struct.pack_into("<Q", out, 32, path_list + shift)
    struct.pack_into("<Q", out, 48, cluster_list + shift)
    struct.pack_into("<Q", out, 72, len(out) + shift)
    out[80:80 + len(old)] = new
    return mkzim.new_md5(bytes(out) + bytes(16))


def make_string_fixtures(folder):
    for n in STRING_LENGTHS:
        path = b"p" * n
        entries = [(b"C", path, at(0, 0, b"t" * n)),
                   (b"M", b"Title", at(0, 1))]
        data = build(entries, [cluster([b"content", b"T" * n])],
                     main=(b"C", path))
        save(folder, "strings%d.zim" % n, with_mime(data, b"m" * n))
    save(folder, "emptytitle.zim",
         build([(b"M", b"Title", at(0, 0))], [cluster([b""])]))


def header_of_carry_on():
    data = os.environ.get("TINYZIM_DATA")
    if not data or not os.path.isdir(data):
        raise Failure("TINYZIM_DATA is not set or is not a folder. Set it to "
                      "the folder of the test files, and run " + GET_HEADER)
    with open(HEADER_LIST, encoding="utf-8") as f:
        address, expected, _ = f.read().split()
    path = os.path.join(data, "shim", "czim.h")
    if not os.path.isfile(path):
        raise Failure("absent: %s; run %s" % (path, GET_HEADER))
    with open(path, "rb") as f:
        header = f.read()
    found = hashlib.sha256(header).hexdigest()
    if found != expected:
        raise Failure("%s has the sha256 %s. The czim.h of %s has the sha256 "
                      "%s; run %s"
                      % (path, found, address, expected, GET_HEADER))
    return header


def copy_header(destination):
    header = header_of_carry_on()
    if os.path.isfile(destination):
        with open(destination, "rb") as f:
            if f.read() == header:
                return
    os.makedirs(os.path.dirname(destination), exist_ok=True)
    with open(destination, "wb") as f:
        f.write(header)


def functions_of_header():
    text = header_of_carry_on().decode()
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    return set(re.findall(r"\b(czim_\w+)\s*\(", text))


def run(program, *args):
    env = dict(os.environ, UBSAN_OPTIONS="halt_on_error=1")
    p = subprocess.run([program, *args], capture_output=True, env=env,
                       timeout=TIMEOUT)
    if p.returncode != 0 or b"Sanitizer" in p.stderr \
            or b"runtime error" in p.stderr:
        raise Failure("%s %s: exit code %d\n%s" % (
            program, " ".join(args[:3]), p.returncode,
            p.stderr.decode(errors="replace")[:4000]))
    return p.stdout.decode()


def sample_files():
    data = os.environ.get("TINYZIM_DATA")
    if not data or not os.path.isdir(data):
        raise Failure("TINYZIM_DATA is not set or is not a folder. Set it to "
                      "the folder of the test files, and run "
                      "scripts/get-data.sh.")
    valid, invalid = [], []
    with open(os.path.join(ROOT, "data", "files.txt"), encoding="utf-8") as f:
        for line in f:
            if not line.strip() or line.startswith("#"):
                continue
            rel = "/".join(line.split()[0].split("/")[-2:])
            path = os.path.join(data, rel)
            if not os.path.isfile(path):
                raise Failure("absent: %s; run scripts/get-data.sh" % path)
            name = os.path.basename(rel)
            if name.endswith(".embedded.multi"):
                continue
            (invalid if name.startswith("invalid.") else valid).append(
                (rel, path))
    if not valid:
        raise Failure("no valid file in data/files.txt")
    return valid, invalid


class Expected:
    def __init__(self, path):
        self.source = zimref.open_source(path)
        self.zim = zimref.Archive(self.source)
        self.new = self.zim.h("majorVersion") == 6 \
            and self.zim.h("minorVersion") >= 1
        self.entries = list(self.zim.entries())
        self.named = {(e.namespace, e.path): e for e in self.entries
                      if e.mime not in zimref.DEPRECATED}
        self.clusters = {}

    def close(self):
        self.source.close()

    def resolve(self, entry):
        for _ in range(65):
            if entry.mime != zimref.REDIRECT:
                return None if entry.mime in zimref.DEPRECATED else entry
            entry = self.entries[entry.target]
        return None

    def user_path(self, entry):
        return entry.path if self.new else entry.namespace + b"/" + entry.path

    def blob(self, entry):
        if entry.cluster not in self.clusters:
            self.clusters[entry.cluster] = self.zim.cluster(entry.cluster)
        return self.clusters[entry.cluster][entry.blob]

    def user_entries(self):
        return [e for e in self.entries
                if not self.new or e.namespace == b"C"]

    def records(self):
        title = self.named.get((b"M", b"Title"))
        title = None if title is None else self.resolve(title)
        main = self.zim.h("mainPage")
        main = self.entries[main] if main != 0xFFFFFFFF \
            else self.named.get((b"W", b"mainPage")) if self.new else None
        main = None if main is None else self.resolve(main)
        if main is not None and self.new and main.namespace != b"C":
            main = None
        uuid = self.zim.h("uuid").hex()
        fields = [
            "-".join((uuid[:8], uuid[8:12], uuid[12:16], uuid[16:20],
                      uuid[20:])).encode(),
            str(self.source.size).encode(),
            str(len(self.user_entries())).encode(),
            b"0" if title is None else b"1",
            b"" if title is None else self.blob(title),
            b"0" if main is None else b"1",
            b"" if main is None else self.user_path(main),
        ]
        paths = []
        for entry in self.user_entries():
            if entry.mime in zimref.DEPRECATED:
                continue
            target = self.resolve(entry)
            if target is None or (self.new and target.namespace != b"C"):
                continue
            data = self.blob(target)
            paths.append(self.user_path(entry))
            fields += [paths[-1], self.user_path(target), target.title,
                       self.zim.mimes()[target.mime], str(len(data)).encode(),
                       hashlib.sha256(data).hexdigest().encode()]
        return b"".join(f + b"\0" for f in fields), paths


def compare_samples(programs, valid, folder):
    total, walk_paths = 0, {}
    for rel, path in valid:
        expected = Expected(path)
        try:
            records, paths = expected.records()
        finally:
            expected.close()
        if not paths:
            raise Failure("no entry to compare in %s" % rel)
        walk_paths[rel] = paths
        records_path = save(folder, "records", records)
        opened = [path]
        if path.endswith(".zimaa"):
            opened.append(path[:-2])
        for program in programs:
            for name in opened:
                out = run(program, "compare", name, records_path)
                if out != "compared %d\n" % len(paths):
                    raise Failure("%s: %r, expected %d entries"
                                  % (name, out, len(paths)))
        total += len(paths)
        print("check-carry-on: %s: %d entries equal to zimref.py%s"
              % (rel, len(paths),
                 ", also by the logical path" if len(opened) > 1 else ""))
    return total, walk_paths


def walk(program, list_path, archives):
    out = run(program, "walk", list_path, *archives)
    found = re.fullmatch(r"walked (\d+) archives, opened (\d+) items\n", out)
    if found is None or int(found[1]) != len(archives):
        raise Failure("walk: %r, expected %d archives" % (out, len(archives)))
    return int(found[2])


def walk_bad_files(program, invalid, walk_paths, folder):
    opened_invalid = 0
    for rel, path in invalid:
        paths = walk_paths[os.path.dirname(rel) + "/small.zim"]
        list_path = save(folder, "paths", b"".join(p + b"\0" for p in paths))
        opened_invalid += walk(program, list_path, [path])

    rng = random.Random(SEED)
    paths = [b"badblob", b"big", b"empty", b"loop1", b"page", b"redirect2",
             b"tail"]
    list_path = save(folder, "paths", b"".join(p + b"\0" for p in paths))
    entries = [(b"C", p, at(0, i)) for i, p in enumerate((b"big", b"empty",
                                                          b"page"))]
    entries += [(b"C", b"redirect2", to(b"C", b"page")),
                (b"C", b"tail", at(1, 1)), (b"M", b"Title", at(1, 0))]
    base = build(entries,
                 [cluster([rng.randbytes(200000), b"", b"page" * 100], ZSTD),
                  cluster([b"Title", b"tail" * 100])],
                 main=(b"C", b"page"), titles=list(range(len(entries))))
    changed = []
    for i in range(MUTATIONS):
        data = bytearray(base)
        for _ in range(rng.randint(1, 4)):
            where = rng.randrange(len(data) if i % 2 else 700)
            data[where % len(data)] ^= rng.randint(1, 255)
        changed.append(save(folder, "changed%d.zim" % i, data))
    opened_changed = walk(program, list_path, changed)
    if not opened_invalid or not opened_changed:
        raise Failure("walk: no item of a bad file was opened")
    return len(invalid), opened_invalid, len(changed), opened_changed


def main(argv):
    if len(argv) == 3 and argv[1] == "--header":
        copy_header(argv[2])
        return 0
    if len(argv) != 3:
        print("usage: check-carry-on.py <test_czim> <test_czim with the "
              "sanitizers>", file=sys.stderr)
        return 1
    programs = argv[1:]
    functions = functions_of_header()
    valid, invalid = sample_files()
    with tempfile.TemporaryDirectory() as folder:
        make_fixtures(folder)
        make_string_fixtures(folder)
        for program in programs:
            out = run(program, "cases", folder)
            called = {line.split()[1] for line in out.splitlines()
                      if line.startswith("called ")}
            if called != functions:
                raise Failure("%s: not called: %s; not in czim.h: %s" % (
                    program, sorted(functions - called),
                    sorted(called - functions)))
            for line in out.splitlines():
                if not line.startswith("called "):
                    print("check-carry-on: " + line)
            print("check-carry-on: %s: the cases pass; %d of %d functions of "
                  "czim.h called" % (program, len(called), len(functions)))
        total, walk_paths = compare_samples(programs, valid, folder)
        bad = walk_bad_files(programs[1], invalid, walk_paths, folder)
    print("check-carry-on: ok: %d entries of %d valid sample files; with no "
          "sanitizer report, %d invalid sample files (%d items opened) and %d "
          "changed archives (%d items opened)" % ((total, len(valid)) + bad))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv))
    except (Failure, zimref.ZimError, subprocess.TimeoutExpired) as error:
        print("check-carry-on: FAIL: %s" % error, file=sys.stderr)
        sys.exit(1)
