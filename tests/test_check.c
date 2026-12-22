/* The unit test of the functions that "tinyzim check" uses:
 * MD5 (src/checksum.c) with the test values of RFC 1321, tz_checksum, and
 * tz_title_index.
 *
 * Usage: test_check [<archive with a title pointer list>
 *                    <archive with no title pointer list>]
 * With no archive, it tests MD5 and the NULL arguments only (the -m32
 * build). It prints one line for each failed check, and "test_check: ok"
 * at the end. Exit code 0 when each check passes. */
#include <stdio.h>
#include <string.h>

#include "../src/internal.h"
#include "tinyzim.h"

static int failures;
static int checks;

#define CHECK(cond)                                                        \
    do {                                                                   \
        checks++;                                                          \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__,       \
                    #cond);                                                \
        }                                                                  \
    } while (0)

static void hex(const uint8_t *b, char *out)
{
    int i;

    for (i = 0; i < 16; i++)
        sprintf(out + 2 * i, "%02x", (unsigned)b[i]);
}

/* The MD5 of text, with the bytes given in parts of step bytes. */
static void md5_hex(const char *text, size_t step, char *out)
{
    tz__md5 m;
    uint8_t d[16];
    size_t n = strlen(text), off = 0;

    tz__md5_init(&m);
    while (off < n) {
        size_t take = n - off < step ? n - off : step;

        tz__md5_update(&m, text + off, take);
        off += take;
    }
    tz__md5_final(&m, d);
    hex(d, out);
}

static void test_md5(void)
{
    /* RFC 1321, appendix A.5, "test suite". */
    static const char *const cases[][2] = {
        {"", "d41d8cd98f00b204e9800998ecf8427e"},
        {"a", "0cc175b9c0f1b6a831c399e269772661"},
        {"abc", "900150983cd24fb0d6963f7d28e17f72"},
        {"message digest", "f96b697d7cb7938d525a2f31aaf161d0"},
        {"abcdefghijklmnopqrstuvwxyz", "c3fcd3d76192e4007dfb496cca67e13b"},
        {"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789",
         "d174ab98d277d9f5a5611c2c9f419d9f"},
        {"1234567890123456789012345678901234567890123456789012345678901234"
         "5678901234567890",
         "57edf4a22be3c955ac49da2e2107b67a"},
    };
    static const size_t steps[] = {1, 3, 63, 64, 65, 1000};
    char out[33];
    size_t i, k;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (k = 0; k < sizeof(steps) / sizeof(steps[0]); k++) {
            md5_hex(cases[i][0], steps[k], out);
            CHECK(strcmp(out, cases[i][1]) == 0);
        }
    }
}

static void test_null(void)
{
    uint8_t s[16], c[16];
    uint32_t index;

    CHECK(tz_checksum(NULL, s, c) == TZ_ERR_ARG);
    CHECK(tz_title_index(NULL, 0, &index) == TZ_ERR_ARG);
}

static void test_archive(const char *with_titles, const char *no_titles)
{
    tz_archive *a = NULL;
    uint8_t s[16], c[16];
    uint32_t index, n, k;
    unsigned char seen[4096];

    CHECK(tz_open(with_titles, &a) == TZ_OK);
    if (a == NULL)
        return;
    CHECK(tz_checksum(a, s, c) == TZ_OK && memcmp(s, c, 16) == 0);
    CHECK(tz_checksum(a, NULL, c) == TZ_ERR_ARG);
    CHECK(tz_checksum(a, s, NULL) == TZ_ERR_ARG);
    CHECK(tz_title_index(a, 0, NULL) == TZ_ERR_ARG);
    n = tz_entry_count(a);
    CHECK(n > 0 && n <= sizeof(seen));
    if (n > 0 && n <= sizeof(seen)) {
        /* Each entry one time in the title pointer list. */
        memset(seen, 0, sizeof(seen));
        for (k = 0; k < n; k++) {
            index = UINT32_MAX;
            CHECK(tz_title_index(a, k, &index) == TZ_OK && index < n);
            if (index < n)
                seen[index]++;
        }
        for (k = 0; k < n; k++)
            CHECK(seen[k] == 1);
    }
    CHECK(tz_title_index(a, n, &index) == TZ_ERR_RANGE);
    CHECK(tz_title_index(a, UINT32_MAX, &index) == TZ_ERR_RANGE);
    tz_close(a);

    a = NULL;
    CHECK(tz_open(no_titles, &a) == TZ_OK);
    if (a == NULL)
        return;
    CHECK(tz_title_index(a, 0, &index) == TZ_ERR_NO_TITLE_LIST);
    CHECK(tz_checksum(a, s, c) == TZ_OK && memcmp(s, c, 16) == 0);
    tz_close(a);
}

int main(int argc, char **argv)
{
    if (argc != 1 && argc != 3) {
        fprintf(stderr, "usage: test_check [<archive with a title pointer "
                "list> <archive with no title pointer list>]\n");
        return 1;
    }
    test_md5();
    test_null();
    if (argc == 3)
        test_archive(argv[1], argv[2]);
    if (failures != 0) {
        fprintf(stderr, "test_check: FAIL: %d of %d checks\n", failures,
                checks);
        return 1;
    }
    printf("test_check: ok: %d checks%s\n", checks,
           argc == 3 ? "" : " (no archive)");
    return 0;
}
