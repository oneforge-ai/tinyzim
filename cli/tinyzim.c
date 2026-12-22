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
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
    "A <path> or a <prefix> is \"<namespace>/<text>\" or \"<text>\".\n"
    "The <prefix> of find-article is a title in the namespace C.\n"
    "With <max> (1 or more), find-article prints at most <max> articles.\n"
    "Exit codes: 0 result, 1 not found, 2 cannot read the file, 64 wrong use.\n";

static int fail(const char *file, const char *what, tz_error err)
{
    fprintf(stderr, "tinyzim: %s: %s: %s\n", file, what, tz_strerror(err));
    return EXIT_UNREADABLE;
}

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


/* ---------------------------------------------------------------- main */

typedef struct command {
    const char *name;
    int args;      /* the number of arguments after the file */
    int optional;  /* the number of optional arguments after them */
} command;

static const command commands[] = {
    {"info", 0, 0}, {"ls", 0, 0}, {"cat", 1, 0}, {"find-title", 1, 0},
    {"find-article", 1, 1}, {"check", 0, 0},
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
