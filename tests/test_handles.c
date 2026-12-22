/* The promises of the header for the handles and the open files:
 *
 *   test_handles <file>...
 *
 * For each archive:
 *   * after tz_close, tz_list_close and tz_cluster_close are permitted: a
 *     list handle and a cluster reader in the middle of a cluster are
 *     closed after the archive. The sanitizer finds a use of the archive
 *     and a leak.
 *   * each file that tz_open opens has the flag FD_CLOEXEC.
 *
 * The archive must have a title pointer list and a cluster 0 with 2 bytes
 * of data or more (tests/check-defects.py makes the archives). Exit codes: 0
 * when each check passes; 1 else. */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdio.h>

#include "tinyzim.h"

#define FD_MAX_TEST 256

static int fails;

#define CHECK(x)                                                             \
    do {                                                                     \
        if (!(x)) {                                                          \
            fprintf(stderr, "FAIL: test_handles: %s: line %d: %s\n", file,   \
                    __LINE__, #x);                                           \
            fails++;                                                         \
        }                                                                    \
    } while (0)

static void test_file(const char *file)
{
    int before[FD_MAX_TEST], fd, opened = 0;
    unsigned char b[1];
    tz_archive *a;
    tz_list *list;
    tz_cluster_reader *reader;
    tz_blob_part part;

    for (fd = 0; fd < FD_MAX_TEST; fd++)
        before[fd] = fcntl(fd, F_GETFD);
    CHECK(tz_open(file, &a) == TZ_OK);
    if (a == NULL)
        return;
    for (fd = 0; fd < FD_MAX_TEST; fd++) {
        int now = fcntl(fd, F_GETFD);

        if (before[fd] != -1 || now == -1)
            continue;
        opened++;
        CHECK((now & FD_CLOEXEC) != 0);
    }
    CHECK(opened > 0);
    CHECK(tz_list_open(a, TZ_LIST_TITLES, &list) == TZ_OK);
    CHECK(tz_cluster_open(a, 0, &reader) == TZ_OK);
    if (reader != NULL)
        CHECK(tz_cluster_next(reader, b, 1, &part) == TZ_OK
              && part.length == 1 && !part.end);
    tz_close(a);
    CHECK(tz_list_close(list) == TZ_OK);
    CHECK(tz_cluster_close(reader) == TZ_OK);
}

int main(int argc, char **argv)
{
    int i;

    if (argc < 2) {
        fprintf(stderr, "usage: test_handles <file>...\n");
        return 1;
    }
    for (i = 1; i < argc; i++)
        test_file(argv[i]);
    return fails == 0 ? 0 : 1;
}
