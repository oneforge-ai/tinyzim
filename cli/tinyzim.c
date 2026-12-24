/* tinyzim: the command-line tool of the library. It uses only
 * the public header include/tinyzim.h.
 *
 *   tinyzim info <file>               the header, the size, the MIME types
 *   tinyzim ls <file>                 one line for each entry
 *   tinyzim cat <file> <path>         the content of an entry, to stdout
 *   tinyzim find-title <file> <prefix>
 *                                     the first entry whose title starts
 *                                     with the exact bytes of the prefix
 *   tinyzim find-article <file> <prefix> [<max>]
 *                                     the first article (in the listing
 *                                     X/listing/titleOrdered/v1) whose
 *                                     title starts with the exact bytes of
 *                                     the prefix; with <max> (1 or more),
 *                                     the articles whose title starts with
 *                                     the prefix, at most <max> lines, in
 *                                     the order of the listing
 *   tinyzim check <file>              a full scan of the archive
 *
 * For find-article, the whole <prefix> is a title in the namespace C: it
 * has no namespace part. For the other commands, a <path> or a <prefix> is
 * "<namespace>/<text>" or "<text>". For
 * "<namespace>/<text>" (one byte before the "/"), the tool first looks in
 * that namespace. When it finds nothing there, or for "<text>", it looks
 * for the whole argument in the default namespace: "C" for an archive of
 * major version 6 and minor version 1 or more (the "new" namespaces), and
 * "A" for a different archive.
 *
 * The output of ls has the format of "zimref.py list": the fields index,
 * namespace, path, title, and the MIME type, "-> <index>" for a redirect,
 * or "deprecated 0x<mimetype>", separated by one TAB. In a namespace, a
 * path, a title, or a MIME type, each byte below 0x20, the byte 0x7f, and
 * the byte "\" are "\xNN". find-title and find-article write one line in
 * this format.
 *
 * Exit codes: 0 for a result; 1 for "not found"; 2 for a file that the
 * tool cannot read (also a check that finds a defect, an output that it
 * cannot write, and a <max> of find-article that is not a number of 1 or
 * more), with one line on stderr; 64 for a wrong use. */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "tinyzim.h"

#define EXIT_RESULT 0
#define EXIT_NOT_FOUND 1
#define EXIT_UNREADABLE 2
#define EXIT_USAGE 64

/* cat follows a chain of redirects for at most this number of steps. */
#define REDIRECT_STEPS_MAX 64

static const char *const usage_text =
    "usage: tinyzim info <file>\n"
    "       tinyzim ls <file>\n"
    "       tinyzim cat <file> <path>\n"
    "       tinyzim find-title <file> <prefix>\n"
    "       tinyzim find-article <file> <prefix> [<max>]\n"
    "       tinyzim check <file>\n"
    "       tinyzim extract <file> <folder>\n"
    "A <path> or a <prefix> is \"<namespace>/<text>\" or \"<text>\".\n"
    "The <prefix> of find-article is a title in the namespace C.\n"
    "With <max> (1 or more), find-article prints at most <max> articles.\n"
    "The <folder> of extract must be empty, or it must not exist.\n"
    "Exit codes: 0 result, 1 not found, 2 cannot read the file, 64 wrong use.\n";

static int fail(const char *file, const char *what, tz_error err)
{
    fprintf(stderr, "tinyzim: %s: %s: %s\n", file, what, tz_strerror(err));
    return EXIT_UNREADABLE;
}

static void put_escaped_to(FILE *out, const char *s, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];

        if (c < 0x20 || c == 0x7f || c == '\\')
            fprintf(out, "\\x%02x", (unsigned)c);
        else
            putc(c, out);
    }
}

static void put_escaped(const char *s, size_t n)
{
    put_escaped_to(stdout, s, n);
}

static void put_hex(const uint8_t *b, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
        printf("%02x", (unsigned)b[i]);
}

/* One line in the format of "zimref.py list". */
static tz_error put_entry(const tz_archive *a, const tz_entry_info *e)
{
    const char *mime;
    tz_error err;

    printf("%" PRIu32 "\t", e->index);
    put_escaped(&e->ns, 1);
    putchar('\t');
    put_escaped(e->path, e->path_len);
    putchar('\t');
    put_escaped(e->title, e->title_len);
    putchar('\t');
    switch (e->kind) {
    case TZ_ENTRY_REDIRECT:
        printf("-> %" PRIu32, e->redirect_index);
        break;
    case TZ_ENTRY_DEPRECATED:
        printf("deprecated 0x%04x", (unsigned)e->mime_field);
        break;
    case TZ_ENTRY_CONTENT:
        err = tz_mime(a, e->mime_field, &mime);
        if (err != TZ_OK)
            return err;
        put_escaped(mime, strlen(mime));
        break;
    }
    putchar('\n');
    return TZ_OK;
}

/* The namespace of the content of the archive: "C" for the "new"
 * namespaces (major version 6, minor version 1 or more), "A" else. */
static char default_ns(const tz_archive *a)
{
    const tz_header_fields *h = tz_header(a);

    return (h->major_version > 6
            || (h->major_version == 6 && h->minor_version >= 1)) ? 'C' : 'A';
}

typedef tz_error (*find_fn)(const tz_archive *, char, const char *,
                            uint32_t *);

/* Finds an argument "<namespace>/<text>" or "<text>" (see the top of the
 * file). TZ_ERR_NOT_FOUND when no namespace has it. */
static tz_error find_arg(const tz_archive *a, const char *arg, find_fn find,
                         uint32_t *index)
{
    if (arg[0] != '\0' && arg[1] == '/') {
        tz_error err = find(a, arg[0], arg + 2, index);

        if (err != TZ_ERR_NOT_FOUND)
            return err;
    }
    return find(a, default_ns(a), arg, index);
}

static int cmd_info(tz_archive *a, const char *file)
{
    const tz_header_fields *h = tz_header(a);
    uint32_t i;

    printf("magicNumber %" PRIu32 "\n", h->magic_number);
    printf("majorVersion %u\n", (unsigned)h->major_version);
    printf("minorVersion %u\n", (unsigned)h->minor_version);
    printf("uuid ");
    put_hex(h->uuid, 16);
    printf("\n");
    printf("entryCount %" PRIu32 "\n", h->entry_count);
    printf("clusterCount %" PRIu32 "\n", h->cluster_count);
    printf("pathPtrPos %" PRIu64 "\n", h->path_ptr_pos);
    printf("titlePtrPos %" PRIu64 "\n", h->title_ptr_pos);
    printf("clusterPtrPos %" PRIu64 "\n", h->cluster_ptr_pos);
    printf("mimeListPos %" PRIu64 "\n", h->mime_list_pos);
    printf("mainPage %" PRIu32 "\n", h->main_page);
    printf("layoutPage %" PRIu32 "\n", h->layout_page);
    printf("checksumPos %" PRIu64 "\n", h->checksum_pos);
    printf("archiveSize %" PRIu64 "\n", tz_archive_size(a));
    for (i = 0; i < tz_mime_count(a); i++) {
        const char *mime;
        tz_error err = tz_mime(a, i, &mime);

        if (err != TZ_OK)
            return fail(file, "the MIME type list", err);
        printf("mimeType %" PRIu32 " ", i);
        put_escaped(mime, strlen(mime));
        putchar('\n');
    }
    return EXIT_RESULT;
}

static int cmd_ls(tz_archive *a, const char *file)
{
    uint32_t i, n = tz_entry_count(a);

    for (i = 0; i < n; i++) {
        tz_entry_info e;
        tz_error err = tz_entry(a, i, &e);

        if (err != TZ_OK) {
            fprintf(stderr, "tinyzim: %s: the entry %" PRIu32 ": %s\n", file,
                    i, tz_strerror(err));
            return EXIT_UNREADABLE;
        }
        err = put_entry(a, &e);
        tz_entry_free(&e);
        if (err != TZ_OK)
            return fail(file, "the MIME type of an entry", err);
    }
    return EXIT_RESULT;
}

static int cmd_cat(tz_archive *a, const char *file, const char *arg)
{
    uint32_t index, steps = 0;
    void *data;
    size_t size;
    tz_error err = find_arg(a, arg, tz_find_path, &index);

    if (err == TZ_ERR_NOT_FOUND) {
        fprintf(stderr, "tinyzim: %s: no entry has the path %s\n", file, arg);
        return EXIT_NOT_FOUND;
    }
    if (err != TZ_OK)
        return fail(file, "the path pointer list", err);
    for (;;) {
        tz_entry_info e;

        err = tz_entry(a, index, &e);
        if (err != TZ_OK)
            return fail(file, "an entry", err);
        if (e.kind != TZ_ENTRY_REDIRECT) {
            tz_entry_free(&e);
            break;
        }
        index = e.redirect_index;
        tz_entry_free(&e);
        if (++steps > REDIRECT_STEPS_MAX) {
            fprintf(stderr, "tinyzim: %s: %s: a chain of more than %d "
                    "redirects\n", file, arg, REDIRECT_STEPS_MAX);
            return EXIT_UNREADABLE;
        }
    }
    err = tz_content_alloc(a, index, &data, &size);
    if (err != TZ_OK)
        return fail(file, "the content", err);
    if (size > 0 && fwrite(data, 1, size, stdout) != size) {
        tz_content_free(data);
        fprintf(stderr, "tinyzim: cannot write the output\n");
        return EXIT_UNREADABLE;
    }
    tz_content_free(data);
    return EXIT_RESULT;
}

static int cmd_find_title(tz_archive *a, const char *file, const char *arg)
{
    uint32_t index;
    tz_entry_info e;
    tz_error err = find_arg(a, arg, tz_find_title_prefix, &index);

    if (err == TZ_ERR_NOT_FOUND) {
        fprintf(stderr, "tinyzim: %s: no title starts with %s\n", file, arg);
        return EXIT_NOT_FOUND;
    }
    if (err != TZ_OK)
        return fail(file, "the title pointer list", err);
    err = tz_entry(a, index, &e);
    if (err != TZ_OK)
        return fail(file, "an entry", err);
    err = put_entry(a, &e);
    tz_entry_free(&e);
    if (err != TZ_OK)
        return fail(file, "the MIME type of an entry", err);
    return EXIT_RESULT;
}

static int cmd_find_article(tz_archive *a, const char *file, const char *arg)
{
    uint32_t index;
    tz_entry_info e;
    tz_error err = tz_find_article_prefix(a, arg, &index);

    if (err == TZ_ERR_NOT_FOUND) {
        fprintf(stderr, "tinyzim: %s: no article title starts with %s\n",
                file, arg);
        return EXIT_NOT_FOUND;
    }
    if (err != TZ_OK)
        return fail(file, "the article listing", err);
    err = tz_entry(a, index, &e);
    if (err != TZ_OK)
        return fail(file, "an entry", err);
    err = put_entry(a, &e);
    tz_entry_free(&e);
    if (err != TZ_OK)
        return fail(file, "the MIME type of an entry", err);
    return EXIT_RESULT;
}

/* ---------------------------------------------------------------- check */

/* The key of the order of a list: "<namespace><text>". */
typedef struct key {
    char *bytes;
    size_t len;
    size_t cap;
} key;

/* Compares "<ns><text>" with the key k as unsigned bytes. */
static int compare_key(char ns, const char *text, size_t len, const key *k)
{
    unsigned char x = (unsigned char)ns, y = (unsigned char)k->bytes[0];
    size_t n = len < k->len - 1 ? len : k->len - 1;
    int c;

    if (x != y)
        return x < y ? -1 : 1;
    c = n == 0 ? 0 : memcmp(text, k->bytes + 1, n);
    if (c != 0)
        return c < 0 ? -1 : 1;
    if (len == k->len - 1)
        return 0;
    return len < k->len - 1 ? -1 : 1;
}

/* Sets the key k to "<ns><text>". 0 on success, -1 when malloc fails. */
static int set_key(key *k, char ns, const char *text, size_t len)
{
    if (len + 1 > k->cap) {
        char *p = realloc(k->bytes, len + 1);

        if (p == NULL)
            return -1;
        k->bytes = p;
        k->cap = len + 1;
    }
    k->bytes[0] = ns;
    memcpy(k->bytes + 1, text, len);
    k->len = len + 1;
    return 0;
}

static int defect(const char *file, const char *text, uint32_t number)
{
    fprintf(stderr, "tinyzim: %s: check: %s %" PRIu32 "\n", file, text,
            number);
    return EXIT_UNREADABLE;
}

/* The header (the specification, "Header" and "MIME Type List"). "The MIME
 * type list always follows directly after the header": mimeListPos is the
 * length of the header, 80. mainPage is an entry, or 0xffffffff "if no main
 * page". tz_open does not refuse these files: a reader can read them. */
static int check_header(tz_archive *a, const char *file)
{
    const tz_header_fields *h = tz_header(a);

    if (h->mime_list_pos != 80) {
        fprintf(stderr, "tinyzim: %s: check: mimeListPos is %" PRIu64
                ", not 80\n", file, h->mime_list_pos);
        return EXIT_UNREADABLE;
    }
    if (h->main_page != UINT32_MAX && h->main_page >= h->entry_count) {
        fprintf(stderr, "tinyzim: %s: check: mainPage is %" PRIu32
                ", and entryCount is %" PRIu32 "\n", file, h->main_page,
                h->entry_count);
        return EXIT_UNREADABLE;
    }
    return EXIT_RESULT;
}

static int no_memory(const char *file)
{
    return fail(file, "check", TZ_ERR_NOMEM);
}

/* The state of an entry in the check of the redirects. */
enum {
    REDIRECT_OPEN = 0,  /* not checked yet */
    REDIRECT_WALK = 1,  /* on the chain that the check follows now */
    REDIRECT_DONE = 2   /* the chain ends at a content entry */
};

/* The kinds of the entries, the targets of the redirects, and the state of
 * the check. */
typedef struct scan {
    unsigned char *kind;
    uint32_t *target;
    unsigned char *state;
} scan;

static void scan_free(scan *s)
{
    free(s->kind);
    free(s->target);
    free(s->state);
}

/* Each chain of redirects ends at a content entry: no loop, and no
 * deprecated entry at the end. */
static int check_redirects(const scan *s, uint32_t n, const char *file,
                           uint32_t *redirects)
{
    uint32_t i;

    *redirects = 0;
    for (i = 0; i < n; i++) {
        uint32_t j = i;

        if (s->kind[i] != TZ_ENTRY_REDIRECT)
            continue;
        (*redirects)++;
        if (s->state[i] == REDIRECT_DONE)
            continue;
        while (s->kind[j] == TZ_ENTRY_REDIRECT
               && s->state[j] == REDIRECT_OPEN) {
            s->state[j] = REDIRECT_WALK;
            j = s->target[j];
        }
        if (s->kind[j] == TZ_ENTRY_REDIRECT && s->state[j] == REDIRECT_WALK)
            return defect(file, "a loop of redirects from the entry", i);
        if (s->kind[j] == TZ_ENTRY_DEPRECATED)
            return defect(file, "a chain of redirects to a deprecated entry "
                          "from the entry", i);
        for (j = i; s->kind[j] == TZ_ENTRY_REDIRECT
                    && s->state[j] == REDIRECT_WALK; j = s->target[j])
            s->state[j] = REDIRECT_DONE;
    }
    return EXIT_RESULT;
}

/* The title pointer list: each entry one time, in the order of
 * "<namespace><title>". Deprecated entries are not in the order check.
 * *present is 0 when the archive has no title pointer list. */
static int check_titles(tz_archive *a, uint32_t n, const char *file,
                        int *present)
{
    unsigned char *seen;
    key last = {NULL, 0, 0};
    uint32_t k, index;
    int code = EXIT_RESULT;
    tz_error err;

    *present = 1;
    /* A titlePtrPos that is not the value of "no list", with a list out of
     * the archive, is a defect (tz_title_list). */
    err = tz_title_list(a);
    if (err == TZ_ERR_NO_TITLE_LIST) {
        *present = 0;
        return EXIT_RESULT;
    }
    if (err != TZ_OK)
        return fail(file, "check: the title pointer list", err);
    seen = calloc((size_t)n / 8 + 1, 1);
    if (seen == NULL)
        return no_memory(file);
    for (k = 0; k < n && code == EXIT_RESULT; k++) {
        tz_entry_info e;

        err = tz_title_index(a, k, &index);
        if (err != TZ_OK) {
            code = fail(file, "check: the title pointer list", err);
            break;
        }
        if (seen[index / 8] & (1u << (index % 8))) {
            code = defect(file, "the title pointer list has two times the "
                          "entry", index);
            break;
        }
        seen[index / 8] |= (unsigned char)(1u << (index % 8));
        err = tz_entry(a, index, &e);
        if (err != TZ_OK) {
            code = fail(file, "check: an entry of the title pointer list",
                        err);
            break;
        }
        if (e.kind != TZ_ENTRY_DEPRECATED) {
            if (last.len > 0 && compare_key(e.ns, e.title, e.title_len,
                                            &last) < 0)
                code = defect(file, "the title pointer list is not in order "
                              "at the position", k);
            else if (set_key(&last, e.ns, e.title, e.title_len) != 0)
                code = no_memory(file);
        }
        tz_entry_free(&e);
    }
    free(seen);
    free(last.bytes);
    return code;
}

/* The path of the listing of all entries, in the namespace X (the page
 * "Search indexes"). */
#define TITLE_LIST_V0_PATH "listing/titleOrdered/v0"

/* Reads the content of the listing X/<path> at index into *data. The
 * size must be a multiple of 4. */
static int read_listing(tz_archive *a, const char *file, const char *path,
                        uint32_t index, unsigned char **data, size_t *size)
{
    void *p;
    tz_error err = tz_content_alloc(a, index, &p, size);

    if (err != TZ_OK) {
        fprintf(stderr, "tinyzim: %s: check: the listing X/%s: %s\n", file,
                path, tz_strerror(err));
        return EXIT_UNREADABLE;
    }
    *data = p;
    if (*size % 4 != 0) {
        tz_content_free(p);
        fprintf(stderr, "tinyzim: %s: check: the listing X/%s has %zu "
                "bytes, not a multiple of 4\n", file, path, *size);
        return EXIT_UNREADABLE;
    }
    return EXIT_RESULT;
}

/* X/listing/titleOrdered/v0 has the content of the title pointer list. */
static int check_v0(tz_archive *a, uint32_t n, const char *file,
                    uint32_t index)
{
    unsigned char *data;
    size_t size, k;
    int code = read_listing(a, file, TITLE_LIST_V0_PATH, index, &data, &size);

    if (code != EXIT_RESULT)
        return code;
    if (size / 4 != n) {
        fprintf(stderr, "tinyzim: %s: check: the listing X/%s has %zu items, "
                "not entryCount %" PRIu32 "\n", file, TITLE_LIST_V0_PATH,
                size / 4, n);
        code = EXIT_UNREADABLE;
    }
    for (k = 0; code == EXIT_RESULT && k < size / 4; k++) {
        const unsigned char *p = data + 4 * k;
        uint32_t item = (uint32_t)p[0] | (uint32_t)p[1] << 8
                        | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
        uint32_t title;
        tz_error err = tz_title_index(a, (uint32_t)k, &title);

        if (err != TZ_OK)
            code = fail(file, "check: the title pointer list", err);
        else if (item != title)
            code = defect(file, "the listing X/" TITLE_LIST_V0_PATH
                          " differs from the title pointer list at the "
                          "position", (uint32_t)k);
    }
    tz_content_free(data);
    return code;
}

/* X/listing/titleOrdered/v1: each item is less than entryCount, is in the
 * namespace C, and the items are in the order of "<title>". The library
 * reads the listing too (tz_find_article_prefix), with its checks: no
 * compression, and the size. */
static int check_v1(tz_archive *a, uint32_t n, const char *file,
                    uint32_t index)
{
    unsigned char *data;
    size_t size, k;
    key last = {NULL, 0, 0};
    uint32_t found;
    int code;
    tz_error err = tz_find_article_prefix(a, "", &found);

    if (err != TZ_OK && err != TZ_ERR_NOT_FOUND)
        return fail(file, "check: the article listing", err);
    code = read_listing(a, file, TZ_ARTICLE_LIST_PATH, index, &data, &size);
    if (code != EXIT_RESULT)
        return code;
    for (k = 0; code == EXIT_RESULT && k < size / 4; k++) {
        const unsigned char *p = data + 4 * k;
        uint32_t item = (uint32_t)p[0] | (uint32_t)p[1] << 8
                        | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
        tz_entry_info e;

        if (item >= n) {
            code = defect(file, "the listing X/" TZ_ARTICLE_LIST_PATH
                          " has an entry number of entryCount or more at "
                          "the position", (uint32_t)k);
            break;
        }
        err = tz_entry(a, item, &e);
        if (err != TZ_OK) {
            code = fail(file, "check: an entry of the article listing", err);
            break;
        }
        if (e.ns != 'C')
            code = defect(file, "the listing X/" TZ_ARTICLE_LIST_PATH
                          " has an entry that is not in the namespace C at "
                          "the position", (uint32_t)k);
        else if (last.len > 0
                 && compare_key('C', e.title, e.title_len, &last) < 0)
            code = defect(file, "the listing X/" TZ_ARTICLE_LIST_PATH
                          " is not in order at the position", (uint32_t)k);
        else if (set_key(&last, 'C', e.title, e.title_len) != 0)
            code = no_memory(file);
        tz_entry_free(&e);
    }
    free(last.bytes);
    tz_content_free(data);
    return code;
}

/* The listings of the page "Search indexes", when they are in the archive.
 * titles is 0 when the archive has no title pointer list. */
static int check_listings(tz_archive *a, uint32_t n, const char *file,
                          int titles)
{
    uint32_t index;
    int code;
    tz_error err = tz_find_path(a, 'X', TITLE_LIST_V0_PATH, &index);

    if (err == TZ_OK && titles) {
        code = check_v0(a, n, file, index);
        if (code != EXIT_RESULT)
            return code;
    } else if (err != TZ_OK && err != TZ_ERR_NOT_FOUND) {
        return fail(file, "check: the path pointer list", err);
    }
    err = tz_find_path(a, 'X', TZ_ARTICLE_LIST_PATH, &index);
    if (err == TZ_ERR_NOT_FOUND)
        return EXIT_RESULT;
    if (err != TZ_OK)
        return fail(file, "check: the path pointer list", err);
    return check_v1(a, n, file, index);
}

/* The place of the content of one content entry. */
typedef struct blob_ref {
    uint32_t cluster;
    uint32_t blob;
    uint32_t index;  /* the entry */
} blob_ref;

static int compare_ref(const void *x, const void *y)
{
    const blob_ref *p = x, *q = y;

    if (p->cluster != q->cluster)
        return p->cluster < q->cluster ? -1 : 1;
    if (p->blob != q->blob)
        return p->blob < q->blob ? -1 : 1;
    if (p->index != q->index)
        return p->index < q->index ? -1 : 1;
    return 0;
}

/* The length of the buffer of check for the parts of blobs. */
#define CHECK_PART 65536u

/* The content of each content entry: the reader reads each cluster that
 * has a content entry one time, in the order (cluster, blob), from its
 * first blob to the end of its last blob that an entry uses. *bytes is the
 * sum of the sizes of the contents (a blob that two entries use counts two
 * times). An error names the first entry, in this order, whose content the
 * reader cannot read. */
static int check_contents(tz_archive *a, blob_ref *refs, uint32_t count,
                          const char *file, uint64_t *bytes)
{
    unsigned char *buf;
    uint32_t j = 0;
    tz_error err = TZ_OK;

    *bytes = 0;
    qsort(refs, count, sizeof(*refs), compare_ref);
    buf = malloc(CHECK_PART);
    if (buf == NULL)
        return no_memory(file);
    while (j < count && err == TZ_OK) {
        uint32_t cluster = refs[j].cluster;
        tz_cluster_reader *r;
        tz_blob_part part;

        err = tz_cluster_open(a, cluster, &r);
        while (err == TZ_OK && j < count && refs[j].cluster == cluster) {
            err = tz_cluster_next(r, buf, CHECK_PART, &part);
            if (err == TZ_OK && part.end)
                err = TZ_ERR_FORMAT; /* the blob is not in the cluster */
            if (err != TZ_OK || part.offset + part.length < part.blob_size)
                continue;
            /* The blob part.blob is complete. */
            while (j < count && refs[j].cluster == cluster
                   && refs[j].blob == part.blob) {
                *bytes += part.blob_size;
                j++;
            }
        }
        tz_cluster_close(r);
    }
    free(buf);
    if (err != TZ_OK) {
        fprintf(stderr, "tinyzim: %s: check: the content of the entry "
                "%" PRIu32 ": %s\n", file, refs[j].index, tz_strerror(err));
        return EXIT_UNREADABLE;
    }
    return EXIT_RESULT;
}

/* Each cluster of the cluster pointer list that no entry uses: the reader
 * opens it (the pointer, the information byte, and the blob offsets), and
 * reads no blob. check_contents opened the other clusters, and it sorted
 * refs by the cluster. */
static int check_unused_clusters(tz_archive *a, const blob_ref *refs,
                                 uint32_t count, const char *file)
{
    uint32_t c, j = 0, n = tz_header(a)->cluster_count;

    for (c = 0; c < n; c++) {
        tz_cluster_reader *r;
        tz_error err;

        if (j < count && refs[j].cluster == c) {
            while (j < count && refs[j].cluster == c)
                j++;
            continue;
        }
        err = tz_cluster_open(a, c, &r);
        if (err != TZ_OK) {
            fprintf(stderr, "tinyzim: %s: check: the cluster %" PRIu32
                    ", which no entry uses: %s\n", file, c,
                    tz_strerror(err));
            return EXIT_UNREADABLE;
        }
        tz_cluster_close(r);
    }
    return EXIT_RESULT;
}

static int cmd_check(tz_archive *a, const char *file)
{
    uint32_t i, n = tz_entry_count(a), contents = 0, deprecated = 0;
    uint32_t redirects;
    uint64_t bytes = 0;
    uint8_t stored[16], computed[16];
    scan s;
    blob_ref *refs;
    key last = {NULL, 0, 0};
    int code = EXIT_RESULT, titles;
    tz_error err;

    code = check_header(a, file);
    if (code != EXIT_RESULT)
        return code;

    /* Each entry, the order of the path pointer list, and each content.
     * With a 32-bit size_t, the sizes of the lists must not wrap. */
    if ((uint64_t)n + 1 > (uint64_t)(SIZE_MAX / sizeof(blob_ref)))
        return no_memory(file);
    s.kind = malloc((size_t)n + 1);
    s.target = malloc(((size_t)n + 1) * sizeof(uint32_t));
    s.state = calloc((size_t)n + 1, 1);
    refs = malloc(((size_t)n + 1) * sizeof(blob_ref));
    if (s.kind == NULL || s.target == NULL || s.state == NULL
        || refs == NULL) {
        scan_free(&s);
        free(refs);
        return no_memory(file);
    }
    for (i = 0; i < n && code == EXIT_RESULT; i++) {
        tz_entry_info e;

        err = tz_entry(a, i, &e);
        if (err != TZ_OK) {
            fprintf(stderr, "tinyzim: %s: check: the entry %" PRIu32 ": %s\n",
                    file, i, tz_strerror(err));
            code = EXIT_UNREADABLE;
            break;
        }
        s.kind[i] = (unsigned char)e.kind;
        /* tz_entry sets redirect_index for a redirect only. */
        s.target[i] = e.kind == TZ_ENTRY_REDIRECT ? e.redirect_index : 0;
        if (e.kind == TZ_ENTRY_DEPRECATED) {
            deprecated++;
        } else if (last.len > 0
                   && compare_key(e.ns, e.path, e.path_len, &last) <= 0) {
            code = defect(file, "the path pointer list is not in order at "
                          "the entry", i);
        } else if (set_key(&last, e.ns, e.path, e.path_len) != 0) {
            code = no_memory(file);
        }
        if (code == EXIT_RESULT && e.kind == TZ_ENTRY_CONTENT) {
            refs[contents].cluster = e.cluster_number;
            refs[contents].blob = e.blob_number;
            refs[contents].index = i;
            contents++;
        }
        tz_entry_free(&e);
    }
    free(last.bytes);
    if (code == EXIT_RESULT)
        code = check_contents(a, refs, contents, file, &bytes);
    if (code == EXIT_RESULT)
        code = check_unused_clusters(a, refs, contents, file);
    free(refs);
    if (code == EXIT_RESULT)
        code = check_redirects(&s, n, file, &redirects);
    scan_free(&s);
    if (code != EXIT_RESULT)
        return code;

    code = check_titles(a, n, file, &titles);
    if (code != EXIT_RESULT)
        return code;
    code = check_listings(a, n, file, titles);
    if (code != EXIT_RESULT)
        return code;

    err = tz_checksum(a, stored, computed);
    if (err != TZ_OK)
        return fail(file, "check: the checksum", err);
    if (memcmp(stored, computed, 16) != 0) {
        fprintf(stderr, "tinyzim: %s: check: the MD5 of the archive is ",
                file);
        for (i = 0; i < 16; i++)
            fprintf(stderr, "%02x", (unsigned)computed[i]);
        fprintf(stderr, ", the checksum in the archive is ");
        for (i = 0; i < 16; i++)
            fprintf(stderr, "%02x", (unsigned)stored[i]);
        fprintf(stderr, "\n");
        return EXIT_UNREADABLE;
    }

    printf("entries %" PRIu32 ": %" PRIu32 " content, %" PRIu32
           " redirect, %" PRIu32 " deprecated\n", n, contents, redirects,
           deprecated);
    printf("content %" PRIu64 " bytes\n", bytes);
    printf("path list in order\n");
    printf(titles ? "title list in order\n" : "title list absent\n");
    printf("checksum equal ");
    put_hex(computed, 16);
    printf("\n");
    printf("ok\n");
    return EXIT_RESULT;
}

/* find-article with a <max>: the articles whose title starts with the
 * prefix, at most max lines, in the order of the listing. It finds the
 * listing one time (tz_list_open), finds the range of the prefix
 * (tz_list_prefix), and reads one item and one entry for each line. A
 * deprecated entry in the range is not an article: it gives no line. */
static int cmd_find_articles(tz_archive *a, const char *file, const char *arg,
                             uint64_t max)
{
    tz_list *list;
    uint64_t first, end, k;
    tz_error err = tz_list_open(a, TZ_LIST_ARTICLES, &list);
    int code = EXIT_RESULT;

    if (err != TZ_OK)
        return fail(file, "the article listing", err);
    err = tz_list_prefix(list, 'C', arg, &first, &end);
    if (err == TZ_ERR_NOT_FOUND) {
        tz_list_close(list);
        fprintf(stderr, "tinyzim: %s: no article title starts with %s\n",
                file, arg);
        return EXIT_NOT_FOUND;
    }
    if (err != TZ_OK) {
        tz_list_close(list);
        return fail(file, "the article listing", err);
    }
    for (k = first; k < end && max > 0 && code == EXIT_RESULT; k++) {
        uint32_t index;
        tz_entry_info e;

        err = tz_list_item(list, k, &index);
        if (err != TZ_OK) {
            code = fail(file, "an item of the article listing", err);
            break;
        }
        err = tz_entry(a, index, &e);
        if (err != TZ_OK) {
            code = fail(file, "an entry", err);
            break;
        }
        if (e.kind == TZ_ENTRY_DEPRECATED) {
            tz_entry_free(&e);
            continue;
        }
        max--;
        err = put_entry(a, &e);
        tz_entry_free(&e);
        if (err != TZ_OK)
            code = fail(file, "the MIME type of an entry", err);
    }
    tz_list_close(list);
    return code;
}

/* The <max> of find-article: decimal digits only, 1 or more, at most
 * UINT64_MAX. 0 on success; -1 else. */
static int parse_max(const char *s, uint64_t *max)
{
    uint64_t v = 0;

    if (*s == '\0')
        return -1;
    for (; *s != '\0'; s++) {
        unsigned d;

        if (*s < '0' || *s > '9')
            return -1;
        d = (unsigned)(*s - '0');
        if (v > (UINT64_MAX - d) / 10u)
            return -1;
        v = v * 10u + d;
    }
    if (v == 0)
        return -1;
    *max = v;
    return 0;
}

#define RESERVED_PREFIX "_tinyzim_"
#define NAMES_LIST RESERVED_PREFIX "names.tsv"
#define REDIRECTS_LIST RESERVED_PREFIX "redirects.tsv"
#define OLD_USER_NAMESPACES "-AIJ"
#define PART_MAX 255u
#define FOLDERS_MAX 1024u
#define EXTENSION_MAX 16u
#define NAMESPACE_FOLDER_LENGTH 2u
#define COPY_LENGTH 65536u

typedef struct file_name {
    char path[NAMESPACE_FOLDER_LENGTH + FOLDERS_MAX + 1 + PART_MAX + 1];
    size_t folders_length;
    int changed;
} file_name;

typedef struct ancestor {
    uint32_t index;
    size_t path_length;
} ancestor;

typedef struct ancestor_stack {
    ancestor *items;
    size_t count;
    size_t capacity;
} ancestor_stack;

typedef struct extraction {
    const tz_archive *archive;
    const char *file;
    const char *folder;
    unsigned char *is_also_folder;
    blob_ref *refs;
    uint32_t file_count;
    uint32_t changed_count;
    uint32_t redirect_count;
    int root;
    int open_folder;
    char open_folder_path[NAMESPACE_FOLDER_LENGTH + FOLDERS_MAX + 1];
    size_t open_folder_length;
    unsigned char buffer[COPY_LENGTH];
} extraction;

static int is_user_file(const tz_archive *a, const tz_entry_info *e)
{
    if (e->kind != TZ_ENTRY_CONTENT || e->ns == '\0')
        return 0;
    if (default_ns(a) == 'C')
        return e->ns == 'C';
    return strchr(OLD_USER_NAMESPACES, e->ns) != NULL;
}

static int is_usable_part(const char *part, size_t length)
{
    size_t reserved = strlen(RESERVED_PREFIX);

    if (length == 0 || length > PART_MAX)
        return 0;
    if (length == 1 && part[0] == '.')
        return 0;
    if (length == 2 && part[0] == '.' && part[1] == '.')
        return 0;
    return length < reserved || memcmp(part, RESERVED_PREFIX, reserved) != 0;
}

static size_t extension_length(const char *part, size_t length)
{
    size_t n;

    for (n = 1; n <= EXTENSION_MAX && n < length; n++)
        if (part[length - n] == '.')
            return n;
    return 0;
}

static int continues_utf8_character(char c)
{
    return ((unsigned char)c & 0xc0) == 0x80;
}

static void set_numbered_part(char *out, uint32_t index, const char *part,
                              size_t length)
{
    size_t start = (size_t)snprintf(out, PART_MAX + 1,
                                    RESERVED_PREFIX "%" PRIu32 "_", index);
    size_t stem = length, extension = 0;

    if (length > PART_MAX - start) {
        extension = extension_length(part, length);
        stem = PART_MAX - start - extension;
        while (stem > 0 && continues_utf8_character(part[stem]))
            stem--;
    }
    memcpy(out + start, part, stem);
    memcpy(out + start + stem, part + length - extension, extension);
    out[start + stem + extension] = '\0';
}

static void set_file_name(file_name *name, const tz_archive *a,
                          const tz_entry_info *e, int is_also_folder)
{
    const char *part = e->path, *end = e->path + e->path_len, *slash;
    char *out = name->path;
    size_t kept;

    while ((slash = memchr(part, '/', (size_t)(end - part))) != NULL
           && (size_t)(slash - e->path) <= FOLDERS_MAX
           && is_usable_part(part, (size_t)(slash - part)))
        part = slash + 1;
    if (default_ns(a) != 'C') {
        *out++ = e->ns;
        *out++ = '/';
    }
    kept = (size_t)(part - e->path);
    memcpy(out, e->path, kept);
    out += kept;
    name->folders_length = (size_t)(out - name->path);
    name->changed = is_also_folder || slash != NULL
                    || !is_usable_part(part, (size_t)(end - part));
    if (!name->changed) {
        memcpy(out, part, (size_t)(end - part));
        out[end - part] = '\0';
        return;
    }
    while (slash != NULL) {
        part = slash + 1;
        slash = memchr(part, '/', (size_t)(end - part));
    }
    set_numbered_part(out, e->index, part, (size_t)(end - part));
}

static int has_bit(const unsigned char *bits, uint32_t i)
{
    return (bits[i / 8] >> (i % 8)) & 1;
}

static void set_bit(unsigned char *bits, uint32_t i)
{
    bits[i / 8] |= (unsigned char)(1u << (i % 8));
}

static tz_error read_file_name(const extraction *x, uint32_t index,
                               file_name *name)
{
    tz_entry_info e;
    tz_error err = tz_entry(x->archive, index, &e);

    if (err != TZ_OK)
        return err;
    set_file_name(name, x->archive, &e, has_bit(x->is_also_folder, index));
    tz_entry_free(&e);
    return TZ_OK;
}

static int push_ancestor(ancestor_stack *stack, const tz_entry_info *e)
{
    if (stack->count == stack->capacity) {
        size_t capacity = stack->capacity * 2 + 16;
        ancestor *items = realloc(stack->items, capacity * sizeof(*items));

        if (items == NULL)
            return -1;
        stack->items = items;
        stack->capacity = capacity;
    }
    stack->items[stack->count].index = e->index;
    stack->items[stack->count].path_length = e->path_len;
    stack->count++;
    return 0;
}

static void keep_ancestors_of(ancestor_stack *stack, const key *last,
                              const tz_entry_info *e)
{
    size_t shared = 0, limit = 0;

    if (last->len == 0 || last->bytes[0] != e->ns) {
        stack->count = 0;
        return;
    }
    limit = last->len - 1 < e->path_len ? last->len - 1 : e->path_len;
    while (shared < limit && last->bytes[1 + shared] == e->path[shared])
        shared++;
    while (stack->count > 0
           && stack->items[stack->count - 1].path_length > shared)
        stack->count--;
}

static int cannot_read_entry(const char *file, uint32_t index, tz_error err)
{
    fprintf(stderr, "tinyzim: %s: the entry %" PRIu32 ": %s\n", file, index,
            tz_strerror(err));
    return EXIT_UNREADABLE;
}

static int plan_entry(extraction *x, ancestor_stack *stack, key *last,
                      const tz_entry_info *e)
{
    size_t k;

    if (last->len > 0 && compare_key(e->ns, e->path, e->path_len, last) <= 0) {
        fprintf(stderr, "tinyzim: %s: the path pointer list is not in order "
                "at the entry %" PRIu32 "\n", x->file, e->index);
        return EXIT_UNREADABLE;
    }
    keep_ancestors_of(stack, last, e);
    if (set_key(last, e->ns, e->path, e->path_len) != 0)
        return fail(x->file, "extract", TZ_ERR_NOMEM);
    if (!is_user_file(x->archive, e))
        return EXIT_RESULT;
    for (k = 0; k < stack->count; k++)
        if (e->path[stack->items[k].path_length] == '/')
            set_bit(x->is_also_folder, stack->items[k].index);
    if (push_ancestor(stack, e) != 0)
        return fail(x->file, "extract", TZ_ERR_NOMEM);
    x->refs[x->file_count].cluster = e->cluster_number;
    x->refs[x->file_count].blob = e->blob_number;
    x->refs[x->file_count].index = e->index;
    x->file_count++;
    return EXIT_RESULT;
}

static int plan_files(extraction *x)
{
    uint32_t i, n = tz_entry_count(x->archive);
    ancestor_stack stack = {NULL, 0, 0};
    key last = {NULL, 0, 0};
    int code = EXIT_RESULT;

    for (i = 0; i < n && code == EXIT_RESULT; i++) {
        tz_entry_info e;
        tz_error err = tz_entry(x->archive, i, &e);

        if (err != TZ_OK) {
            code = cannot_read_entry(x->file, i, err);
            break;
        }
        if (e.kind != TZ_ENTRY_DEPRECATED)
            code = plan_entry(x, &stack, &last, &e);
        tz_entry_free(&e);
    }
    free(stack.items);
    free(last.bytes);
    return code;
}

static int cannot_use_folder(const char *folder, const char *reason)
{
    fprintf(stderr, "tinyzim: cannot use the folder %s: %s\n", folder,
            reason);
    return EXIT_UNREADABLE;
}

static int check_folder_is_empty(const extraction *x)
{
    int fd = openat(x->root, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR *entries = fd < 0 ? NULL : fdopendir(fd);
    const struct dirent *entry;
    int code = EXIT_RESULT;

    if (entries == NULL) {
        code = cannot_use_folder(x->folder, strerror(errno));
        if (fd >= 0)
            close(fd);
        return code;
    }
    errno = 0;
    do
        entry = readdir(entries);
    while (entry != NULL && (strcmp(entry->d_name, ".") == 0
                             || strcmp(entry->d_name, "..") == 0));
    if (entry != NULL)
        code = cannot_use_folder(x->folder, "it is not empty");
    else if (errno != 0)
        code = cannot_use_folder(x->folder, strerror(errno));
    closedir(entries);
    return code;
}

static int open_root(extraction *x)
{
    if (mkdir(x->folder, 0777) != 0 && errno != EEXIST)
        return cannot_use_folder(x->folder, strerror(errno));
    x->root = open(x->folder, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (x->root < 0)
        return cannot_use_folder(x->folder, strerror(errno));
    return check_folder_is_empty(x);
}

static int cannot_write(const extraction *x, const char *path)
{
    const char *reason = strerror(errno);

    fprintf(stderr, "tinyzim: cannot write %s/", x->folder);
    put_escaped_to(stderr, path, strlen(path));
    fprintf(stderr, ": %s\n", reason);
    return EXIT_UNREADABLE;
}

static int create_in(int folder, const char *name)
{
    return openat(folder, name,
                  O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0666);
}

static int open_or_make_folder(int parent, const char *name)
{
    if (mkdirat(parent, name, 0777) != 0 && errno != EEXIST)
        return -1;
    return openat(parent, name,
                  O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
}

static void close_keeping_errno(int fd)
{
    int saved = errno;

    close(fd);
    errno = saved;
}

static int walk_folders(int root, const char *path, size_t length)
{
    char part[PART_MAX + 1];
    const char *end = path + length;
    int fd = root;

    while (path < end) {
        size_t n = strcspn(path, "/");
        int next;

        memcpy(part, path, n);
        part[n] = '\0';
        next = open_or_make_folder(fd, part);
        if (fd != root)
            close_keeping_errno(fd);
        if (next < 0)
            return -1;
        fd = next;
        path += n + 1;
    }
    return fd;
}

static void leave_open_folder(extraction *x)
{
    if (x->open_folder >= 0 && x->open_folder != x->root)
        close(x->open_folder);
    x->open_folder = -1;
}

static int enter_folder_of(extraction *x, const file_name *name)
{
    size_t length = name->folders_length;

    if (x->open_folder >= 0 && x->open_folder_length == length
        && memcmp(x->open_folder_path, name->path, length) == 0)
        return x->open_folder;
    leave_open_folder(x);
    x->open_folder = walk_folders(x->root, name->path, length);
    memcpy(x->open_folder_path, name->path, length);
    x->open_folder_length = length;
    return x->open_folder;
}

static int create_file(extraction *x, const file_name *name)
{
    int folder = enter_folder_of(x, name);

    return folder < 0 ? -1 : create_in(folder,
                                       name->path + name->folders_length);
}

static int write_all(int fd, const unsigned char *data, size_t length)
{
    while (length > 0) {
        ssize_t n = write(fd, data, length);

        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return -1;
        data += n;
        length -= (size_t)n;
    }
    return 0;
}

static int copy_all(extraction *x, int from, int to)
{
    off_t at = 0;

    for (;;) {
        ssize_t n = pread(from, x->buffer, sizeof(x->buffer), at);

        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return (int)n;
        if (write_all(to, x->buffer, (size_t)n) != 0)
            return -1;
        at += n;
    }
}

static int copy_to_entry(extraction *x, int from, uint32_t index)
{
    file_name name;
    int to, result;
    tz_error err = read_file_name(x, index, &name);

    if (err != TZ_OK)
        return cannot_read_entry(x->file, index, err);
    to = create_file(x, &name);
    if (to < 0)
        return cannot_write(x, name.path);
    result = copy_all(x, from, to);
    if (result != 0)
        close_keeping_errno(to);
    else
        result = close(to);
    return result != 0 ? cannot_write(x, name.path) : EXIT_RESULT;
}

static int write_rest_of_blob(extraction *x, tz_cluster_reader *reader, int fd,
                              const file_name *name, tz_blob_part part,
                              tz_error *err)
{
    for (;;) {
        if (write_all(fd, x->buffer, part.length) != 0)
            return cannot_write(x, name->path);
        if (part.offset + part.length == part.blob_size)
            return EXIT_RESULT;
        *err = tz_cluster_next(reader, x->buffer, sizeof(x->buffer), &part);
        if (*err != TZ_OK)
            return EXIT_RESULT;
    }
}

static int write_blob(extraction *x, tz_cluster_reader *reader,
                      const blob_ref *refs, uint32_t count,
                      const tz_blob_part *first, tz_error *err)
{
    file_name name;
    uint32_t j;
    int fd, code;

    *err = read_file_name(x, refs[0].index, &name);
    if (*err != TZ_OK)
        return EXIT_RESULT;
    fd = create_file(x, &name);
    if (fd < 0)
        return cannot_write(x, name.path);
    code = write_rest_of_blob(x, reader, fd, &name, *first, err);
    for (j = 1; j < count && code == EXIT_RESULT && *err == TZ_OK; j++)
        code = copy_to_entry(x, fd, refs[j].index);
    if (close(fd) != 0 && code == EXIT_RESULT)
        code = cannot_write(x, name.path);
    return code;
}

static uint32_t count_same_blob(const blob_ref *refs, uint32_t count)
{
    uint32_t n = 1;

    while (n < count && refs[n].blob == refs[0].blob)
        n++;
    return n;
}

static int write_cluster(extraction *x, const blob_ref *refs, uint32_t count)
{
    tz_cluster_reader *reader;
    tz_blob_part part = {0, 0, 0, 0, 0};
    uint32_t j = 0;
    int code = EXIT_RESULT;
    tz_error err = tz_cluster_open(x->archive, refs[0].cluster, &reader);

    while (err == TZ_OK && code == EXIT_RESULT) {
        err = tz_cluster_next(reader, x->buffer, sizeof(x->buffer), &part);
        if (err != TZ_OK || part.end)
            break;
        if (j < count && part.blob == refs[j].blob) {
            uint32_t same = count_same_blob(refs + j, count - j);

            code = write_blob(x, reader, refs + j, same, &part, &err);
            if (err == TZ_OK)
                j += same;
        }
    }
    tz_cluster_close(reader);
    if (code != EXIT_RESULT)
        return code;
    if (err == TZ_OK && j < count)
        err = TZ_ERR_FORMAT;
    if (err != TZ_OK) {
        fprintf(stderr, "tinyzim: %s: the cluster %" PRIu32 ": %s\n", x->file,
                refs[0].cluster, tz_strerror(err));
        return EXIT_UNREADABLE;
    }
    return EXIT_RESULT;
}

static int write_files(extraction *x)
{
    uint32_t start = 0;
    int code = EXIT_RESULT;

    if (x->file_count > 0)
        qsort(x->refs, x->file_count, sizeof(*x->refs), compare_ref);
    while (start < x->file_count && code == EXIT_RESULT) {
        uint32_t end = start + 1;

        while (end < x->file_count
               && x->refs[end].cluster == x->refs[start].cluster)
            end++;
        code = write_cluster(x, x->refs + start, end - start);
        start = end;
    }
    return code;
}

static void put_original_name(FILE *out, const tz_entry_info *e)
{
    put_escaped_to(out, &e->ns, 1);
    putc('\t', out);
    put_escaped_to(out, e->path, e->path_len);
    putc('\t', out);
}

static void put_name_line(extraction *x, FILE *out, const tz_entry_info *e)
{
    file_name name;

    set_file_name(&name, x->archive, e, has_bit(x->is_also_folder, e->index));
    if (!name.changed)
        return;
    x->changed_count++;
    put_original_name(out, e);
    put_escaped_to(out, name.path, strlen(name.path));
    putc('\n', out);
}

static tz_error put_file_of_redirect(const extraction *x, FILE *out,
                                     const tz_entry_info *redirect)
{
    uint32_t index = redirect->redirect_index;
    int steps;

    for (steps = 0; steps < REDIRECT_STEPS_MAX; steps++) {
        file_name name;
        tz_entry_info e;
        tz_error err = tz_entry(x->archive, index, &e);

        if (err != TZ_OK)
            return err;
        if (steps == 0)
            put_original_name(out, &e);
        if (is_user_file(x->archive, &e)) {
            set_file_name(&name, x->archive, &e,
                          has_bit(x->is_also_folder, index));
            put_escaped_to(out, name.path, strlen(name.path));
        }
        tz_entry_free(&e);
        if (e.kind != TZ_ENTRY_REDIRECT)
            break;
        index = e.redirect_index;
    }
    return TZ_OK;
}

static tz_error put_redirect_line(extraction *x, FILE *out,
                                  const tz_entry_info *e)
{
    tz_error err;

    x->redirect_count++;
    put_original_name(out, e);
    err = put_file_of_redirect(x, out, e);
    putc('\n', out);
    return err;
}

static FILE *create_list(const extraction *x, const char *name)
{
    int fd = create_in(x->root, name);
    FILE *list = fd < 0 ? NULL : fdopen(fd, "w");

    if (list == NULL && fd >= 0)
        close_keeping_errno(fd);
    return list;
}

static int close_list(const extraction *x, FILE *list, const char *name)
{
    int failed = ferror(list);

    if (fclose(list) != 0 || failed)
        return cannot_write(x, name);
    return EXIT_RESULT;
}

static int put_lists(extraction *x, FILE *names, FILE *redirects)
{
    uint32_t i, n = tz_entry_count(x->archive);

    for (i = 0; i < n; i++) {
        tz_entry_info e;
        tz_error err = tz_entry(x->archive, i, &e);

        if (err == TZ_OK && is_user_file(x->archive, &e))
            put_name_line(x, names, &e);
        if (err == TZ_OK && e.kind == TZ_ENTRY_REDIRECT)
            err = put_redirect_line(x, redirects, &e);
        tz_entry_free(&e);
        if (err != TZ_OK)
            return cannot_read_entry(x->file, i, err);
    }
    return EXIT_RESULT;
}

static int write_lists(extraction *x)
{
    FILE *names, *redirects;
    int code;

    names = create_list(x, NAMES_LIST);
    if (names == NULL)
        return cannot_write(x, NAMES_LIST);
    redirects = create_list(x, REDIRECTS_LIST);
    if (redirects == NULL) {
        code = cannot_write(x, REDIRECTS_LIST);
        fclose(names);
        return code;
    }
    code = put_lists(x, names, redirects);
    if (code != EXIT_RESULT) {
        fclose(names);
        fclose(redirects);
        return code;
    }
    code = close_list(x, names, NAMES_LIST);
    if (code != EXIT_RESULT) {
        fclose(redirects);
        return code;
    }
    return close_list(x, redirects, REDIRECTS_LIST);
}

static int extract_all(extraction *x)
{
    int code = plan_files(x);

    if (code == EXIT_RESULT)
        code = open_root(x);
    if (code == EXIT_RESULT)
        code = write_lists(x);
    if (code == EXIT_RESULT)
        code = write_files(x);
    if (code == EXIT_RESULT)
        printf("files %" PRIu32 "\nchanged names %" PRIu32
               "\nredirects %" PRIu32 "\n", x->file_count, x->changed_count,
               x->redirect_count);
    return code;
}

static int cmd_extract(tz_archive *a, const char *file, const char *folder)
{
    uint32_t n = tz_entry_count(a);
    extraction *x;
    int code;

    if ((uint64_t)n + 1 > (uint64_t)(SIZE_MAX / sizeof(blob_ref)))
        return fail(file, "extract", TZ_ERR_NOMEM);
    x = calloc(1, sizeof(*x));
    if (x == NULL)
        return fail(file, "extract", TZ_ERR_NOMEM);
    x->archive = a;
    x->file = file;
    x->folder = folder;
    x->root = -1;
    x->open_folder = -1;
    x->is_also_folder = calloc((size_t)n / 8 + 1, 1);
    x->refs = malloc(((size_t)n + 1) * sizeof(*x->refs));
    if (x->is_also_folder == NULL || x->refs == NULL)
        code = fail(file, "extract", TZ_ERR_NOMEM);
    else
        code = extract_all(x);
    leave_open_folder(x);
    if (x->root >= 0)
        close(x->root);
    free(x->is_also_folder);
    free(x->refs);
    free(x);
    return code;
}

/* ---------------------------------------------------------------- main */

typedef struct command {
    const char *name;
    int args;      /* the number of arguments after the file */
    int optional;  /* the number of optional arguments after them */
} command;

static const command commands[] = {
    {"info", 0, 0}, {"ls", 0, 0}, {"cat", 1, 0}, {"find-title", 1, 0},
    {"find-article", 1, 1}, {"check", 0, 0}, {"extract", 1, 0},
};

int main(int argc, char **argv)
{
    const command *cmd = NULL;
    tz_archive *a;
    tz_error err;
    uint64_t max = 0;
    size_t k;
    int code;

    if (argc == 2 && (strcmp(argv[1], "-h") == 0
                      || strcmp(argv[1], "--help") == 0)) {
        fputs(usage_text, stdout);
        return EXIT_RESULT;
    }
    for (k = 0; argc >= 2 && k < sizeof(commands) / sizeof(commands[0]); k++)
        if (strcmp(argv[1], commands[k].name) == 0)
            cmd = &commands[k];
    if (cmd == NULL || argc < 3 + cmd->args
        || argc > 3 + cmd->args + cmd->optional) {
        fputs(usage_text, stderr);
        return EXIT_USAGE;
    }
    /* The <max> of find-article: checked before the file is opened. */
    if (argc == 5 && parse_max(argv[4], &max) != 0) {
        fprintf(stderr, "tinyzim: the <max> of find-article must be a "
                "number of 1 or more: %s\n", argv[4]);
        return EXIT_UNREADABLE;
    }
    err = tz_open(argv[2], &a);
    if (err != TZ_OK)
        return fail(argv[2], "open", err);
    if (strcmp(cmd->name, "info") == 0)
        code = cmd_info(a, argv[2]);
    else if (strcmp(cmd->name, "ls") == 0)
        code = cmd_ls(a, argv[2]);
    else if (strcmp(cmd->name, "cat") == 0)
        code = cmd_cat(a, argv[2], argv[3]);
    else if (strcmp(cmd->name, "find-title") == 0)
        code = cmd_find_title(a, argv[2], argv[3]);
    else if (strcmp(cmd->name, "find-article") == 0 && argc == 5)
        code = cmd_find_articles(a, argv[2], argv[3], max);
    else if (strcmp(cmd->name, "find-article") == 0)
        code = cmd_find_article(a, argv[2], argv[3]);
    else if (strcmp(cmd->name, "extract") == 0)
        code = cmd_extract(a, argv[2], argv[3]);
    else
        code = cmd_check(a, argv[2]);
    tz_close(a);
    if (fflush(stdout) != 0 || ferror(stdout)) {
        if (code == EXIT_RESULT)
            fprintf(stderr, "tinyzim: cannot write the output\n");
        return EXIT_UNREADABLE;
    }
    return code;
}
