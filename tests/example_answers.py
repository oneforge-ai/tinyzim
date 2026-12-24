#!/usr/bin/env python3
import os
import sys

sys.dont_write_bytecode = True
TESTS = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [TESTS, os.path.join(TESTS, "..", "ref")]
import article_queries  # noqa: E402
import zimref  # noqa: E402

MAX_RESULTS = 10
NO_ARTICLE_LIST = 3


def articles(zim):
    items = article_queries.listing_items(zim)
    if items is None:
        return None
    return [zim.entry(index) for index in items]


def lines(entries):
    return b"".join(b"%s\t%s\n" % (e.path, e.title) for e in entries)


def list_articles(zim):
    found = articles(zim)
    return None if found is None else lines(found)


def find_title(zim, start):
    found = articles(zim)
    if found is None:
        return None
    return lines([e for e in found if e.title.startswith(os.fsencode(start))]
                 [:MAX_RESULTS])


def read_all(zim):
    sizes = [len(blob) for number in range(zim.h("clusterCount"))
             for blob in zim.cluster(number)]
    return b"%d contents, %d bytes\n" % (len(sizes), sum(sizes))


ANSWERS = {"list_articles": list_articles, "find_title": find_title,
           "read_all": read_all}


def main(argv):
    zim = zimref.Archive(zimref.open_source(argv[2]))
    answer = ANSWERS[argv[1]](zim, *argv[3:])
    if answer is None:
        return NO_ARTICLE_LIST
    sys.stdout.buffer.write(answer)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
