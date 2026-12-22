/* tz-lists: the calls of the list handle (tz_list_open, tz_list_count,
 * tz_list_item, tz_list_prefix, tz_list_close), for the compare with the
 * bytes of the lists that ref/zimref.py reads (
 * tests/check-lists.py). It uses only the public header.
 *
 *   tz-lists items <file> titles|articles
 *       The first line is "count <n>" (tz_list_count), then one line with
 *       the index of each item (tz_list_item), in the order of the list,
 *       then the result of tz_list_item for the position n ("RANGE" when
 *       it is TZ_ERR_RANGE). When tz_list_open fails: one line
 *       "open <name of the error>".
 *   tz-lists prefix <file> titles|articles
 *       For each line "<ns>\t<prefix>" of stdin: one line "<first> <end>"
 *       (tz_list_prefix), or the name of the error, for example
 *       "TZ_ERR_NOT_FOUND". When tz_list_open fails: one line "open <name
 *       of the error>", and no other line.
 *
 * In the input, the namespace and the prefix have the escapes of
 * zimref.py: each byte below 0x20, the byte 0x7f, and the byte "\" are
 * "\xNN".
 *
 * Exit codes: 0 when the output is complete; 1 for a bad command line or a
 * bad input line; 2 when tz_open fails or tz_list_item gives an error that
 * is not TZ_ERR_RANGE, with one line on stderr. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "tinyzim.h"

#define LINE_MAX_LEN 65536

static const char *const NAMES[] = {
    "TZ_OK", "TZ_ERR_ARG", "TZ_ERR_IO", "TZ_ERR_NOMEM", "TZ_ERR_FORMAT",
    "TZ_ERR_VERSION", "TZ_ERR_RANGE", "TZ_ERR_NOT_FOUND",
    "TZ_ERR_NO_TITLE_LIST", "TZ_ERR_NOT_CONTENT", "TZ_ERR_BUFFER",
    "TZ_ERR_UNSUPPORTED", "TZ_ERR_NO_ARTICLE_LIST",
};

static const char *name(tz_error err)
{
    if ((unsigned)err < sizeof(NAMES) / sizeof(NAMES[0]))
        return NAMES[err];
    return "unknown";
}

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

static int cmd_items(tz_list *list, const char *file)
{
    uint64_t n = tz_list_count(list), k;
    uint32_t index;
    tz_error err;

    printf("count %" PRIu64 "\n", n);
    for (k = 0; k < n; k++) {
        err = tz_list_item(list, k, &index);
        if (err != TZ_OK) {
            fprintf(stderr, "tz-lists: %s: tz_list_item %" PRIu64 ": %s\n",
                    file, k, tz_strerror(err));
            return 2;
        }
        printf("%" PRIu32 "\n", index);
    }
    err = tz_list_item(list, n, &index);
    printf("%s\n", err == TZ_ERR_RANGE ? "RANGE" : name(err));
    return 0;
}

static int cmd_prefix(tz_list *list)
{
    static char line[LINE_MAX_LEN];
    unsigned long n = 0;

    while (fgets(line, sizeof(line), stdin) != NULL) {
        size_t len = strlen(line);
        uint64_t first = 1, end = 1;
        char *prefix;
        tz_error err;

        n++;
        if (len == 0 || line[len - 1] != '\n') {
            fprintf(stderr, "tz-lists: input line %lu: no end or too long\n",
                    n);
            return 1;
        }
        line[len - 1] = '\0';
        prefix = strchr(line, '\t');
        if (prefix == NULL) {
            fprintf(stderr, "tz-lists: input line %lu: no TAB\n", n);
            return 1;
        }
        *prefix++ = '\0';
        if (unescape(line) != 0 || unescape(prefix) != 0
            || strlen(line) != 1) {
            fprintf(stderr, "tz-lists: input line %lu: bad escape or "
                    "namespace\n", n);
            return 1;
        }
        err = tz_list_prefix(list, line[0], prefix, &first, &end);
        if (err == TZ_OK)
            printf("%" PRIu64 " %" PRIu64 "\n", first, end);
        else if (first != 0 || end != 0)
            printf("%s, but first %" PRIu64 " and end %" PRIu64 " are not "
                   "0\n", name(err), first, end);
        else
            printf("%s\n", name(err));
    }
    return 0;
}

int main(int argc, char **argv)
{
    tz_archive *a;
    tz_list *list = NULL;
    tz_list_kind kind;
    tz_error err;
    int code;

    if (argc != 4 || (strcmp(argv[1], "items") != 0
                      && strcmp(argv[1], "prefix") != 0)
        || (strcmp(argv[3], "titles") != 0
            && strcmp(argv[3], "articles") != 0)) {
        fprintf(stderr, "usage: tz-lists items|prefix <file> "
                "titles|articles\n");
        return 1;
    }
    kind = strcmp(argv[3], "titles") == 0 ? TZ_LIST_TITLES : TZ_LIST_ARTICLES;
    err = tz_open(argv[2], &a);
    if (err != TZ_OK) {
        fprintf(stderr, "tz-lists: %s: tz_open: %s\n", argv[2],
                tz_strerror(err));
        return 2;
    }
    err = tz_list_open(a, kind, &list);
    if (err != TZ_OK) {
        printf("open %s%s\n", name(err), list == NULL ? "" : ", list not NULL");
        code = 0;
    } else if (strcmp(argv[1], "items") == 0) {
        code = cmd_items(list, argv[2]);
    } else {
        code = cmd_prefix(list);
    }
    tz_list_close(list);
    tz_close(a);
    if (fflush(stdout) != 0) {
        fprintf(stderr, "tz-lists: cannot write the output\n");
        return 2;
    }
    return code;
}
