/* The unit test of the list handle: tz_list_open, tz_list_count,
 * tz_list_item, tz_list_prefix, and tz_list_close, on small archives that
 * the test writes into a new folder of $TMPDIR (or /tmp). The make targets
 * check and check-m32 run it. It prints one line for each failed check,
 * and "test_lists: ok" at the end. Exit code 0 when each check passes.
 *
 * The archive has a title pointer list and the listing
 * X/listing/titleOrdered/v1. The test checks the ranges of prefixes in
 * both lists, the errors of each function, the lists that are absent or
 * not usable, and that tz_list_item reads only the bytes of the list. */
#define _POSIX_C_SOURCE 200809L

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "tinyzim.h"

static int failures;
static int checks;
static char dir[4096];
static char file[4200];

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

/* The entries of the test archive, in the order of "<namespace><path>".
 * The last entry is the listing; the cluster 0 holds it, and the cluster 1
 * holds the content of the other entries. */
struct spec {
    char ns;
    const char *path;
    const char *title;  /* "": the path is the title */
    int redirect;       /* 1: a redirect to the entry 0 */
};

static const struct spec ENTRIES[] = {
    {'C', "Apple", "", 0},
    {'C', "Banana", "Banana split", 0},
    {'C', "Cherry", "Apple tart", 1},
    {'C', "style.css", "", 0},
    {'M', "Title", "Apple", 0},
    {'X', TZ_ARTICLE_LIST_PATH, "", 0},
};
#define N_ENTRIES 6u
#define LISTING 5u

/* The title pointer list, in the order of "<namespace><title>": C"Apple",
 * C"Apple tart", C"Banana split", C"style.css", M"Apple",
 * X"listing/titleOrdered/v1". */
static const uint32_t TITLES[] = {0, 2, 1, 3, 4, 5};
/* The articles, in the order of "<title>": "Apple", "Apple tart", "Banana
 * split". */
static const uint32_t ARTICLES[] = {0, 2, 1};

/* How to write the test archive. */
struct opts {
    unsigned char info;        /* the information byte of the cluster 0 */
    const uint32_t *items;     /* the items of the listing */
    size_t n_items;
    size_t extra;              /* bytes after the items, in the blob */
    int title_list;            /* 0: in the archive; 1: titlePtrPos is
                                * TZ_NO_TITLE_LIST_POS; 2: the list ends
                                * after the archive */
    const char *listing_path;  /* NULL: TZ_ARTICLE_LIST_PATH */
};

static unsigned char zim[4096];
/* The positions of the two lists in the last archive. */
static size_t title_pos, listing_pos, listing_len;

/* Writes the test archive into zim; gives its length. */
static size_t make_zim(const struct opts *o)
{
    unsigned char *b = zim;
    size_t n = 80, i, dirent_pos[N_ENTRIES], c0, c1, osize, blob_len;
    static const char MIMES[] = "text/html\0";

    memset(b, 0, sizeof(zim));
    put32(b + 0, 72173914u);
    put16(b + 4, 6);
    put16(b + 6, 2);
    put32(b + 24, N_ENTRIES);
    put32(b + 28, 2);
    put64(b + 56, 80);
    put32(b + 64, 0xffffffffu);
    put32(b + 68, 0xffffffffu);
    memcpy(b + n, MIMES, sizeof(MIMES)); /* and one more zero byte */
    n += sizeof(MIMES);
    for (i = 0; i < N_ENTRIES; i++) {
        const struct spec *e = &ENTRIES[i];
        const char *path = e->path;
        size_t len;

        if (i == LISTING && o->listing_path != NULL)
            path = o->listing_path;
        dirent_pos[i] = n;
        put16(b + n, e->redirect ? 0xffffu : 0);
        b[n + 2] = 0;
        b[n + 3] = (unsigned char)e->ns;
        put32(b + n + 4, 0);
        if (e->redirect) {
            put32(b + n + 8, 0);
            n += 12;
        } else {
            put32(b + n + 8, i == LISTING ? 0 : 1);
            put32(b + n + 12, 0);
            n += 16;
        }
        len = strlen(path) + 1;
        memcpy(b + n, path, len);
        n += len;
        len = strlen(e->title) + 1;
        memcpy(b + n, e->title, len);
        n += len;
    }
    /* The cluster 0: the listing, one blob. */
    c0 = n;
    osize = (o->info & 0x10u) ? 8u : 4u;
    blob_len = 4 * o->n_items + o->extra;
    b[n++] = o->info;
    if (osize == 8u) {
        put64(b + n, 16);
        put64(b + n + 8, 16 + blob_len);
    } else {
        put32(b + n, 8);
        put32(b + n + 4, (uint32_t)(8 + blob_len));
    }
    n += 2 * osize;
    listing_pos = n;
    listing_len = 4 * o->n_items;
    for (i = 0; i < o->n_items; i++, n += 4)
        put32(b + n, o->items[i]);
    memset(b + n, 0x33, o->extra);
    n += o->extra;
    /* The cluster 1: one blob "abc", no compression. */
    c1 = n;
    b[n] = 1;
    put32(b + n + 1, 8);
    put32(b + n + 5, 11);
    memcpy(b + n + 9, "abc", 3);
    n += 12;
    put64(b + 32, n);
    for (i = 0; i < N_ENTRIES; i++, n += 8)
        put64(b + n, dirent_pos[i]);
    /* The title pointer list. */
    title_pos = n;
    for (i = 0; i < N_ENTRIES; i++, n += 4)
        put32(b + n, TITLES[i]);
    put64(b + 48, n);
    put64(b + n, c0);
    put64(b + n + 8, c1);
    n += 16;
    put64(b + 72, n);
    memset(b + n, 0x5a, 16);
    n += 16;
    if (o->title_list == 1)
        put64(b + 40, TZ_NO_TITLE_LIST_POS);
    else if (o->title_list == 2)
        put64(b + 40, n - 2); /* 2 bytes in the archive, the rest after it */
    else
        put64(b + 40, title_pos);
    return n;
}

static void write_file(size_t n)
{
    FILE *f = fopen(file, "wb");

    if (f == NULL || fwrite(zim, 1, n, f) != n || fclose(f) != 0) {
        fprintf(stderr, "FAIL: cannot write %s\n", file);
        exit(1);
    }
}

/* Writes the archive of o, and opens it. NULL when open fails. */
static tz_archive *open_opts(const struct opts *o)
{
    tz_archive *a = NULL;

    write_file(make_zim(o));
    CHECK(tz_open(file, &a) == TZ_OK && a != NULL);
    return a;
}

static struct opts good(void)
{
    struct opts o;

    memset(&o, 0, sizeof(o));
    o.info = 1;
    o.items = ARTICLES;
    o.n_items = 3;
    return o;
}

/* One prefix and its expected range, or its expected error. */
struct query {
    char ns;
    const char *prefix;
    tz_error err;
    uint64_t first, end;
};

static void check_queries(const tz_archive *a, tz_list *list,
                          tz_list_kind kind, const struct query *q, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        uint64_t first = 99, end = 99;
        uint32_t index, found;
        tz_error err = tz_list_prefix(list, q[i].ns, q[i].prefix, &first,
                                      &end);

        if (err != q[i].err || first != q[i].first || end != q[i].end) {
            failures++;
            fprintf(stderr, "FAIL: tz_list_prefix %c \"%s\": %s, [%" PRIu64
                    ", %" PRIu64 "); expected %s, [%" PRIu64 ", %" PRIu64
                    ")\n", q[i].ns, q[i].prefix, tz_strerror(err), first, end,
                    tz_strerror(q[i].err), q[i].first, q[i].end);
        }
        checks++;
        if (err != TZ_OK)
            continue;
        /* The first item is the result of tz_find_title_prefix or
         * tz_find_article_prefix. */
        CHECK(tz_list_item(list, first, &index) == TZ_OK);
        if (kind == TZ_LIST_TITLES)
            CHECK(tz_find_title_prefix(a, q[i].ns, q[i].prefix, &found)
                  == TZ_OK && found == index);
        else
            CHECK(tz_find_article_prefix(a, q[i].prefix, &found) == TZ_OK
                  && found == index);
    }
}

static const struct query TITLE_QUERIES[] = {
    {'C', "", TZ_OK, 0, 4},
    {'C', "A", TZ_OK, 0, 2},
    {'C', "Apple", TZ_OK, 0, 2},
    {'C', "Apple ", TZ_OK, 1, 2},
    {'C', "Apple tart", TZ_OK, 1, 2},
    {'C', "Apple tarts", TZ_ERR_NOT_FOUND, 0, 0},
    {'C', "Aq", TZ_ERR_NOT_FOUND, 0, 0},
    {'C', "B", TZ_OK, 2, 3},
    {'C', "s", TZ_OK, 3, 4},
    {'C', "apple", TZ_ERR_NOT_FOUND, 0, 0},
    {'C', "z", TZ_ERR_NOT_FOUND, 0, 0},
    {'M', "", TZ_OK, 4, 5},
    {'M', "Apple", TZ_OK, 4, 5},
    {'M', "B", TZ_ERR_NOT_FOUND, 0, 0},
    {'X', "listing/", TZ_OK, 5, 6},
    {'A', "", TZ_ERR_NOT_FOUND, 0, 0},
    {'Y', "", TZ_ERR_NOT_FOUND, 0, 0},
};

static const struct query ARTICLE_QUERIES[] = {
    {'C', "", TZ_OK, 0, 3},
    {'C', "A", TZ_OK, 0, 2},
    {'C', "Apple", TZ_OK, 0, 2},
    {'C', "Apple t", TZ_OK, 1, 2},
    {'C', "Banana split", TZ_OK, 2, 3},
    {'C', "Banana splits", TZ_ERR_NOT_FOUND, 0, 0},
    {'C', "s", TZ_ERR_NOT_FOUND, 0, 0},
    {'C', "0", TZ_ERR_NOT_FOUND, 0, 0},
    {'M', "A", TZ_ERR_ARG, 0, 0},
    {'A', "", TZ_ERR_ARG, 0, 0},
};

static void test_good(void)
{
    struct opts o = good();
    tz_archive *a = open_opts(&o);
    tz_list *list = (tz_list *)&o;
    uint64_t first = 7, end = 7, k;
    uint32_t index;

    if (a == NULL)
        return;
    /* The arguments of tz_list_open. */
    CHECK(tz_list_open(NULL, TZ_LIST_TITLES, &list) == TZ_ERR_ARG
          && list == NULL);
    CHECK(tz_list_open(a, TZ_LIST_TITLES, NULL) == TZ_ERR_ARG);
    list = (tz_list *)&o;
    CHECK(tz_list_open(a, (tz_list_kind)2, &list) == TZ_ERR_ARG
          && list == NULL);
    CHECK(tz_list_count(NULL) == 0);
    CHECK(tz_list_item(NULL, 0, &index) == TZ_ERR_ARG);
    CHECK(tz_list_prefix(NULL, 'C', "", &first, &end) == TZ_ERR_ARG
          && first == 0 && end == 0);
    CHECK(tz_list_close(NULL) == TZ_OK);

    /* The title pointer list. */
    CHECK(tz_list_open(a, TZ_LIST_TITLES, &list) == TZ_OK && list != NULL);
    if (list != NULL) {
        CHECK(tz_list_count(list) == N_ENTRIES);
        for (k = 0; k < N_ENTRIES; k++)
            CHECK(tz_list_item(list, k, &index) == TZ_OK
                  && index == TITLES[k]);
        CHECK(tz_list_item(list, N_ENTRIES, &index) == TZ_ERR_RANGE);
        CHECK(tz_list_item(list, UINT64_MAX, &index) == TZ_ERR_RANGE);
        CHECK(tz_list_item(list, 0, NULL) == TZ_ERR_ARG);
        check_queries(a, list, TZ_LIST_TITLES, TITLE_QUERIES,
                      sizeof(TITLE_QUERIES) / sizeof(TITLE_QUERIES[0]));
        first = end = 7;
        CHECK(tz_list_prefix(list, 'C', NULL, &first, &end) == TZ_ERR_ARG
              && first == 0 && end == 0);
        CHECK(tz_list_prefix(list, 'C', "", NULL, &end) == TZ_ERR_ARG);
        CHECK(tz_list_prefix(list, 'C', "", &first, NULL) == TZ_ERR_ARG);
        CHECK(tz_list_close(list) == TZ_OK);
    }

    /* The listing of articles. */
    list = NULL;
    CHECK(tz_list_open(a, TZ_LIST_ARTICLES, &list) == TZ_OK && list != NULL);
    if (list != NULL) {
        CHECK(tz_list_count(list) == 3);
        for (k = 0; k < 3; k++)
            CHECK(tz_list_item(list, k, &index) == TZ_OK
                  && index == ARTICLES[k]);
        CHECK(tz_list_item(list, 3, &index) == TZ_ERR_RANGE);
        check_queries(a, list, TZ_LIST_ARTICLES, ARTICLE_QUERIES,
                      sizeof(ARTICLE_QUERIES) / sizeof(ARTICLE_QUERIES[0]));
        CHECK(tz_list_close(list) == TZ_OK);
    }
    tz_close(a);
}

/* tz_list_item reads only the 4 bytes of the item: after tz_list_open,
 * the test changes each byte of the file that is not in a list (the
 * header is in memory), and each item is still the same. */
static void test_item_reads_only_the_list(void)
{
    struct opts o = good();
    tz_archive *a = open_opts(&o);
    tz_list *titles = NULL, *articles = NULL;
    tz_entry_info e;
    uint32_t index;
    size_t n = make_zim(&o), i;
    uint64_t k;

    if (a == NULL)
        return;
    CHECK(tz_list_open(a, TZ_LIST_TITLES, &titles) == TZ_OK);
    CHECK(tz_list_open(a, TZ_LIST_ARTICLES, &articles) == TZ_OK);
    for (i = 0; i < n; i++) {
        int in_titles = i >= title_pos && i < title_pos + 4 * N_ENTRIES;
        int in_listing = i >= listing_pos && i < listing_pos + listing_len;

        if (!in_titles && !in_listing)
            zim[i] = 0xee;
    }
    /* The file keeps its size; the open archive reads the new bytes. */
    write_file(n);
    CHECK(tz_entry(a, 0, &e) != TZ_OK);
    tz_entry_free(&e);
    for (k = 0; titles != NULL && k < N_ENTRIES; k++)
        CHECK(tz_list_item(titles, k, &index) == TZ_OK && index == TITLES[k]);
    for (k = 0; articles != NULL && k < 3; k++)
        CHECK(tz_list_item(articles, k, &index) == TZ_OK
              && index == ARTICLES[k]);
    tz_list_close(titles);
    tz_list_close(articles);
    tz_close(a);
}

/* The lists that are absent or not usable. */
static void test_bad_lists(void)
{
    static const uint32_t OUT[] = {0, 2, N_ENTRIES};
    static const uint32_t NOT_C[] = {4};
    struct opts o;
    tz_archive *a;
    tz_list *list;
    uint64_t first = 7, end = 7;
    uint32_t index;

    /* No title pointer list, and a list that ends after the archive. */
    o = good();
    o.title_list = 1;
    if ((a = open_opts(&o)) != NULL) {
        list = (tz_list *)&o;
        CHECK(tz_list_open(a, TZ_LIST_TITLES, &list) == TZ_ERR_NO_TITLE_LIST
              && list == NULL);
        CHECK(tz_list_open(a, TZ_LIST_ARTICLES, &list) == TZ_OK);
        tz_list_close(list);
        tz_close(a);
    }
    o.title_list = 2;
    if ((a = open_opts(&o)) != NULL) {
        list = (tz_list *)&o;
        CHECK(tz_list_open(a, TZ_LIST_TITLES, &list) == TZ_ERR_NO_TITLE_LIST
              && list == NULL);
        tz_close(a);
    }

    /* No listing of articles. */
    o = good();
    o.listing_path = "listing/titleOrdered/v2";
    if ((a = open_opts(&o)) != NULL) {
        list = (tz_list *)&o;
        CHECK(tz_list_open(a, TZ_LIST_ARTICLES, &list)
              == TZ_ERR_NO_ARTICLE_LIST && list == NULL);
        tz_close(a);
    }

    /* A size that is not a multiple of 4, and a compressed cluster. */
    o = good();
    o.extra = 2;
    if ((a = open_opts(&o)) != NULL) {
        list = (tz_list *)&o;
        CHECK(tz_list_open(a, TZ_LIST_ARTICLES, &list) == TZ_ERR_FORMAT
              && list == NULL);
        tz_close(a);
    }
    o = good();
    o.info = 5;
    if ((a = open_opts(&o)) != NULL) {
        list = (tz_list *)&o;
        CHECK(tz_list_open(a, TZ_LIST_ARTICLES, &list) == TZ_ERR_FORMAT
              && list == NULL);
        tz_close(a);
    }

    /* An item of entryCount: tz_list_open reads no item, so it succeeds;
     * tz_list_item and a search that reads the item fail. */
    o = good();
    o.items = OUT;
    if ((a = open_opts(&o)) != NULL) {
        list = NULL;
        CHECK(tz_list_open(a, TZ_LIST_ARTICLES, &list) == TZ_OK);
        CHECK(tz_list_item(list, 1, &index) == TZ_OK && index == 2);
        CHECK(tz_list_item(list, 2, &index) == TZ_ERR_FORMAT);
        CHECK(tz_list_prefix(list, 'C', "Banana", &first, &end)
              == TZ_ERR_FORMAT && first == 0 && end == 0);
        tz_list_close(list);
        tz_close(a);
    }

    /* A first item that is not in the namespace C. */
    o = good();
    o.items = NOT_C;
    o.n_items = 1;
    if ((a = open_opts(&o)) != NULL) {
        list = NULL;
        CHECK(tz_list_open(a, TZ_LIST_ARTICLES, &list) == TZ_OK);
        first = end = 7;
        CHECK(tz_list_prefix(list, 'C', "A", &first, &end) == TZ_ERR_FORMAT
              && first == 0 && end == 0);
        CHECK(tz_find_article_prefix(a, "A", &index) == TZ_ERR_FORMAT);
        tz_list_close(list);
        tz_close(a);
    }
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");

    snprintf(dir, sizeof(dir), "%s/tinyzim-lists-XXXXXX",
             tmp != NULL && *tmp != '\0' ? tmp : "/tmp");
    if (mkdtemp(dir) == NULL) {
        fprintf(stderr, "FAIL: mkdtemp %s\n", dir);
        return 1;
    }
    snprintf(file, sizeof(file), "%s/lists.zim", dir);
    test_good();
    test_item_reads_only_the_list();
    test_bad_lists();
    unlink(file);
    rmdir(dir);
    if (failures != 0) {
        fprintf(stderr, "test_lists: %d of %d checks failed\n", failures,
                checks);
        return 1;
    }
    printf("test_lists: ok: %d checks\n", checks);
    return 0;
}
