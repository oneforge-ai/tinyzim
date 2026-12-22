/* The unit test of tz_find_article_prefix and of the listing
 * X/listing/titleOrdered/v1, on small archives that the test
 * writes into a new folder of $TMPDIR (or /tmp). The make targets check and
 * check-m32 run it. It prints one line for each failed check, and
 * "test_articles: ok" at the end. Exit code 0 when each check passes.
 *
 * The bad listings: a size that is not a multiple of 4, a cluster with a
 * compression, an entry number of entryCount or more, a blob that ends
 * after its cluster, a redirect at the path of the listing, and a result
 * that is not in the namespace C. Each gives TZ_ERR_FORMAT. */
#define _POSIX_C_SOURCE 200809L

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
    const char *title;      /* "": the path is the title */
    int redirect;           /* 1: a redirect to the entry 0 */
};

static const struct spec ENTRIES[] = {
    {'C', "Apple", "", 0},
    {'C', "Banana", "Banana split", 0},
    {'C', "Cherry", "Apple tart", 1},
    {'C', "style.css", "", 0},
    {'X', TZ_ARTICLE_LIST_PATH, "", 0},
};
#define N_ENTRIES 5u
#define LISTING 4u

/* The articles in the order of "<title>": "Apple", "Apple tart", "Banana
 * split". The entry 3 is not an article. */
static const uint32_t GOOD[] = {0, 2, 1};

/* How to write the test archive. */
struct opts {
    unsigned char info;        /* the information byte of the cluster 0 */
    const uint32_t *items;     /* the items of the listing */
    size_t n_items;
    size_t extra;              /* bytes after the items, in the blob */
    size_t over;               /* the end offset of the blob is this
                                * number of bytes after the cluster */
    int listing_redirect;      /* the listing entry is a redirect */
    const char *listing_path;  /* NULL: TZ_ARTICLE_LIST_PATH */
};

static unsigned char zim[4096];

/* Writes the test archive into zim; gives its length. */
static size_t make_zim(const struct opts *o)
{
    unsigned char *b = zim;
    size_t n = 80, i, dirent_pos[N_ENTRIES], c0, c1, osize, blob_len;
    static const char MIMES[] = "text/html\0";

    memset(b, 0, sizeof(zim));
    put32(b + 0, 72173914u);
    put16(b + 4, 6);
    put16(b + 6, 3);
    put32(b + 24, N_ENTRIES);
    put32(b + 28, 2);
    put64(b + 40, UINT64_MAX);          /* no title pointer list */
    put64(b + 56, 80);
    put32(b + 64, 0xffffffffu);
    put32(b + 68, 0xffffffffu);
    memcpy(b + n, MIMES, sizeof(MIMES)); /* and one more zero byte */
    n += sizeof(MIMES);
    for (i = 0; i < N_ENTRIES; i++) {
        const struct spec *e = &ENTRIES[i];
        const char *path = e->path;
        int redirect = e->redirect;
        size_t len;

        if (i == LISTING) {
            if (o->listing_path != NULL)
                path = o->listing_path;
            redirect = o->listing_redirect;
        }
        dirent_pos[i] = n;
        put16(b + n, redirect ? 0xffffu : 0);
        b[n + 2] = 0;
        b[n + 3] = (unsigned char)e->ns;
        put32(b + n + 4, 0);
        if (redirect) {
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
        put64(b + n + 8, 16 + blob_len + o->over);
    } else {
        put32(b + n, 8);
        put32(b + n + 4, (uint32_t)(8 + blob_len + o->over));
    }
    n += 2 * osize;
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
    put64(b + 48, n);
    put64(b + n, c0);
    put64(b + n + 8, c1);
    n += 16;
    put64(b + 72, n);
    memset(b + n, 0x5a, 16);
    return n + 16;
}

/* Writes the archive of o, and opens it. NULL when open fails. */
static tz_archive *open_opts(const struct opts *o)
{
    size_t n = make_zim(o);
    tz_archive *a = NULL;
    FILE *f = fopen(file, "wb");

    if (f == NULL || fwrite(zim, 1, n, f) != n || fclose(f) != 0) {
        fprintf(stderr, "FAIL: cannot write %s\n", file);
        exit(1);
    }
    CHECK(tz_open(file, &a) == TZ_OK && a != NULL);
    return a;
}

static struct opts good(void)
{
    struct opts o;

    memset(&o, 0, sizeof(o));
    o.info = 1;
    o.items = GOOD;
    o.n_items = 3;
    return o;
}

/* The result of tz_find_article_prefix for prefix; *index in k. */
static tz_error find(const struct opts *o, const char *prefix, uint32_t *k)
{
    tz_archive *a = open_opts(o);
    tz_error err;

    *k = 99;
    if (a == NULL)
        return TZ_ERR_IO;
    err = tz_find_article_prefix(a, prefix, k);
    tz_close(a);
    return err;
}

static void test_good(void)
{
    static const unsigned char infos[] = {0, 1, 0x10, 0x11};
    struct opts o = good();
    size_t i;
    uint32_t k;

    /* The two values of "no compression", with 4-byte and 8-byte offsets. */
    for (i = 0; i < sizeof(infos); i++) {
        tz_archive *a;

        o.info = infos[i];
        a = open_opts(&o);
        if (a == NULL)
            continue;
#define FOUND(prefix, want)                                                \
    do {                                                                   \
        k = 99;                                                            \
        CHECK(tz_find_article_prefix(a, prefix, &k) == TZ_OK && k == want); \
    } while (0)
#define NOT_FOUND(prefix)                                                  \
    CHECK(tz_find_article_prefix(a, prefix, &k) == TZ_ERR_NOT_FOUND)
        FOUND("", 0);
        FOUND("A", 0);
        FOUND("Apple", 0);
        FOUND("Apple ", 2);
        FOUND("Apple tart", 2);
        FOUND("B", 1);
        FOUND("Banana split", 1);
        NOT_FOUND("Banana splitx");
        FOUND("Banana", 1);           /* the title "Banana split" */
        NOT_FOUND("Cherry");          /* a path, not a title */
        NOT_FOUND("apple");           /* no case folding */
        NOT_FOUND("Aq");
        NOT_FOUND("C");
        NOT_FOUND("style");           /* not an article */
        NOT_FOUND("listing");         /* the namespace X */
        NOT_FOUND("~");
        NOT_FOUND("\xff");
        CHECK(tz_find_article_prefix(NULL, "", &k) == TZ_ERR_ARG);
        CHECK(tz_find_article_prefix(a, NULL, &k) == TZ_ERR_ARG);
        CHECK(tz_find_article_prefix(a, "", NULL) == TZ_ERR_ARG);
        /* The path list is not changed by the listing. */
        CHECK(tz_find_path(a, 'X', TZ_ARTICLE_LIST_PATH, &k) == TZ_OK
              && k == LISTING);
#undef FOUND
#undef NOT_FOUND
        tz_close(a);
    }
    /* One item, and no item. */
    o = good();
    o.n_items = 1;
    CHECK(find(&o, "", &k) == TZ_OK && k == 0);
    CHECK(find(&o, "Apple t", &k) == TZ_ERR_NOT_FOUND);
    o.n_items = 0;
    CHECK(find(&o, "", &k) == TZ_ERR_NOT_FOUND);
    CHECK(find(&o, "Apple", &k) == TZ_ERR_NOT_FOUND);
}

static void test_no_listing(void)
{
    struct opts o = good();
    uint32_t k;

    /* No entry X/listing/titleOrdered/v1: the listing v2 (a path after
     * v1) is not the listing of articles. */
    o.listing_path = "listing/titleOrdered/v2";
    CHECK(find(&o, "", &k) == TZ_ERR_NO_ARTICLE_LIST);
    CHECK(find(&o, "Apple", &k) == TZ_ERR_NO_ARTICLE_LIST);
    o.listing_path = "listing/titleOrdered/v0";
    CHECK(find(&o, "Apple", &k) == TZ_ERR_NO_ARTICLE_LIST);
    CHECK(strlen(tz_strerror(TZ_ERR_NO_ARTICLE_LIST)) > 0
          && strcmp(tz_strerror(TZ_ERR_NO_ARTICLE_LIST), "unknown error")
             != 0
          && strcmp(tz_strerror(TZ_ERR_NO_ARTICLE_LIST),
                    tz_strerror(TZ_ERR_NO_TITLE_LIST)) != 0);
}

/* A size that is not a multiple of 4. The items before the extra bytes are
 * good: a reader with no size check finds the prefixes. */
static void test_bad_size(void)
{
    struct opts o = good();
    uint32_t k;
    size_t extra;

    for (extra = 1; extra <= 3; extra++) {
        o.extra = extra;
        CHECK(find(&o, "Apple", &k) == TZ_ERR_FORMAT);
        CHECK(find(&o, "", &k) == TZ_ERR_FORMAT);
        CHECK(find(&o, "zzz", &k) == TZ_ERR_FORMAT);
    }
    /* A listing of 1 to 3 bytes: no item. */
    o = good();
    o.n_items = 0;
    for (extra = 1; extra <= 3; extra++) {
        o.extra = extra;
        CHECK(find(&o, "", &k) == TZ_ERR_FORMAT);
    }
}

/* A cluster with a compression: the bytes are the good items, so a reader
 * that reads them as they are finds the prefixes. Each compression gives
 * TZ_ERR_FORMAT, also when the build has its decoder, and also the
 * compressions that the specification removed. */
static void test_compressed(void)
{
    static const unsigned char infos[] = {2, 3, 4, 5, 6, 15, 0x12, 0x14, 0x15};
    struct opts o = good();
    uint32_t k;
    size_t i;

    for (i = 0; i < sizeof(infos); i++) {
        o.info = infos[i];
        CHECK(find(&o, "Apple", &k) == TZ_ERR_FORMAT);
        CHECK(find(&o, "", &k) == TZ_ERR_FORMAT);
    }
}

/* An entry number of entryCount or more, at each position of the listing:
 * the search reads the middle item first, and the result item last. */
static void test_bad_item(void)
{
    static const uint32_t bad[] = {N_ENTRIES, N_ENTRIES + 1, 0x7fffffffu,
                                   0xffffffffu};
    struct opts o = good();
    uint32_t items[3], k;
    size_t i;

    o.items = items;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        /* The middle item: each search reads it. */
        memcpy(items, GOOD, sizeof(items));
        items[1] = bad[i];
        CHECK(find(&o, "", &k) == TZ_ERR_FORMAT);
        CHECK(find(&o, "Apple tart", &k) == TZ_ERR_FORMAT);
        CHECK(find(&o, "Banana", &k) == TZ_ERR_FORMAT);
        /* The first item: the result of "". */
        memcpy(items, GOOD, sizeof(items));
        items[0] = bad[i];
        CHECK(find(&o, "", &k) == TZ_ERR_FORMAT);
        /* The last item: the result of "Banana". */
        memcpy(items, GOOD, sizeof(items));
        items[2] = bad[i];
        CHECK(find(&o, "Banana", &k) == TZ_ERR_FORMAT);
    }
    /* N_ENTRIES - 1 is the last entry: not a bad number. */
    memcpy(items, GOOD, sizeof(items));
    items[2] = N_ENTRIES - 1;
    CHECK(find(&o, "A", &k) == TZ_OK && k == 0);
}

/* Other listings that are not usable. */
static void test_other_bad(void)
{
    struct opts o = good();
    uint32_t items[4], k;

    /* The blob ends after its cluster (the cluster 1 starts there). */
    o.over = 1;
    CHECK(find(&o, "Apple", &k) == TZ_ERR_FORMAT);
    o.over = 1000;
    CHECK(find(&o, "Apple", &k) == TZ_ERR_FORMAT);
    o.over = 0;
    o.info = 0x11;
    o.over = 1;
    CHECK(find(&o, "Apple", &k) == TZ_ERR_FORMAT);

    /* A redirect at the path of the listing. */
    o = good();
    o.listing_redirect = 1;
    CHECK(find(&o, "Apple", &k) == TZ_ERR_FORMAT);

    /* A result that is not in the namespace C: the listing entry itself,
     * whose title is its path "listing/titleOrdered/v1". */
    o = good();
    memcpy(items, GOOD, sizeof(GOOD));
    items[3] = LISTING;
    o.items = items;
    o.n_items = 4;
    CHECK(find(&o, "listing", &k) == TZ_ERR_FORMAT);
    CHECK(find(&o, "Banana", &k) == TZ_OK && k == 1);
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");

    snprintf(dir, sizeof(dir), "%s/test_articles.XXXXXX",
             tmp != NULL && tmp[0] != '\0' ? tmp : "/tmp");
    if (mkdtemp(dir) == NULL) {
        fprintf(stderr, "FAIL: cannot make a folder in %s\n", dir);
        return 1;
    }
    snprintf(file, sizeof(file), "%s/articles.zim", dir);

    test_good();
    test_no_listing();
    test_bad_size();
    test_compressed();
    test_bad_item();
    test_other_bad();
    unlink(file);
    rmdir(dir);

    if (failures != 0) {
        fprintf(stderr, "test_articles: FAIL: %d of %d checks\n", failures,
                checks);
        return 1;
    }
    printf("test_articles: ok: %d checks (%u-bit pointers)\n", checks,
           (unsigned)(sizeof(void *) * 8));
    return 0;
}
