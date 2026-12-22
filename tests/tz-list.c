/* tz-list: the entries of an archive, for the compare with ref/zimref.py
 * It uses only the public header.
 *
 *   tz-list list <file>
 *       One line for each entry, in the format of "zimref.py list": index,
 *       namespace, path, title, and the MIME type, "-> <index>" for a
 *       redirect, or "deprecated 0x<mimetype>".
 *   tz-list find-path <file>
 *       For each line "<namespace>\t<path>" of stdin: one line with the
 *       index that tz_find_path gives, or "not-found".
 *   tz-list find-title <file>
 *       For each line "<namespace>\t<prefix>" of stdin: one line
 *       "<namespace>\t<title>" of the entry that tz_find_title_prefix
 *       gives, or "not-found", or "no-title-list".
 *
 * The fields of a line are separated by one TAB. In the input and the
 * output, a path, a title, a prefix, or a MIME type has the escapes of
 * zimref.py: each byte below 0x20, the byte 0x7f, and the byte "\" are
 * "\xNN".
 *
 * Exit codes: 0 when each call succeeds; 1 for a bad command line or a bad
 * input line; 2 when tz_open or a different call fails, with one line on
 * stderr. */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tinyzim.h"

#define LINE_MAX_LEN 65536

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

static int fail(const char *file, const char *what, tz_error err)
{
    fprintf(stderr, "tz-list: %s: %s: %s\n", file, what, tz_strerror(err));
    return 2;
}

static int cmd_list(tz_archive *a, const char *file)
{
    uint32_t i, n = tz_entry_count(a);

    for (i = 0; i < n; i++) {
        tz_entry_info e;
        tz_error err = tz_entry(a, i, &e);
        const char *mime;

        if (err != TZ_OK) {
            fprintf(stderr, "tz-list: %s: tz_entry %" PRIu32 ": %s\n", file,
                    i, tz_strerror(err));
            return 2;
        }
        printf("%" PRIu32 "\t", e.index);
        put_escaped(&e.ns, 1);
        putchar('\t');
        put_escaped(e.path, e.path_len);
        putchar('\t');
        put_escaped(e.title, e.title_len);
        putchar('\t');
        switch (e.kind) {
        case TZ_ENTRY_REDIRECT:
            printf("-> %" PRIu32, e.redirect_index);
            break;
        case TZ_ENTRY_DEPRECATED:
            printf("deprecated 0x%04x", (unsigned)e.mime_field);
            break;
        case TZ_ENTRY_CONTENT:
            err = tz_mime(a, e.mime_field, &mime);
            if (err != TZ_OK) {
                tz_entry_free(&e);
                return fail(file, "tz_mime", err);
            }
            put_escaped(mime, strlen(mime));
            break;
        }
        putchar('\n');
        tz_entry_free(&e);
    }
    return 0;
}

/* Reads "<namespace>\t<text>" lines from stdin, and calls find for each. */
static int cmd_find(tz_archive *a, const char *file, int title)
{
    static char line[LINE_MAX_LEN];
    unsigned long n = 0;

    while (fgets(line, sizeof(line), stdin) != NULL) {
        size_t len = strlen(line);
        char *tab, *text;
        char ns;
        uint32_t index = 0;
        tz_error err;

        n++;
        if (len == 0 || line[len - 1] != '\n') {
            fprintf(stderr, "tz-list: input line %lu: no end or too long\n",
                    n);
            return 1;
        }
        line[len - 1] = '\0';
        tab = strchr(line, '\t');
        if (tab == NULL) {
            fprintf(stderr, "tz-list: input line %lu: no TAB\n", n);
            return 1;
        }
        *tab = '\0';
        text = tab + 1;
        if (unescape(line) != 0 || strlen(line) != 1 || unescape(text) != 0) {
            fprintf(stderr, "tz-list: input line %lu: bad field\n", n);
            return 1;
        }
        ns = line[0];
        err = title ? tz_find_title_prefix(a, ns, text, &index)
                    : tz_find_path(a, ns, text, &index);
        if (err == TZ_ERR_NOT_FOUND) {
            printf("not-found\n");
        } else if (title && err == TZ_ERR_NO_TITLE_LIST) {
            printf("no-title-list\n");
        } else if (err != TZ_OK) {
            return fail(file, title ? "tz_find_title_prefix" : "tz_find_path",
                        err);
        } else if (!title) {
            printf("%" PRIu32 "\n", index);
        } else {
            tz_entry_info e;

            err = tz_entry(a, index, &e);
            if (err != TZ_OK)
                return fail(file, "tz_entry", err);
            put_escaped(&e.ns, 1);
            putchar('\t');
            put_escaped(e.title, e.title_len);
            putchar('\n');
            tz_entry_free(&e);
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    tz_archive *a;
    tz_error err;
    int code;

    if (argc != 3
        || (strcmp(argv[1], "list") != 0 && strcmp(argv[1], "find-path") != 0
            && strcmp(argv[1], "find-title") != 0)) {
        fprintf(stderr, "usage: tz-list list|find-path|find-title <file>\n");
        return 1;
    }
    err = tz_open(argv[2], &a);
    if (err != TZ_OK)
        return fail(argv[2], "tz_open", err);
    if (strcmp(argv[1], "list") == 0)
        code = cmd_list(a, argv[2]);
    else
        code = cmd_find(a, argv[2], strcmp(argv[1], "find-title") == 0);
    tz_close(a);
    if (fflush(stdout) != 0) {
        fprintf(stderr, "tz-list: cannot write the output\n");
        return 2;
    }
    return code;
}
