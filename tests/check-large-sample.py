#!/usr/bin/env python3
"""The check of the `cat` sample of `make check-large`.

    python3 tests/check-large-sample.py <tinyzim> <archive> <sample>

<sample> is tests/large-cat.txt (tests/mk-large-sample.py wrote it): lines
"<index> TAB <namespace>/<path> TAB <sha256>". The check fails when:

  * the sample has fewer than 50 lines, or an index two times;
  * the entry <index> of "zimref.py list" does not have the path of the
    line, or is not a content entry;
  * a cluster that holds a content entry has no entry in the sample;
  * the sha256 of the line is not equal to the sha256 of "zimref.py dump"
    for the path;
  * the sha256 of the output of "<tinyzim> cat <archive> <namespace>/<path>"
    is not equal to the sha256 of the line, or the exit code is not 0.

Each failure writes one line on stderr that names the index. Exit code 0:
no failure. Exit code 1: one or more failures.
"""

import hashlib
import os
import subprocess
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
ZIMREF = os.path.join(ROOT, "ref", "zimref.py")
sys.path.insert(0, os.path.join(ROOT, "ref"))
import zimref  # noqa: E402

MIN_LINES = 50


def ref(command, archive):
    r = subprocess.run([sys.executable, ZIMREF, command, archive],
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if r.returncode != 0:
        raise SystemExit("FAIL: zimref.py %s: exit code %d: %s"
                         % (command, r.returncode, r.stderr.decode().strip()))
    return r.stdout.splitlines()


def read_sample(path):
    rows = []
    with open(path, "rb") as f:
        for n, line in enumerate(f, 1):
            line = line.rstrip(b"\n")
            if not line or line.startswith(b"#"):
                continue
            parts = line.split(b"\t")
            if len(parts) != 3 or not parts[0].isdigit() or len(parts[2]) != 64:
                raise SystemExit("FAIL: %s:%d: a line must be "
                                 "'<index> TAB <namespace>/<path> TAB <sha256>'"
                                 % (path, n))
            rows.append((int(parts[0]), parts[1], parts[2].decode()))
    return rows


def main(argv):
    if len(argv) != 4:
        sys.stderr.write("usage: check-large-sample.py <tinyzim> <archive> "
                         "<sample>\n")
        return 1
    tinyzim, archive, sample_path = argv[1:]
    rows = read_sample(sample_path)
    fails = []

    if len(rows) < MIN_LINES:
        fails.append("the sample has %d lines, fewer than %d"
                     % (len(rows), MIN_LINES))
    indexes = [r[0] for r in rows]
    if len(set(indexes)) != len(indexes):
        fails.append("the sample has an index two times")

    # The path and the kind of each entry, from "zimref.py list".
    listed = {}
    for line in ref("list", archive):
        f = line.split(b"\t")
        listed[int(f[0])] = (f[1] + b"/" + f[2], f[4])
    # The sha256 of each content, from "zimref.py dump".
    dumped = {}
    for line in ref("dump", archive):
        f = line.split(b"\t")
        dumped[f[0] + b"/" + f[1]] = f[3].decode()

    # The clusters with content, and the cluster of each index.
    src = zimref.open_source(archive)
    try:
        zim = zimref.Archive(src)
        content_clusters = set()
        cluster_of = {}
        for e in zim.entries():
            if e.mime == zimref.REDIRECT or e.mime in zimref.DEPRECATED:
                continue
            content_clusters.add(e.cluster)
            cluster_of[e.index] = e.cluster
    finally:
        src.close()
    missing = sorted(content_clusters
                     - set(cluster_of.get(i) for i in indexes))
    if missing:
        fails.append("%d clusters with content have no entry in the sample, "
                     "for example the cluster %d" % (len(missing), missing[0]))

    catted = 0
    for index, path, sha in rows:
        if listed.get(index, (None,))[0] != path:
            fails.append("index %d: zimref.py list gives the path %r, the "
                         "sample gives %r"
                         % (index, listed.get(index, (None,))[0], path))
            continue
        if index not in cluster_of:
            fails.append("index %d: not a content entry" % index)
            continue
        if dumped.get(path) != sha:
            fails.append("index %d: zimref.py dump gives the sha256 %s, the "
                         "sample gives %s" % (index, dumped.get(path), sha))
        r = subprocess.run([tinyzim, "cat", archive, path.decode()],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        have = hashlib.sha256(r.stdout).hexdigest()
        if r.returncode != 0:
            fails.append("index %d: tinyzim cat %s: exit code %d: %s"
                         % (index, path.decode(), r.returncode,
                            r.stderr.decode().strip()))
        elif have != sha:
            fails.append("index %d: tinyzim cat %s gives the sha256 %s, the "
                         "sample gives %s" % (index, path.decode(), have, sha))
        else:
            catted += 1

    for f in fails:
        sys.stderr.write("FAIL: %s\n" % f)
    if fails:
        sys.stderr.write("check-large-sample: FAIL: %d failures\n" % len(fails))
        return 1
    print("check-large-sample: ok: %d entries from %d clusters with content: "
          "tinyzim cat equal to zimref.py dump"
          % (catted, len(content_clusters)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
