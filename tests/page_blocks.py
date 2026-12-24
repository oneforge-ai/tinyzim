#!/usr/bin/env python3
import os
import re
import subprocess
import sys

BLOCK = re.compile(r"^```(\w+)\n(.*?)^```$", re.MULTILINE | re.DOTALL)
NEEDS_NETWORK = ("apt-get", "curl")


def blocks(page):
    with open(page, encoding="utf-8", newline="") as f:
        text = f.read()
    return [(m.group(1), m.group(2)) for m in BLOCK.finditer(text)]


def check_programs(page, folder):
    on_page = [text for kind, text in blocks(page) if kind == "c"]
    names = sorted(n for n in os.listdir(folder) if n.endswith(".c"))
    faults = []
    for name in names:
        with open(os.path.join(folder, name), encoding="utf-8",
                  newline="") as f:
            text = f.read()
        if on_page.count(text) != 1:
            faults.append("the page has %d programs equal to %s, expected 1"
                          % (on_page.count(text), name))
    if len(on_page) != len(names):
        faults.append("the page has %d programs, and the folder has %d"
                      % (len(on_page), len(names)))
    return faults, "%d programs equal to their files" % len(names)


def commands_with_output(page):
    found = blocks(page)
    after = found[1:] + [("", "")]
    return [(text, following if kind_after == "text" else None)
            for (kind, text), (kind_after, following) in zip(found, after)
            if kind == "sh"]


def check_commands(page, folder):
    faults = []
    compared = 0
    for command, expected in commands_with_output(page):
        if any(word in command for word in NEEDS_NETWORK):
            continue
        run = subprocess.run(["bash", "-e", "-c", command], cwd=folder,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        output = run.stdout.decode("utf-8", "replace")
        if run.returncode != 0:
            faults.append("exit code %d of the command: %s%s"
                          % (run.returncode, command,
                             run.stderr.decode("utf-8", "replace")))
        elif expected is not None:
            compared += 1
            if output != expected:
                faults.append("the page shows:\n%sthe command gives:\n%s"
                              % (expected, output))
    if compared == 0:
        faults.append("the page shows no output of a command")
    return faults, "%d outputs equal to the outputs on the page" % compared


CHECKS = {"programs": check_programs, "commands": check_commands}


def main(argv):
    if len(argv) != 4 or argv[1] not in CHECKS:
        sys.stderr.write("usage: page_blocks.py programs|commands <page> "
                         "<folder>\n")
        return 64
    faults, summary = CHECKS[argv[1]](argv[2], argv[3])
    for fault in faults:
        sys.stderr.write("page_blocks: %s: %s\n" % (argv[2], fault))
    if faults:
        return 1
    print(summary)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
