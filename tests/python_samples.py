import hashlib
import os
import struct
import subprocess
import sys
import tempfile
from contextlib import contextmanager
from pathlib import Path

import mkzim

TESTS = Path(__file__).resolve().parent
REPOSITORY = TESTS.parent
DATA = Path(os.environ["TINYZIM_DATA"])
REDIRECT = 0xFFFF


def listed_files():
    lines = (REPOSITORY / "data" / "files.txt").read_text().splitlines()
    addresses = [line.split()[0] for line in lines if line and line[0] != "#"]
    return ["/".join(address.split("/")[-2:]) for address in addresses]


def valid_files():
    return [
        name
        for name in listed_files()
        if not name.split("/")[1].startswith("invalid.")
        and not name.endswith(".embedded.multi")
    ]


def zimref(command, path):
    script = REPOSITORY / "ref" / "zimref.py"
    done = subprocess.run(
        [sys.executable, "-B", script, command, path], stdout=subprocess.PIPE, check=True
    )
    return [line.split(b"\t") for line in done.stdout.splitlines()]


def redirect(namespace, path, title, target):
    return (
        struct.pack("<HBcII", REDIRECT, 0, namespace, 0, target)
        + path
        + b"\0"
        + title
        + b"\0"
    )


def sha256(data):
    return hashlib.sha256(data).hexdigest()


@contextmanager
def archive_file(entries, clusters, name="made.zim", **options):
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / name
        path.write_bytes(mkzim.archive(entries, clusters, **options))
        yield path
