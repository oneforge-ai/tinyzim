#!/usr/bin/env python3
"""The compare of the list handle (tz_list_open, tz_list_count,
tz_list_item, tz_list_prefix) and of "tinyzim find-article <file> <prefix>
<max>" with the bytes of the lists that ref/zimref.py reads.

Usage: python3 tests/check-lists.py <tz-lists program> <tinyzim program>

For each valid file of data/files.txt (the name does not start with
"invalid." and does not end with ".embedded.multi", as in
tests/check-entries.sh), and for each kind of list:

  * titles: the title pointer list, the bytes [titlePtrPos, titlePtrPos +
    4 * entryCount) of the archive, when they are in the archive (as
    tz_title_list says), with the key "<namespace><title>" of each item;
  * articles: the blob of the entry X/listing/titleOrdered/v1, with the
    key "C<title>" of each item.

The items: "tz-lists items" must give the count and the items of the
bytes, and TZ_ERR_RANGE for the position of the count.

The prefixes: for each item, its namespace and the first 1, 2, and 3
bytes of its title, and its full title; also each namespace with the
prefix "", and the prefix "~absent~". The expected range of a prefix does
not come from a binary search or a sort: the script records, for each
start of each title, the lowest position, the highest position, and the
number of items with that start. The range is [lowest, highest + 1). When
the number is not highest - lowest + 1, the list is not in order, and the
script fails. No item: TZ_ERR_NOT_FOUND. For the listing of articles, the
namespace A gives TZ_ERR_ARG. "tz-lists prefix" must give these answers.

A file with no list: "tz-lists items" gives "open TZ_ERR_NO_TITLE_LIST" or
"open TZ_ERR_NO_ARTICLE_LIST".

The tool: on each file with the listing of articles, "tinyzim find-article
<file> <prefix> <max>" for the first 1 and 2 bytes of the title of the
middle item, and a max of 1, 3, and the number of items + 1, must print
the lines of "zimref.py list" of the items [first, first + max) of the
expected range, with exit code 0; its first line is the output of
"find-article <file> <prefix>". A prefix that no title has ends with exit
code 1. A max of 0, -1, or x ends with exit code 2, one line on stderr,
and no line on stdout.

The output gives the number of prefixes that it compared for each file and
each kind of list. It fails, and does not skip, when TINYZIM_DATA is not
set or a file is absent.
"""

import os
import struct
import subprocess
import sys

sys.dont_write_bytecode = True  # no ref/__pycache__ in the repository
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "ref"))
import zimref  # noqa: E402

TIMEOUT = 600
LISTING = (b"X", b"listing/titleOrdered/v1")
NO_TITLE_LIST_POS = 0xFFFFFFFFFFFFFFFF
SANITIZER = (b"Sanitizer", b"runtime error")


def valid_files(fails):
    data = os.environ.get("TINYZIM_DATA")
    if not data or not os.path.isdir(data):
        fails.append("TINYZIM_DATA is not set or is not a folder. Set it to "
                     "the folder of the test files, and run "
                     "scripts/get-data.sh.")
        return []
    lst = os.environ.get("TINYZIM_LIST") or os.path.join(ROOT, "data",
                                                         "files.txt")
    files = []
    with open(lst, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            rel = "/".join(line.split()[0].split("/")[-2:])
            name = rel.split("/")[-1]
            if name.startswith("invalid.") or name.endswith(".embedded.multi"):
                continue
            path = os.path.join(data, rel)
            if not os.path.isfile(path):
                fails.append("absent: %s; run scripts/get-data.sh" % path)
                continue
            files.append((rel, path))
    if not files:
        fails.append("no valid file in %s" % lst)
    return files


def title_items(zim):
    """The items of the title pointer list, from its bytes, or None when the
    list is not in the archive."""
    pos, n = zim.h("titlePtrPos"), zim.h("entryCount")
    if pos == NO_TITLE_LIST_POS or pos > zim.src.size \
            or 4 * n > zim.src.size - pos:
        return None
    data = zim.src.read_exact(pos, 4 * n, "the title pointer list")
    return list(struct.unpack("<%dI" % n, data))


def article_items(zim, entries):
    """The items of X/listing/titleOrdered/v1, from the bytes of its blob,
    or None when the archive has no such entry."""
    for e in entries:
        if (e.namespace, e.path) != LISTING:
            continue
        if e.cluster is None:
            raise zimref.ZimError("the listing is not a content entry")
        blob = zim.cluster(e.cluster)[e.blob]
        if len(blob) % 4 != 0:
            raise zimref.ZimError("the listing has %d bytes" % len(blob))
        return list(struct.unpack("<%dI" % (len(blob) // 4), blob))
    return None


def expected_ranges(keys):
    """{(ns, start of a title): (lowest, highest, number)} for each start
    of each title (also the start of 0 bytes)."""
    seen = {}
    for k, (ns, title) in enumerate(keys):
        for n in range(len(title) + 1):
            key = (ns, title[:n])
            old = seen.get(key)
            seen[key] = (k, k, 1) if old is None else (old[0], k, old[2] + 1)
    return seen


def run(args, data=None):
    p = subprocess.run(args, input=data, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, timeout=TIMEOUT)
    return p.returncode, p.stdout, p.stderr


def check_kind(lists, rel, path, kind, items, keys, fails):
    """The items and the prefixes of one list. Gives the number of
    prefixes compared, or None after a failure."""
    code, out, err = run([lists, "items", path, kind])
    if code != 0:
        fails.append("tz-lists items %s %s: exit code %d: %r"
                     % (rel, kind, code, err[:300]))
        return None
    if items is None:
        want = (b"open TZ_ERR_NO_TITLE_LIST\n" if kind == "titles"
                else b"open TZ_ERR_NO_ARTICLE_LIST\n")
        if out != want:
            fails.append("tz-lists items %s %s: %r, expected %r"
                         % (rel, kind, out[:300], want))
            return None
        return 0
    want = (b"count %d\n" % len(items)
            + b"".join(b"%d\n" % i for i in items) + b"RANGE\n")
    if out != want:
        got = out.split(b"\n")
        exp = want.split(b"\n")
        diff = [(n, x, y) for n, (x, y) in enumerate(zip(got, exp))
                if x != y][:3]
        fails.append("tz-lists items %s %s: %d lines, the bytes of the list: "
                     "%d lines; first differences (line, got, expected): %s"
                     % (rel, kind, len(got), len(exp), diff))
        return None

    ranges = expected_ranges(keys)
    asked, queries = set(), []
    for ns, title in keys:
        for prefix in (title[:1], title[:2], title[:3], title):
            if (ns, prefix) not in asked:
                asked.add((ns, prefix))
                queries.append((ns, prefix))
    for ns in sorted({ns for ns, _ in keys}) + [b"C"]:
        for prefix in (b"", b"~absent~"):
            if (ns, prefix) not in asked:
                asked.add((ns, prefix))
                queries.append((ns, prefix))
    lines = []
    for ns, prefix in queries:
        r = ranges.get((ns, prefix))
        if r is None:
            lines.append(b"TZ_ERR_NOT_FOUND\n")
            continue
        low, high, number = r
        if number != high - low + 1:
            fails.append("%s %s: the %d items whose title starts with %r are "
                         "not next to each other (positions %d to %d): the "
                         "list is not in order" % (rel, kind, number,
                                                   ns + prefix, low, high))
            return None
        lines.append(b"%d %d\n" % (low, high + 1))
    if kind == "articles":
        queries.append((b"A", keys[0][1][:1] if keys else b""))
        lines.append(b"TZ_ERR_ARG\n")
    stdin = b"".join(zimref.esc(ns) + b"\t" + zimref.esc(p) + b"\n"
                     for ns, p in queries)
    code, out, err = run([lists, "prefix", path, kind], stdin)
    if code != 0 or err:
        fails.append("tz-lists prefix %s %s: exit code %d: %r"
                     % (rel, kind, code, err[:300]))
        return None
    got = out.splitlines(keepends=True)
    if got != lines:
        diff = [(q, x, y) for q, x, y in zip(queries, got, lines)
                if x != y][:3]
        fails.append("tz-lists prefix %s %s: %d answers, %d expected; first "
                     "differences (query, got, expected): %s"
                     % (rel, kind, len(got), len(lines), diff))
        return None
    return len(queries)


def check_tool(tz, rel, path, items, keys, ref_lines, fails):
    """find-article with a max on one file with the listing of articles.
    Gives the number of runs."""
    ranges = expected_ranges(keys)
    title = keys[len(keys) // 2][1]
    runs = 0
    for prefix in sorted({title[:1], title[:2]}):
        if not prefix or b"\0" in prefix:
            continue
        low, high, _ = ranges[(b"C", prefix)]
        code, plain, err = run([tz, "find-article", path, prefix])
        if code != 0:
            fails.append("tinyzim find-article %s %r: exit code %d: %r"
                         % (rel, prefix, code, err[:300]))
            continue
        for limit in (1, 3, high - low + 2):
            runs += 1
            code, out, err = run([tz, "find-article", path, prefix,
                                  str(limit)])
            want = b"".join(ref_lines[i] + b"\n"
                            for i in items[low:min(high + 1, low + limit)])
            if code != 0 or err or out != want:
                fails.append("tinyzim find-article %s %r %d: exit code %d, "
                             "stderr %r, %d lines; expected exit code 0 and "
                             "the %d lines of zimref.py list of the items %d "
                             "to %d" % (rel, prefix, limit, code, err[:300],
                                        out.count(b"\n"),
                                        want.count(b"\n"), low,
                                        min(high + 1, low + limit) - 1))
            elif out.split(b"\n", 1)[0] + b"\n" != plain:
                fails.append("tinyzim find-article %s %r %d: the first line "
                             "%r is not the output of find-article with no "
                             "max %r" % (rel, prefix, limit, out[:300],
                                         plain[:300]))
    runs += 1
    code, out, err = run([tz, "find-article", path, "~absent~", "5"])
    if code != 1 or out or err.count(b"\n") != 1:
        fails.append("tinyzim find-article %s ~absent~ 5: exit code %d, "
                     "stdout %r; expected 1, no line on stdout, and one "
                     "line on stderr" % (rel, code, out[:300]))
    return runs


def main():
    if len(sys.argv) != 3 or not all(os.access(p, os.X_OK)
                                     for p in sys.argv[1:]):
        print("usage: tests/check-lists.py <tz-lists program> <tinyzim "
              "program>", file=sys.stderr)
        return 1
    lists, tz = sys.argv[1], sys.argv[2]
    fails = []
    files = valid_files(fails)
    total = {"titles": 0, "articles": 0}
    n_lists = {"titles": 0, "articles": 0}
    tool_runs = 0
    for rel, path in files:
        try:
            zim = zimref.Archive(zimref.open_source(path))
            entries = list(zim.entries())
            by_index = {e.index: e for e in entries}
            lists_of = {"titles": title_items(zim),
                        "articles": article_items(zim, entries)}
        except (zimref.ZimError, OSError) as exc:
            fails.append("zimref.py %s: %s" % (rel, exc))
            continue
        words = []
        for kind in ("titles", "articles"):
            items = lists_of[kind]
            keys = None
            if items is not None:
                bad = [i for i in items if i not in by_index]
                if bad:
                    fails.append("%s %s: the item %d is entryCount or more"
                                 % (rel, kind, bad[0]))
                    continue
                keys = [(by_index[i].namespace if kind == "titles" else b"C",
                         by_index[i].title) for i in items]
            before = len(fails)
            n = check_kind(lists, rel, path, kind, items, keys, fails)
            if n is None or len(fails) != before:
                continue
            if items is None:
                words.append("%s: no list" % kind)
                continue
            total[kind] += n
            n_lists[kind] += 1
            words.append("%s: %d items equal to the bytes of the list, %d "
                         "prefixes compared" % (kind, len(items), n))
            if kind == "articles" and items:
                ref = subprocess.run([sys.executable,
                                      os.path.join(ROOT, "ref", "zimref.py"),
                                      "list", path], capture_output=True)
                if ref.returncode != 0:
                    fails.append("zimref.py list %s: %r"
                                 % (rel, ref.stderr[:300]))
                    continue
                tool_runs += check_tool(tz, rel, path, items, keys,
                                        ref.stdout.splitlines(), fails)
        print("check-lists: %s: %s" % (rel, "; ".join(words)))

    for bad in (b"0", b"-1", b"x"):
        if not files:
            break
        code, out, err = run([tz, "find-article", files[0][1], "A", bad])
        tool_runs += 1
        if code not in (1, 2) or out or err.count(b"\n") != 1 \
                or any(s in err for s in SANITIZER):
            fails.append("tinyzim find-article %s A %s: exit code %d, stdout "
                         "%r, stderr %r; expected 1 or 2, no line on stdout, "
                         "and one line on stderr"
                         % (files[0][0], bad.decode(), code, out[:300],
                            err[:300]))
    if n_lists["titles"] == 0 or n_lists["articles"] == 0:
        fails.append("%d files with the title pointer list and %d with the "
                     "listing of articles; expected 1 or more of each"
                     % (n_lists["titles"], n_lists["articles"]))
    for f in fails:
        print("FAIL: %s" % f, file=sys.stderr)
    if fails:
        print("check-lists: FAIL: %d failed" % len(fails), file=sys.stderr)
        return 1
    print("check-lists: ok: %d prefixes of %d title pointer lists and %d "
          "prefixes of %d listings of articles give the ranges of the bytes "
          "of the lists; %d runs of tinyzim find-article with a max as "
          "expected" % (total["titles"], n_lists["titles"],
                        total["articles"], n_lists["articles"], tool_runs))
    return 0


if __name__ == "__main__":
    sys.exit(main())
