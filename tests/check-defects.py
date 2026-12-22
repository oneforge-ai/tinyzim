#!/usr/bin/env python3
"""The tests of the defects that the review found.

Usage: python3 tests/check-defects.py <folder of the test programs> [<case>...]

The folder has the sanitizer build of tinyzim, tz-list, tz-lists,
tz-articles, tz-dump, tz-clusters, and test_handles (build/asan). With no
<case>, each case runs. tests/mkzim.py makes each archive in a temporary
folder; no case needs $TINYZIM_DATA. The cases:

  d1           The checksum at the end of a compressed stream. For XZ blobs
               of 65490 to 65501 bytes and Zstandard blobs of 65512 to 65521
               bytes, with one changed byte: "cat", "check" (with the MD5 of
               the changed bytes), tz_content, and the cluster reader fail.
               With no change, each of them gives the correct bytes. The
               sizes put the checksum around the end of the first block of
               65536 compressed bytes that the library reads. Also: a stream
               that is cut in its checksum fails; data after the last blob
               does not.
  d2           A deprecated entry hides no other entry. For a list of 20
               entries (and of 21) with one deprecated entry at each
               position in turn, and for random lists with more deprecated
               entries, tz_find_path, tz_find_title_prefix,
               tz_find_article_prefix, and tz_list_prefix give the result of
               a linear scan of the entries that are not deprecated.
  d4           "tinyzim info" on a pipe with no writer ends in less than 2 s
               with exit code 2, also when the pipe is a chunk.
  d5           A chunk that exists and that open refuses: exit code 2. A
               chunk that is absent is still the end of the archive.
  name         A path that looks like a chunk opens as one file when the
               first chunk does not exist, and only then.
  mimelistpos  "check" fails when mimeListPos is not 80.
  mainpage     "check" fails when mainPage is entryCount or more, and not
               0xffffffff.
  cluster      "check" fails when a cluster that no entry uses does not open.
  handles      test_handles: a list and a cluster reader can be closed after
               the archive, and the files have FD_CLOEXEC.

For the three cases of check, "tinyzim info" and "tinyzim ls" still read the
file: tz_open does not refuse it.

Exit codes: 0 when each case passes; 1 when a case fails, or for a bad
command line. Each program must end within 20 s with no sanitizer report,
and with one line on stderr for the exit code 2.
"""
import concurrent.futures
import hashlib
import os
import random
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True  # no tests/__pycache__ in the repository
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mkzim  # noqa: E402
from mkzim import NONE, XZ, ZSTD, archive, cluster, content, deprecated  # noqa: E402

TIMEOUT = 20
SEED = 440
V1 = b"listing/titleOrdered/v1"


class Test:
    def __init__(self, tools, tmp):
        self.tools, self.tmp = tools, tmp
        self.fails = 0

    def fail(self, text):
        self.fails += 1
        if self.fails <= 10:
            print("FAIL: %s" % text, file=sys.stderr)

    def path(self, name):
        return os.path.join(self.tmp, name)

    def save(self, name, data):
        with open(self.path(name), "wb") as f:
            f.write(data)
        return self.path(name)

    def run(self, what, tool, *args, stdin=b"", code=None, says=b""):
        """Runs a program. Checks its exit code, and for the exit code 2
        that stderr is one line with the text says. Gives stdout, or None
        after a failure."""
        try:
            p = subprocess.run([os.path.join(self.tools, tool), *args],
                               input=stdin, capture_output=True,
                               timeout=TIMEOUT)
        except subprocess.TimeoutExpired:
            self.fail("%s: %s: no end in %d s" % (what, tool, TIMEOUT))
            return None
        err = p.stderr
        ok = code is None or p.returncode == code
        if b"Sanitizer" in err or b"runtime error" in err:
            ok = False
        if code == 2 and (err.count(b"\n") != 1 or says not in err):
            ok = False
        if code == 0 and err:
            ok = False
        if not ok:
            self.fail("%s: %s %s: exit code %d, expected %s%s; stderr: %r"
                      % (what, tool, args[0], p.returncode, code,
                         " with %r" % says.decode() if says else "",
                         err[:300]))
            return None
        return p.stdout


def small(**more):
    """Three entries in one cluster with no compression."""
    c = mkzim.cluster([b"AAA", b"BBB", b"CCC"])
    entries = [content(b"C", p, b"", 0, i) for i, p in enumerate((b"a", b"b", b"c"))]
    return archive(entries, [c] + more.pop("clusters", []), [0, 1, 2], **more)


def one_blob(stream, kind):
    return archive([content(b"C", b"a", b"", 0, 0)],
                   [bytes([kind]) + stream], [0])


# ------------------------------------------------------------ d1

def d1_file(t, kind, size, data):
    name = "%s blob of %d bytes" % ("XZ" if kind == XZ else "Zstandard", size)
    blob = data[:size]
    good = cluster([blob], kind)[1:]
    at = good.find(blob[1000:1016])
    if at < 0:
        t.fail("%s: the blob is not in the stream" % name)
        return
    bad = bytearray(good)
    bad[at] ^= 1
    line = b"C\ta\t%d\t%s\n" % (size, hashlib.sha256(blob).hexdigest().encode())
    f = t.save("d1-%d-%d-good.zim" % (kind, size), one_blob(good, kind))
    if t.run(name, "tinyzim", "cat", f, "C/a", code=0) not in (blob, None):
        t.fail("%s: cat gives different bytes" % name)
    for tool, args in (("tz-dump", ("dump-buf", f)),
                       ("tz-clusters", ("dump", f, "4096"))):
        if t.run(name, tool, *args, code=0) not in (line, None):
            t.fail("%s: %s gives different bytes" % (name, tool))
    t.run(name, "tinyzim", "check", f, code=0)
    # The MD5 is of the changed bytes: only the checksum of the stream can
    # find the change.
    for what, stream in (("one changed byte", bytes(bad)),
                         ("cut in the checksum", good[:-1])):
        f = t.save("d1-%d-%d-bad.zim" % (kind, size), one_blob(stream, kind))
        text = "%s, %s" % (name, what)
        t.run(text, "tinyzim", "cat", f, "C/a", code=2, says=b"the content")
        t.run(text, "tinyzim", "check", f, code=2, says=b"the content")
        t.run(text, "tz-dump", "dump-buf", f, code=2)
        t.run(text, "tz-clusters", "dump", f, "4096", code=2)


def case_d1(t):
    data = random.Random(SEED).randbytes(200000)
    sizes = [(XZ, n) for n in range(65490, 65502)]
    sizes += [(ZSTD, n) for n in range(65512, 65522)]
    with concurrent.futures.ThreadPoolExecutor(8) as pool:
        list(pool.map(lambda s: d1_file(t, s[0], s[1], data), sizes))
    for kind in (XZ, ZSTD):
        # 100000 bytes after the last blob: more than one block.
        c = cluster([b"first", b"last"], kind, after=data[:100000])
        f = t.save("d1-after.zim", archive(
            [content(b"C", b"a", b"", 0, 0), content(b"C", b"b", b"", 0, 1)],
            [c], [0, 1]))
        for path, want in (("C/a", b"first"), ("C/b", b"last")):
            if t.run("data after the last blob", "tinyzim", "cat", f, path,
                     code=0) not in (want, None):
                t.fail("data after the last blob: cat gives different bytes")
        t.run("data after the last blob", "tz-clusters", "dump", f, "3", code=0)
        # A cluster with no blob: the cluster reader reads the checksum too.
        for cut, code in ((0, 0), (1, 2)):
            c = cluster([], kind)
            f = t.save("d1-empty.zim", archive([], [c[:len(c) - cut]], []))
            t.run("a cluster with no blob, cut by %d" % cut, "tz-clusters",
                  "dump", f, "4096", code=code)
    return "%d blobs with one changed byte" % len(sizes)


# ------------------------------------------------------------ d2

def d2_list(t, name, live, holes, counts):
    """Compares the four searches with a linear scan. live: the number of
    entries that are not deprecated; holes: for each deprecated entry, its
    position in the path list, and in the lists of titles."""
    rng = random.Random(live)
    # Titles with common prefixes: 4 for each first letter. The order of
    # the titles is not the order of the paths.
    titles = [b"%c%d" % (98 + i // 4, 2 * (i % 4) + 1) for i in range(live)]
    rng.shuffle(titles)
    rows = [(b"p%02d" % (2 * i), title) for i, title in enumerate(titles)]
    total = live + len(holes)
    paths = list(rows)
    for at in sorted(holes):
        paths.insert(at, None)
    order = sorted((i for i in range(total) if paths[i]),
                   key=lambda i: paths[i][1])
    dead = [i for i in range(total) if not paths[i]]
    for at, i in zip(sorted(holes), dead):
        order.insert(at, i)
    body = cluster([b"x"])

    def entry(i, row):
        if row is None:
            return deprecated(b"CZ"[i % 2:i % 2 + 1], 0xFFFE - i // 2 % 2)
        return content(b"C", row[0], row[1], 0, 0)

    entries = [entry(i, row) for i, row in enumerate(paths)]
    plain = t.save(name + ".zim", archive(entries, [body], order))
    listing = t.save(name + "-v1.zim", archive(
        entries + [content(b"X", V1, b"", 1, 0)],
        [body, cluster([b"".join(i.to_bytes(4, "little") for i in order)])]))
    keys = [b"", b"p", b"zz"]
    for p, title in rows:
        keys += [p, p + b"x", title, title[:1], title + b"0",
                 title[:1] + b"%d" % (int(title[1:]) - 1)]
    keys = sorted(set(keys))
    lines = b"".join(b"C\t%s\n" % k for k in keys)
    spaces = lines + b"B\t\nD\t\nX\t\n"

    # The linear scans.
    def scan_path(k):
        return next((b"%d" % i for i, r in enumerate(paths) if r and r[0] == k),
                    b"not-found")

    def scan_titles(k):
        return [pos for pos, i in enumerate(order)
                if paths[i] and paths[i][1].startswith(k)]

    def compare(what, file, tool, args, stdin, want):
        out = t.run("%s: %s" % (name, what), tool, *args, stdin=stdin, code=0)
        if out is None:
            return
        got = out.split(b"\n")[:-1]
        wrong = [(a, b) for a, b in zip(got, want) if a != b]
        counts[what] = counts.get(what, 0) + len(want)
        if len(got) != len(want) or wrong:
            t.fail("%s: %s: %d of %d answers are not the linear scan, for "
                   "example %r, expected %r" % (name, what, len(wrong),
                                                len(want), *(wrong or [(b"", b"")])[0]))

    none = [b"not-found"] * 3
    first = [scan_titles(k)[:1] for k in keys]
    compare("tz_find_path", plain, "tz-list", ("find-path", plain), spaces,
            [scan_path(k) for k in keys] + none)
    compare("tz_find_title_prefix", plain, "tz-list", ("find-title", plain),
            spaces, [b"C\t" + paths[order[f[0]]][1] if f else b"not-found"
                     for f in first] + none)
    compare("tz_find_article_prefix", listing, "tz-articles", ("find", listing),
            b"".join(k + b"\n" for k in keys),
            [b"%d" % order[f[0]] if f else b"not-found" for f in first])
    ranges = [scan_titles(k) for k in keys]
    ranges = [b"%d %d" % (r[0], r[-1] + 1) if r else b"TZ_ERR_NOT_FOUND"
              for r in ranges]
    compare("tz_list_prefix titles", plain, "tz-lists",
            ("prefix", plain, "titles"), spaces,
            ranges + [b"TZ_ERR_NOT_FOUND"] * 3)
    compare("tz_list_prefix articles", listing, "tz-lists",
            ("prefix", listing, "articles"), lines, ranges)


def case_d2(t):
    lists = [("d2-%d-%d" % (total, at), total - 1, [at])
             for total in (20, 21) for at in range(total)]
    rng = random.Random(SEED)
    for k in range(40):
        live, dead = rng.randrange(1, 25), rng.randrange(0, 25)
        lists.append(("d2-random-%d" % k, live,
                      rng.sample(range(live + dead), dead)))
    counts = {}
    with concurrent.futures.ThreadPoolExecutor(8) as pool:
        list(pool.map(lambda x: d2_list(t, *x, counts), lists))
    # The exception of the header: a namespace that has only deprecated
    # entries, with an empty path or prefix.
    f = t.save("d2-only.zim", archive(
        [content(b"C", b"a", b"", 0, 0), deprecated(b"K"), deprecated(b"K"),
         content(b"M", b"b", b"", 0, 0)], [cluster([b"x"])], [0, 1, 2, 3]))
    for tool, args, want in (
            ("tz-list", ("find-path", f), b"1\nnot-found\nnot-found\n"),
            ("tz-list", ("find-title", f), b"K\t\nnot-found\nnot-found\n"),
            ("tz-lists", ("prefix", f, "titles"),
             b"1 3\nTZ_ERR_NOT_FOUND\nTZ_ERR_NOT_FOUND\n")):
        out = t.run("only deprecated entries", tool, *args,
                    stdin=b"K\t\nL\t\nK\ta\n", code=0)
        if out not in (want, None):
            t.fail("only deprecated entries: %s %s gives %r, expected %r"
                   % (tool, args[0], out, want))
    # find-article with a <max> prints no deprecated entry.
    f = t.save("d2-max.zim", archive(
        [content(b"C", b"a", b"ta", 0, 0), deprecated(b"C"),
         content(b"C", b"c", b"tc", 0, 0), content(b"C", b"d", b"td", 0, 0),
         content(b"X", V1, b"", 1, 0)],
        [cluster([b"x"]), cluster([b"".join(
            i.to_bytes(4, "little") for i in range(4))])]))
    out = t.run("find-article with a <max>", "tinyzim", "find-article", f, "t",
                "2", code=0)
    if out is not None and [x.split(b"\t")[0] for x in out.splitlines()] != [b"0", b"2"]:
        t.fail("find-article with a <max> of 2: %r" % out)
    return "%d lists, %s" % (len(lists), ", ".join(
        "%s %d" % (k, v) for k, v in sorted(counts.items())))


# ------------------------------------------------------------ d4, d5, name

def case_d4(t):
    slow = 0.0
    for name in ("pipe.zim", "pipe.zimaa"):
        os.mkfifo(t.path(name))
        start = time.monotonic()
        try:
            p = subprocess.run([os.path.join(t.tools, "tinyzim"), "info",
                                t.path(name)], capture_output=True, timeout=2)
        except subprocess.TimeoutExpired:
            t.fail("info %s: no end in 2 s" % name)
            continue
        slow = max(slow, time.monotonic() - start)
        if p.returncode != 2 or p.stderr.count(b"\n") != 1:
            t.fail("info %s: exit code %d, expected 2; stderr: %r"
                   % (name, p.returncode, p.stderr[:300]))
    return "at most %.2f s" % slow


def case_d5(t):
    data = small()
    parts = [data[:100], data[100:200], data[200:]]

    def write():
        for c, part in zip("abc", parts):
            t.save("s.zima" + c, part)

    first, second = t.path("s.zimaa"), t.path("s.zimab")
    says = b"cannot open or read a file"
    write()
    t.run("three chunks", "tinyzim", "check", first, code=0)
    os.remove(second)
    if t.run("the chunk ab is absent", "tinyzim", "info", first,
             code=0) is not None:
        out = t.run("the chunk ab is absent", "tinyzim", "info", first, code=0)
        if b"archiveSize 100\n" not in out:
            t.fail("the chunk ab is absent: the archive is not the first chunk")
    os.symlink("s.zimab", second)  # ELOOP, for each user
    for what in ("info", "ls"):
        t.run("the chunk ab is a link to itself", "tinyzim", what, first,
              code=2, says=says)
    os.remove(second)
    done = "a link to itself"
    if os.geteuid() != 0:  # root can read each file
        write()
        os.chmod(second, 0)
        t.run("the chunk ab has the mode 0", "tinyzim", "info", first, code=2,
              says=says)
        done += ", and the mode 0"
    return done


def case_name(t):
    data = small()
    for name, body in (("wiki.zimfr", data), ("wiki.zimab", data),
                       ("embedded.zimfr", b"other bytes" + data)):
        f = t.save(name, body)
        if t.run(name, "tinyzim", "cat", f, "C/b", code=0) not in (b"BBB", None):
            t.fail("%s: cat gives different bytes" % name)
        t.run(name, "tinyzim", "check", f, code=0)
    f = t.save("text.zimfr", b"no archive")
    t.run("text.zimfr", "tinyzim", "info", f, code=2, says=b"not a ZIM archive")
    # With a first chunk, the name is a chunk, and it must be in the set.
    t.save("wiki.zimaa", data)
    t.run("wiki.zimfr with wiki.zimaa", "tinyzim", "info", t.path("wiki.zimfr"),
          code=2, says=b"cannot open or read a file")
    t.run("an absent first chunk", "tinyzim", "info", t.path("none.zimaa"),
          code=2, says=b"cannot open or read a file")
    return "3 names"


# ------------------------------------------------------------ check

def refused(t, what, data, says):
    """check refuses the archive; info and ls do not."""
    f = t.save("check.zim", data)
    t.run(what, "tinyzim", "check", f, code=2, says=says)
    t.run(what, "tinyzim", "info", f, code=0)
    t.run(what, "tinyzim", "ls", f, code=0)


def accepted(t, what, data):
    t.run(what, "tinyzim", "check", t.save("check.zim", data), code=0)


def case_mimelistpos(t):
    data = small()
    accepted(t, "mimeListPos 80", data)
    for pos in (81, 85):
        refused(t, "mimeListPos %d" % pos, mkzim.new_md5(
            data[:56] + pos.to_bytes(8, "little") + data[64:]),
            b"mimeListPos is %d, not 80" % pos)
    return "81 and 85"


def case_mainpage(t):
    for page in (0, 2, mkzim.NO_PAGE):
        accepted(t, "mainPage %d" % page, small(main=page))
    for page in (3, 77, mkzim.NO_PAGE - 1):
        refused(t, "mainPage %d" % page, small(main=page),
                b"mainPage is %d" % page)
    return "3 pages that are not an entry"


def case_cluster(t):
    accepted(t, "a good cluster that no entry uses",
             small(clusters=[cluster([b"x"]), cluster([b"y"], ZSTD)]))
    says = b"the cluster 1, which no entry uses"
    bad = [("the pointer 2^60", dict(pointers=[2 ** 60])),
           ("the compression 15", dict(clusters=[b"\x0f" + b"z" * 40])),
           ("a first offset of 0", dict(clusters=[bytes([NONE]) + bytes(40)])),
           ("a stream that is not Zstandard",
            dict(clusters=[bytes([ZSTD]) + b"z" * 40]))]
    for what, more in bad:
        refused(t, "a cluster that no entry uses: " + what, small(**more), says)
    # Also when a cluster that an entry uses is after it.
    good = cluster([b"AAA"])
    refused(t, "a bad cluster before a good cluster", archive(
        [content(b"C", b"a", b"", 1, 0)], [b"\x0f" + b"z" * 40, good], [0]),
        b"the cluster 0, which no entry uses")
    return "%d defects" % (len(bad) + 1)


def case_handles(t):
    entries = [content(b"C", b"a", b"", 0, 0)]
    files = [t.save("h%d.zim" % kind, archive(entries, [cluster([b"AAA"], kind)], [0]))
             for kind in (NONE, XZ, ZSTD)]
    data = small()
    files.append(t.save("h.zimaa", data[:100]))
    t.save("h.zimab", data[100:])
    t.run("handles", "test_handles", *files, code=0)
    return "%d archives" % len(files)


CASES = {"d1": case_d1, "d2": case_d2, "d4": case_d4, "d5": case_d5,
         "name": case_name, "mimelistpos": case_mimelistpos,
         "mainpage": case_mainpage, "cluster": case_cluster,
         "handles": case_handles}


def main(argv):
    names = argv[2:] or list(CASES)
    if len(argv) < 2 or not os.path.isdir(argv[1]) or set(names) - set(CASES):
        print("usage: tests/check-defects.py <folder of the test programs> "
              "[%s]..." % "|".join(CASES), file=sys.stderr)
        return 1
    failed = []
    for name in names:
        with tempfile.TemporaryDirectory() as tmp:
            t = Test(os.path.abspath(argv[1]), tmp)
            text = CASES[name](t)
        if t.fails:
            failed.append(name)
            print("check-defects: %s: FAIL: %d failed" % (name, t.fails),
                  file=sys.stderr)
        else:
            print("check-defects: %s: ok: %s" % (name, text))
    if failed:
        print("check-defects: FAIL: %s" % " ".join(failed), file=sys.stderr)
        return 1
    print("check-defects: ok: %d cases" % len(names))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
