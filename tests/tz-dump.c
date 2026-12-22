/* tz-dump: the content of each entry of an archive, for the compare with
 * "ref/zimref.py dump". It uses only the public header, and
 * tests/sha256.c.
 *
 *   tz-dump dump <file>
 *       One line for each entry that is not a redirect and not a
 *       deprecated entry, in the order of the path pointer list:
 *       namespace, path, size, and the sha256 of the content. The content
 *       comes from tz_content_alloc.
 *   tz-dump dump-buf <file>
 *       The same lines. The content comes from tz_content: first a call
 *       with no buffer, which must give the size (TZ_ERR_BUFFER, or TZ_OK
 *       for a size of 0); then a call with a buffer of that size.
 *   tz-dump sha256
 *       The sha256 of stdin, for the check of tests/sha256.c with
 *       sha256sum.
 *
 * The fields of a line are separated by one TAB. In a path, each byte
 * below 0x20, the byte 0x7f, and the byte "\" are "\xNN", as in zimref.py.
 *
 * Exit codes: 0 when each call succeeds; 1 for a bad command line; 2 when
 * tz_open or a different call fails, with one line on stderr. */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sha256.h"
#include "tinyzim.h"

static void put_escaped(const char *s, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];

        if (c < 0x20 || c == 0x7f || c == '\\')
            printf("\\x%02x", (unsigned)c);
        else
            putchar(c);
    }
}

static int fail(const char *file, const char *what, uint32_t index,
                tz_error err)
{
    fflush(stdout);
    fprintf(stderr, "tz-dump: %s: %s of entry %" PRIu32 ": %s\n", file, what,
            index, tz_strerror(err));
    return 2;
}

/* Reads the content of the entry index with tz_content. */
static tz_error content_buf(tz_archive *a, uint32_t index, void **data,
                            size_t *size)
{
    uint64_t n = UINT64_MAX, got = UINT64_MAX;
    tz_error err = tz_content(a, index, NULL, 0, &n);
    void *buf;

    *data = NULL;
    *size = 0;
    if (err == TZ_OK && n == 0) {
        *data = malloc(1);
        return *data == NULL ? TZ_ERR_NOMEM : TZ_OK;
    }
    if (err != TZ_ERR_BUFFER)
        return err == TZ_OK ? TZ_ERR_FORMAT : err;
    if (n == 0 || n > SIZE_MAX)
        return TZ_ERR_NOMEM;
    buf = malloc((size_t)n);
    if (buf == NULL)
        return TZ_ERR_NOMEM;
    err = tz_content(a, index, buf, (size_t)n, &got);
    if (err == TZ_OK && got != n)
        err = TZ_ERR_FORMAT;
    if (err != TZ_OK) {
        free(buf);
        return err;
    }
    *data = buf;
    *size = (size_t)n;
    return TZ_OK;
}

static int dump(const char *file, int with_buf)
{
    tz_archive *a = NULL;
    tz_error err = tz_open(file, &a);
    uint32_t i, count;

    if (err != TZ_OK) {
        fprintf(stderr, "tz-dump: %s: tz_open: %s\n", file,
                tz_strerror(err));
        return 2;
    }
    count = tz_entry_count(a);
    for (i = 0; i < count; i++) {
        tz_entry_info e;
        void *data;
        size_t size;
        char hex[65];

        err = tz_entry(a, i, &e);
        if (err != TZ_OK) {
            tz_close(a);
            return fail(file, "tz_entry", i, err);
        }
        if (e.kind != TZ_ENTRY_CONTENT) {
            tz_entry_free(&e);
            continue;
        }
        if (with_buf)
            err = content_buf(a, i, &data, &size);
        else
            err = tz_content_alloc(a, i, &data, &size);
        if (err != TZ_OK) {
            tz_entry_free(&e);
            tz_close(a);
            return fail(file, with_buf ? "tz_content" : "tz_content_alloc",
                        i, err);
        }
        sha256_hex(data, size, hex);
        if (with_buf)
            free(data);
        else
            tz_content_free(data);
        put_escaped(&e.ns, 1);
        putchar('\t');
        put_escaped(e.path, e.path_len);
        printf("\t%zu\t%s\n", size, hex);
        tz_entry_free(&e);
    }
    tz_close(a);
    return 0;
}

static int hash_stdin(void)
{
    static const char HEX[] = "0123456789abcdef";
    unsigned char buf[65536], d[32];
    sha256_ctx c;
    size_t n;
    unsigned i;

    sha256_init(&c);
    while ((n = fread(buf, 1, sizeof(buf), stdin)) > 0)
        sha256_update(&c, buf, n);
    if (ferror(stdin)) {
        fprintf(stderr, "tz-dump: cannot read stdin\n");
        return 2;
    }
    sha256_final(&c, d);
    for (i = 0; i < 32; i++)
        printf("%c%c", HEX[d[i] >> 4], HEX[d[i] & 15]);
    putchar('\n');
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "dump") == 0)
        return dump(argv[2], 0);
    if (argc == 3 && strcmp(argv[1], "dump-buf") == 0)
        return dump(argv[2], 1);
    if (argc == 2 && strcmp(argv[1], "sha256") == 0)
        return hash_stdin();
    fprintf(stderr, "usage: tz-dump dump|dump-buf <file> | tz-dump sha256\n");
    return 1;
}
