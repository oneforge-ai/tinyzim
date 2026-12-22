/* The unit test of the entries of tinyzim: tz_entry_count,
 * tz_entry, tz_find_path, and tz_find_title_prefix, on small archives that
 * the test writes into a new folder of $TMPDIR (or /tmp). The make targets
 * check and check-m32 run it. It prints one line for each failed check,
 * and "test_entries: ok" at the end. Exit code 0 when each check passes. */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "tinyzim.h"

static int failures;
static int checks;
static char dir[4096];

#define CHECK(cond)                                                        \
    do {                                                                   \
        checks++;                                                          \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__,       \
                    #cond);                                                \
        }                                                                  \
    } while (0)

static void put16(unsigned char *p, uint16_t v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static void put32(unsigned char *p, uint32_t v)
{
    put16(p, (uint16_t)v);
    put16(p + 2, (uint16_t)(v >> 16));
}

static void put64(unsigned char *p, uint64_t v)
{
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

/* One directory entry of the test archive. */
struct spec {
    char ns;
    const char *path;
    const char *title;      /* "" in the archive: the path is the title */
    uint16_t mime;          /* 0xffff redirect, 0xfffe deprecated */
    uint32_t target;        /* redirect */
    uint32_t cluster, blob; /* content */
    unsigned param_len;
};

/* In the order of "<namespace><path>". */
static const struct spec ENTRIES[] = {
    {'A', "apple", "Apple pie", 0, 0, 0, 0, 0},
    {'A', "banana", "", 1, 0, 1, 3, 0},
    {'A', "cherry", "Apple tart", 0xffff, 0, 0, 0, 0},
    {'A', "zeta", "\xc3\xa9" "clair", 0, 0, 1, 0, 0},
    {'B', "apple", "Apple", 1, 0, 0, 1, 0},
    {'M', "Title", "", 0, 0, 0, 2, 2},
    {'Z', "", "", 0xfffe, 0, 0, 0, 0},
};
#define N_ENTRIES 7u
/* The order of "<namespace><title>": the indexes of the entries. */
static const uint32_t TITLES[N_ENTRIES] = {0, 2, 1, 3, 4, 5, 6};

static const char MIMES[] = "text/html\0image/png\0";

/* The positions in the test archive. */
static size_t dirent_pos[N_ENTRIES];
static size_t path_ptr_pos, title_ptr_pos, checksum_pos;

static unsigned char zim[4096];
static size_t zim_len;

/* Writes the test archive into zim. */
static void make_zim(void)
{
    unsigned char *b = zim;
    size_t n = 80, i;

    memset(b, 0, sizeof(zim));
    put32(b + 0, 72173914u);
    put16(b + 4, 6);
    put16(b + 6, 1);
    put32(b + 24, N_ENTRIES);
    put32(b + 28, 2);
    put64(b + 56, 80);
    put32(b + 64, 0xffffffffu);
    put32(b + 68, 0xffffffffu);
    memcpy(b + n, MIMES, sizeof(MIMES));
    n += sizeof(MIMES);
    for (i = 0; i < N_ENTRIES; i++) {
        const struct spec *e = &ENTRIES[i];
        size_t len;

        dirent_pos[i] = n;
        put16(b + n, e->mime);
        b[n + 2] = (unsigned char)e->param_len;
        b[n + 3] = (unsigned char)e->ns;
        put32(b + n + 4, 0);
        if (e->mime == 0xfffe) {
            n += 8;
            continue;
        }
        if (e->mime == 0xffff) {
            put32(b + n + 8, e->target);
            n += 12;
        } else {
            put32(b + n + 8, e->cluster);
            put32(b + n + 12, e->blob);
            n += 16;
        }
        len = strlen(e->path) + 1;
        memcpy(b + n, e->path, len);
        n += len;
        len = strlen(e->title) + 1;
        memcpy(b + n, e->title, len);
        n += len;
        memset(b + n, 0x77, e->param_len);
        n += e->param_len;
    }
    path_ptr_pos = n;
    put64(b + 32, n);
    for (i = 0; i < N_ENTRIES; i++, n += 8)
        put64(b + n, dirent_pos[i]);
    title_ptr_pos = n;
    put64(b + 40, n);
    for (i = 0; i < N_ENTRIES; i++, n += 4)
        put32(b + n, TITLES[i]);
    /* Two cluster pointers; the entries do not need the clusters. */
    put64(b + 48, n);
    put64(b + n, 80);
    put64(b + n + 8, 80);
    n += 16;
    checksum_pos = n;
    put64(b + 72, n);
    memset(b + n, 0x5a, 16);
    zim_len = n + 16;
}

static void path_of(char *out, size_t cap, const char *name)
{
    snprintf(out, cap, "%s/%s", dir, name);
}

static void write_file(const char *name, const void *data, size_t n)
{
    char path[4200];
    FILE *f;

    path_of(path, sizeof(path), name);
    f = fopen(path, "wb");
    if (f == NULL || fwrite(data, 1, n, f) != n || fclose(f) != 0) {
        fprintf(stderr, "FAIL: cannot write %s\n", path);
        exit(1);
    }
}

/* Writes data into the file name, and opens it. NULL when open fails. */
static tz_archive *open_bytes(const char *name, const void *data, size_t n)
{
    char path[4200];
    tz_archive *a = NULL;

    write_file(name, data, n);
    path_of(path, sizeof(path), name);
    CHECK(tz_open(path, &a) == TZ_OK && a != NULL);
    return a;
}

static void test_entries(tz_archive *a)
{
    tz_entry_info e;
    uint32_t i;

    CHECK(tz_entry_count(a) == N_ENTRIES);
    for (i = 0; i < N_ENTRIES; i++) {
        const struct spec *s = &ENTRIES[i];
        const char *title = s->title[0] != '\0' ? s->title : s->path;

        CHECK(tz_entry(a, i, &e) == TZ_OK);
        if (e.path == NULL)
            continue;
        CHECK(e.index == i);
        CHECK(e.ns == s->ns);
        CHECK(e.mime_field == s->mime);
        CHECK(strcmp(e.path, s->path) == 0 && e.path_len == strlen(s->path));
        CHECK(strcmp(e.title, title) == 0 && e.title_len == strlen(title));
        if (s->mime == 0xffff) {
            CHECK(e.kind == TZ_ENTRY_REDIRECT);
            CHECK(e.redirect_index == s->target);
        } else if (s->mime == 0xfffe) {
            CHECK(e.kind == TZ_ENTRY_DEPRECATED);
        } else {
            CHECK(e.kind == TZ_ENTRY_CONTENT);
            CHECK(e.cluster_number == s->cluster);
            CHECK(e.blob_number == s->blob);
        }
        tz_entry_free(&e);
        CHECK(e.path == NULL && e.title == NULL);
        tz_entry_free(&e); /* a second free does nothing */
    }
    /* An empty title is the path: the same string. */
    CHECK(tz_entry(a, 1, &e) == TZ_OK && e.title == e.path);
    tz_entry_free(&e);

    CHECK(tz_entry(a, N_ENTRIES, &e) == TZ_ERR_RANGE && e.path == NULL);
    CHECK(tz_entry(a, UINT32_MAX, &e) == TZ_ERR_RANGE);
    CHECK(tz_entry(NULL, 0, &e) == TZ_ERR_ARG && e.path == NULL);
    CHECK(tz_entry(a, 0, NULL) == TZ_ERR_ARG);
    CHECK(tz_entry_count(NULL) == 0);
    tz_entry_free(NULL);
}

static void test_find_path(tz_archive *a)
{
    uint32_t i, k = 99;

    for (i = 0; i < N_ENTRIES; i++) {
        k = 99;
        CHECK(tz_find_path(a, ENTRIES[i].ns, ENTRIES[i].path, &k) == TZ_OK
              && k == i);
    }
    k = 99;
    /* Not found: before the first, after the last, between two, a prefix
     * of a path, a longer path, a different namespace, a different case. */
    CHECK(tz_find_path(a, 'A', "aaa", &k) == TZ_ERR_NOT_FOUND);
    CHECK(tz_find_path(a, 'Z', "zzz", &k) == TZ_ERR_NOT_FOUND);
    CHECK(tz_find_path(a, '~', "", &k) == TZ_ERR_NOT_FOUND);
    CHECK(tz_find_path(a, '\x01', "apple", &k) == TZ_ERR_NOT_FOUND);
    CHECK(tz_find_path(a, 'A', "box", &k) == TZ_ERR_NOT_FOUND);
    CHECK(tz_find_path(a, 'A', "appl", &k) == TZ_ERR_NOT_FOUND);
    CHECK(tz_find_path(a, 'A', "apples", &k) == TZ_ERR_NOT_FOUND);
    CHECK(tz_find_path(a, 'C', "apple", &k) == TZ_ERR_NOT_FOUND);
    CHECK(tz_find_path(a, 'A', "Apple", &k) == TZ_ERR_NOT_FOUND);
    CHECK(tz_find_path(a, 'M', "title", &k) == TZ_ERR_NOT_FOUND);
    CHECK(k == 99);
    CHECK(tz_find_path(NULL, 'A', "apple", &k) == TZ_ERR_ARG);
    CHECK(tz_find_path(a, 'A', NULL, &k) == TZ_ERR_ARG);
    CHECK(tz_find_path(a, 'A', "apple", NULL) == TZ_ERR_ARG);
}

static void test_find_title(tz_archive *a)
{
    uint32_t k;

#define TITLE(ns, prefix, want)                                              \
    do {                                                                     \
        k = 99;                                                              \
        CHECK(tz_find_title_prefix(a, ns, prefix, &k) == TZ_OK && k == want); \
    } while (0)
#define NO_TITLE(ns, prefix)                                                 \
    CHECK(tz_find_title_prefix(a, ns, prefix, &k) == TZ_ERR_NOT_FOUND)

    TITLE('A', "Apple pie", 0);
    TITLE('A', "Apple", 0);   /* the first of "Apple pie" and "Apple tart" */
    TITLE('A', "A", 0);
    TITLE('A', "", 0);        /* the first title of the namespace */
    TITLE('A', "Apple t", 2); /* a redirect has a title too */
    TITLE('A', "ban", 1);     /* an empty title: the path */
    TITLE('A', "\xc3", 3);    /* a byte above 0x7f: compared as unsigned */
    TITLE('A', "\xc3\xa9" "clair", 3);
    TITLE('B', "Ap", 4);
    TITLE('M', "Title", 5);
    TITLE('Z', "", 6);
    NO_TITLE('A', "apple");   /* no case folding */
    NO_TITLE('A', "Apple pies");
    NO_TITLE('A', "Apple pie ");
    NO_TITLE('A', "c");
    NO_TITLE('C', "");
    NO_TITLE('\x01', "");
    NO_TITLE('~', "");        /* after the last title */
    NO_TITLE('M', "Titles");
    CHECK(tz_find_title_prefix(NULL, 'A', "", &k) == TZ_ERR_ARG);
    CHECK(tz_find_title_prefix(a, 'A', NULL, &k) == TZ_ERR_ARG);
    CHECK(tz_find_title_prefix(a, 'A', "", NULL) == TZ_ERR_ARG);
#undef TITLE
#undef NO_TITLE
}

static void test_good(void)
{
    tz_archive *a = open_bytes("good.zim", zim, zim_len);

    if (a == NULL)
        return;
    test_entries(a);
    test_find_path(a);
    test_find_title(a);
    tz_close(a);
}

/* No title pointer list: titlePtrPos out of the archive, or a list that
 * ends after the archive. The path list still works. */
static void test_no_title_list(void)
{
    unsigned char b[sizeof(zim)];
    uint64_t positions[3];
    uint32_t k = 99;
    int i;

    positions[0] = UINT64_MAX;
    positions[1] = zim_len - 4 * N_ENTRIES + 1;
    positions[2] = zim_len + 1;
    for (i = 0; i < 3; i++) {
        tz_archive *a;

        memcpy(b, zim, zim_len);
        put64(b + 40, positions[i]);
        a = open_bytes("no-titles.zim", b, zim_len);
        if (a == NULL)
            continue;
        CHECK(tz_find_title_prefix(a, 'A', "Apple", &k)
              == TZ_ERR_NO_TITLE_LIST);
        CHECK(tz_find_title_prefix(a, 'A', "", &k) == TZ_ERR_NO_TITLE_LIST);
        CHECK(tz_find_path(a, 'A', "zeta", &k) == TZ_OK && k == 3);
        tz_close(a);
    }
    /* The list ends at the end of the archive: it is in the archive. */
    memcpy(b, zim, zim_len);
    memcpy(b + zim_len - 4 * N_ENTRIES, zim + title_ptr_pos, 4 * N_ENTRIES);
    put64(b + 40, zim_len - 4 * N_ENTRIES);
    {
        tz_archive *a = open_bytes("titles-at-end.zim", b, zim_len);

        if (a != NULL) {
            CHECK(tz_find_title_prefix(a, 'A', "ban", &k) == TZ_OK && k == 1);
            tz_close(a);
        }
    }
}

/* tz_title_list: TZ_OK for a list in the archive,
 * TZ_ERR_NO_TITLE_LIST for titlePtrPos 0xffffffffffffffff, and
 * TZ_ERR_RANGE for a different titlePtrPos with a list out of the
 * archive. The file has one name, and the test removes it. */
static void test_title_list(void)
{
    unsigned char b[sizeof(zim)];
    char path[4200];
    tz_archive *a;
    struct {
        uint64_t pos;
        tz_error want;
    } cases[5];
    int i;

    cases[0].pos = title_ptr_pos;
    cases[0].want = TZ_OK;
    cases[1].pos = TZ_NO_TITLE_LIST_POS;
    cases[1].want = TZ_ERR_NO_TITLE_LIST;
    cases[2].pos = zim_len - 4 * N_ENTRIES + 1;
    cases[2].want = TZ_ERR_RANGE;
    cases[3].pos = zim_len + 1;
    cases[3].want = TZ_ERR_RANGE;
    cases[4].pos = UINT64_MAX - 1;
    cases[4].want = TZ_ERR_RANGE;
    CHECK(tz_title_list(NULL) == TZ_ERR_ARG);
    for (i = 0; i < 5; i++) {
        memcpy(b, zim, zim_len);
        put64(b + 40, cases[i].pos);
        a = open_bytes("title-list.zim", b, zim_len);
        if (a == NULL)
            continue;
        CHECK(tz_title_list(a) == cases[i].want);
        tz_close(a);
    }
    /* The list ends at the end of the archive: it is in the archive. */
    memcpy(b, zim, zim_len);
    memcpy(b + zim_len - 4 * N_ENTRIES, zim + title_ptr_pos, 4 * N_ENTRIES);
    put64(b + 40, zim_len - 4 * N_ENTRIES);
    a = open_bytes("title-list.zim", b, zim_len);
    if (a != NULL) {
        CHECK(tz_title_list(a) == TZ_OK);
        tz_close(a);
    }
    path_of(path, sizeof(path), "title-list.zim");
    unlink(path);
}

/* tz_entry of the entry 0 of an archive with a change. */
static tz_error entry0(const unsigned char *b, size_t n, uint32_t index)
{
    tz_archive *a = open_bytes("bad.zim", b, n);
    tz_entry_info e;
    tz_error err;

    if (a == NULL)
        return TZ_OK;
    err = tz_entry(a, index, &e);
    if (err == TZ_OK)
        tz_entry_free(&e);
    else
        CHECK(e.path == NULL && e.title == NULL);
    tz_close(a);
    return err;
}

static void test_bad_entries(void)
{
    unsigned char b[sizeof(zim) + 64];
    size_t d0 = dirent_pos[0];
    size_t n;
    tz_archive *a;
    uint32_t k;

    /* A MIME index out of the MIME type list (2 types). */
    memcpy(b, zim, zim_len);
    put16(b + d0, 2);
    CHECK(entry0(b, zim_len, 0) == TZ_ERR_FORMAT);
    /* The same error from tz_find_path. */
    a = open_bytes("bad.zim", b, zim_len);
    if (a != NULL) {
        CHECK(tz_find_path(a, 'A', "apple", &k) == TZ_ERR_FORMAT);
        tz_close(a);
    }
    /* A cluster number out of the cluster list (2 clusters). */
    memcpy(b, zim, zim_len);
    put32(b + d0 + 8, 2);
    CHECK(entry0(b, zim_len, 0) == TZ_ERR_FORMAT);
    /* A redirect index out of the entries. */
    memcpy(b, zim, zim_len);
    put32(b + dirent_pos[2] + 8, N_ENTRIES);
    CHECK(entry0(b, zim_len, 2) == TZ_ERR_FORMAT);
    /* A path pointer out of the archive, and over the end of it. */
    memcpy(b, zim, zim_len);
    put64(b + path_ptr_pos, zim_len);
    CHECK(entry0(b, zim_len, 0) == TZ_ERR_RANGE);
    put64(b + path_ptr_pos, zim_len - 4);
    CHECK(entry0(b, zim_len, 0) == TZ_ERR_RANGE);
    put64(b + path_ptr_pos, UINT64_MAX);
    CHECK(entry0(b, zim_len, 0) == TZ_ERR_RANGE);
    /* The path pointer list out of the archive; a sum that wraps. */
    memcpy(b, zim, zim_len);
    put64(b + 32, zim_len - 8);
    CHECK(entry0(b, zim_len, 1) == TZ_ERR_RANGE);
    put64(b + 32, UINT64_MAX - 7);
    CHECK(entry0(b, zim_len, 1) == TZ_ERR_RANGE);
    a = open_bytes("bad.zim", b, zim_len);
    if (a != NULL) {
        CHECK(tz_find_path(a, 'A', "apple", &k) == TZ_ERR_RANGE);
        tz_close(a);
    }
    /* An entry at the end of the archive: no path. */
    memcpy(b, zim, zim_len);
    memcpy(b + zim_len, zim + d0, 16);
    put64(b + path_ptr_pos, zim_len);
    CHECK(entry0(b, zim_len + 16, 0) == TZ_ERR_RANGE);
    /* A path with no zero byte before the end of the archive. */
    memcpy(b + zim_len + 16, "abc", 3);
    CHECK(entry0(b, zim_len + 19, 0) == TZ_ERR_RANGE);
    /* A path, and a title with no zero byte. */
    memcpy(b + zim_len + 16, "abc\0de", 6);
    CHECK(entry0(b, zim_len + 22, 0) == TZ_ERR_RANGE);
    /* A parameter longer than the rest of the archive, and one that ends at
     * the end of the archive. */
    memcpy(b + zim_len + 16, "abc\0de\0xy", 9);
    b[zim_len + 2] = 3;
    CHECK(entry0(b, zim_len + 25, 0) == TZ_ERR_RANGE);
    b[zim_len + 2] = 2;
    CHECK(entry0(b, zim_len + 25, 0) == TZ_OK);
    /* A redirect at the end of the archive: no redirect index. */
    memcpy(b, zim, zim_len);
    memcpy(b + zim_len, zim + dirent_pos[2], 10);
    put64(b + path_ptr_pos, zim_len);
    CHECK(entry0(b, zim_len + 10, 0) == TZ_ERR_RANGE);
    /* A title pointer to an index out of the entries. */
    memcpy(b, zim, zim_len);
    put32(b + title_ptr_pos, N_ENTRIES);
    a = open_bytes("bad.zim", b, zim_len);
    if (a != NULL) {
        CHECK(tz_find_title_prefix(a, 'A', "", &k) == TZ_ERR_FORMAT);
        tz_close(a);
    }
    /* A deprecated entry of 8 bytes at the end of the archive. */
    n = zim_len;
    memcpy(b, zim, n);
    memcpy(b + n, zim + dirent_pos[6], 8);
    put64(b + path_ptr_pos, n);
    CHECK(entry0(b, n + 8, 0) == TZ_OK);
}

/* A path and a title longer than TZ_ENTRY_TEXT_MAX: TZ_ERR_FORMAT, not a
 * read of the whole file. */
static void test_long_text(void)
{
    size_t n = zim_len + 16 + TZ_ENTRY_TEXT_MAX + 64;
    unsigned char *b = malloc(n);
    tz_archive *a;
    tz_entry_info e;

    if (b == NULL) {
        fprintf(stderr, "FAIL: out of memory\n");
        exit(1);
    }
    memcpy(b, zim, zim_len);
    memcpy(b + zim_len, zim + dirent_pos[0], 16);
    put64(b + path_ptr_pos, zim_len);
    memset(b + zim_len + 16, 'p', n - zim_len - 16);
    b[n - 2] = '\0';
    b[n - 1] = '\0';
    a = open_bytes("long.zim", b, n);
    if (a != NULL) {
        CHECK(tz_entry(a, 0, &e) == TZ_ERR_FORMAT && e.path == NULL);
        tz_close(a);
    }
    /* A path of TZ_ENTRY_TEXT_MAX - 2 bytes and an empty title: read. */
    b[zim_len + 16 + TZ_ENTRY_TEXT_MAX - 2] = '\0';
    b[zim_len + 16 + TZ_ENTRY_TEXT_MAX - 1] = '\0';
    a = open_bytes("long.zim", b, n);
    if (a != NULL) {
        CHECK(tz_entry(a, 0, &e) == TZ_OK
              && e.path_len == TZ_ENTRY_TEXT_MAX - 2 && e.title == e.path);
        tz_entry_free(&e);
        tz_close(a);
    }
    free(b);
}

/* An archive with no entries. */
static void test_no_entries(void)
{
    unsigned char b[sizeof(zim)];
    tz_archive *a;
    tz_entry_info e;
    uint32_t k;

    memcpy(b, zim, zim_len);
    put32(b + 24, 0);
    a = open_bytes("empty-list.zim", b, zim_len);
    if (a == NULL)
        return;
    CHECK(tz_entry_count(a) == 0);
    CHECK(tz_entry(a, 0, &e) == TZ_ERR_RANGE);
    CHECK(tz_find_path(a, 'A', "apple", &k) == TZ_ERR_NOT_FOUND);
    CHECK(tz_find_title_prefix(a, 'A', "", &k) == TZ_ERR_NOT_FOUND);
    tz_close(a);
}

static void test_strerror(void)
{
    CHECK(strcmp(tz_strerror(TZ_ERR_NOT_FOUND), "not found") == 0);
    CHECK(strlen(tz_strerror(TZ_ERR_NO_TITLE_LIST)) > 0
          && strcmp(tz_strerror(TZ_ERR_NO_TITLE_LIST), "unknown error") != 0);
}

static void remove_dir(void)
{
    static const char *names[] = {
        "good.zim", "no-titles.zim", "titles-at-end.zim", "bad.zim",
        "long.zim", "empty-list.zim",
    };
    char path[4200];
    size_t i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        path_of(path, sizeof(path), names[i]);
        unlink(path);
    }
    rmdir(dir);
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");

    snprintf(dir, sizeof(dir), "%s/test_entries.XXXXXX",
             tmp != NULL && tmp[0] != '\0' ? tmp : "/tmp");
    if (mkdtemp(dir) == NULL) {
        fprintf(stderr, "FAIL: cannot make a folder in %s\n", dir);
        return 1;
    }
    make_zim();

    test_good();
    test_no_title_list();
    test_title_list();
    test_bad_entries();
    test_long_text();
    test_no_entries();
    test_strerror();
    remove_dir();

    if (failures != 0) {
        fprintf(stderr, "test_entries: FAIL: %d of %d checks\n", failures,
                checks);
        return 1;
    }
    printf("test_entries: ok: %d checks (%u-bit pointers)\n", checks,
           (unsigned)(sizeof(void *) * 8));
    return 0;
}
