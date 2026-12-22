/* tz-articles: the queries of tz_find_article_prefix, for the compare with
 * the listing X/listing/titleOrdered/v1 that ref/zimref.py reads.
 * It uses only the public header.
 *
 *   tz-articles find <file>
 *       For each line "<prefix>" of stdin: one line with the index that
 *       tz_find_article_prefix gives, or "not-found", or "no-article-list".
 *
 * In the input, a prefix has the escapes of zimref.py: each byte below
 * 0x20, the byte 0x7f, and the byte "\" are "\xNN".
 *
 * Exit codes: 0 when each call succeeds; 1 for a bad command line or a bad
 * input line; 2 when tz_open or a different call fails, with one line on
 * stderr. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "tinyzim.h"

#define LINE_MAX_LEN 65536

static int hex(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

/* Undoes the escapes in place. 0 on success; -1 for a bad escape or an
 * escaped zero byte. */
static int unescape(char *s)
{
    char *out = s;

    while (*s != '\0') {
        if (*s == '\\') {
            int a, b;

            if (s[1] != 'x' || (a = hex(s[2])) < 0 || (b = hex(s[3])) < 0
                || a * 16 + b == 0)
                return -1;
            *out++ = (char)(a * 16 + b);
            s += 4;
        } else {
            *out++ = *s++;
        }
    }
    *out = '\0';
    return 0;
}

static int cmd_find(tz_archive *a, const char *file)
{
    static char line[LINE_MAX_LEN];
    unsigned long n = 0;

    while (fgets(line, sizeof(line), stdin) != NULL) {
        size_t len = strlen(line);
        uint32_t index = 0;
        tz_error err;

        n++;
        if (len == 0 || line[len - 1] != '\n') {
            fprintf(stderr, "tz-articles: input line %lu: no end or too "
                    "long\n", n);
            return 1;
        }
        line[len - 1] = '\0';
        if (unescape(line) != 0) {
            fprintf(stderr, "tz-articles: input line %lu: bad escape\n", n);
            return 1;
        }
        err = tz_find_article_prefix(a, line, &index);
        if (err == TZ_ERR_NOT_FOUND) {
            printf("not-found\n");
        } else if (err == TZ_ERR_NO_ARTICLE_LIST) {
            printf("no-article-list\n");
        } else if (err != TZ_OK) {
            fprintf(stderr, "tz-articles: %s: tz_find_article_prefix: %s\n",
                    file, tz_strerror(err));
            return 2;
        } else {
            printf("%" PRIu32 "\n", index);
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    tz_archive *a;
    tz_error err;
    int code;

    if (argc != 3 || strcmp(argv[1], "find") != 0) {
        fprintf(stderr, "usage: tz-articles find <file>\n");
        return 1;
    }
    err = tz_open(argv[2], &a);
    if (err != TZ_OK) {
        fprintf(stderr, "tz-articles: %s: tz_open: %s\n", argv[2],
                tz_strerror(err));
        return 2;
    }
    code = cmd_find(a, argv[2]);
    tz_close(a);
    if (fflush(stdout) != 0) {
        fprintf(stderr, "tz-articles: cannot write the output\n");
        return 2;
    }
    return code;
}
