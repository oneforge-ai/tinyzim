/* Directory entries, the path pointer list, the title pointer list, and
 * the listing of articles (the specification, "Path Pointer List", "Title
 * Pointer List", and "Directory Entries"; the page "Search indexes"). Each
 * read goes through tz__read_at. The reader keeps no copy of the lists:
 * each step of a binary search reads one pointer and one entry. */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

/* The length of the first read of the path and the title. */
#define TZ_TEXT_BLOCK 256u
/* The mimetype values of the deprecated entries. */
#define TZ_MIME_LINKTARGET 0xfffeu
#define TZ_MIME_DELETED 0xfffdu

uint32_t tz_entry_count(const tz_archive *archive)
{
    return archive == NULL ? 0 : archive->header.entry_count;
}

void tz_entry_free(tz_entry_info *entry)
{
    if (entry == NULL)
        return;
    /* The path and the title are in one block that starts at path. */
    free(entry->path);
    entry->path = NULL;
    entry->title = NULL;
    entry->path_len = 0;
    entry->title_len = 0;
}

/* Reads the 8-byte pointer of the entry index from the path pointer
 * list. */
static tz_error path_pointer(const tz_archive *archive, uint32_t index,
                             uint64_t *off)
{
    uint64_t at = (uint64_t)index * 8u;
    unsigned char b[8];
    tz_error err;

    if (archive->header.path_ptr_pos > UINT64_MAX - at)
        return TZ_ERR_RANGE;
    err = tz__read_at(archive, archive->header.path_ptr_pos + at, b, 8);
    if (err != TZ_OK)
        return err;
    *off = tz__le64(b);
    return TZ_OK;
}

/* Reads two zero-terminated strings at pos: the path and the title. On
 * success, *data holds both, with their zero bytes; *path_len and
 * *title_len are their lengths without the zero bytes. */
static tz_error read_texts(const tz_archive *archive, uint64_t pos,
                           char **data, size_t *path_len, size_t *title_len)
{
    uint64_t left;
    size_t have = 0, first = 0, i;
    int zeros = 0;
    char *buf = NULL;

    if (pos > archive->size)
        return TZ_ERR_RANGE;
    left = archive->size - pos;
    for (;;) {
        size_t want = have == 0 ? TZ_TEXT_BLOCK : have * 2;
        char *grown;
        tz_error err;

        if ((uint64_t)have == left) {
            free(buf);
            return TZ_ERR_RANGE;
        }
        if (have == TZ_ENTRY_TEXT_MAX) {
            free(buf);
            return TZ_ERR_FORMAT;
        }
        if (want > TZ_ENTRY_TEXT_MAX)
            want = TZ_ENTRY_TEXT_MAX;
        if ((uint64_t)want > left)
            want = (size_t)left;
        grown = realloc(buf, want);
        if (grown == NULL) {
            free(buf);
            return TZ_ERR_NOMEM;
        }
        buf = grown;
        err = tz__read_at(archive, pos + have, buf + have, want - have);
        if (err != TZ_OK) {
            free(buf);
            return err;
        }
        for (i = have; i < want; i++) {
            if (buf[i] != '\0')
                continue;
            if (zeros == 0) {
                first = i;
                zeros = 1;
                continue;
            }
            *data = buf;
            *path_len = first;
            *title_len = i - first - 1;
            return TZ_OK;
        }
        have = want;
    }
}

tz_error tz_entry(const tz_archive *archive, uint32_t index,
                  tz_entry_info *entry)
{
    const tz_header_fields *h;
    unsigned char b[8];
    uint64_t off, pos;
    size_t path_len, title_len;
    unsigned param_len;
    char *data;
    tz_error err;

    if (entry != NULL)
        memset(entry, 0, sizeof(*entry));
    if (archive == NULL || entry == NULL)
        return TZ_ERR_ARG;
    h = &archive->header;
    if (index >= h->entry_count)
        return TZ_ERR_RANGE;
    err = path_pointer(archive, index, &off);
    if (err != TZ_OK)
        return err;
    err = tz__read_at(archive, off, b, 8);
    if (err != TZ_OK)
        return err;
    /* off + 8 is in the archive, and the size is at most INT64_MAX: no
     * sum below can wrap. */
    entry->index = index;
    entry->mime_field = tz__le16(b);
    param_len = b[2];
    entry->ns = (char)b[3];
    if (entry->mime_field == TZ_MIME_LINKTARGET
        || entry->mime_field == TZ_MIME_DELETED) {
        /* "Reader implementation may check for those value and ignore the
         * whole dirent." The specification gives no layout after the
         * namespace. */
        data = malloc(1);
        if (data == NULL)
            return TZ_ERR_NOMEM;
        data[0] = '\0';
        entry->kind = TZ_ENTRY_DEPRECATED;
        entry->path = data;
        entry->title = data;
        return TZ_OK;
    }
    if (entry->mime_field == TZ_MIME_REDIRECT) {
        err = tz__read_at(archive, off + 8, b, 4);
        if (err != TZ_OK)
            return err;
        entry->kind = TZ_ENTRY_REDIRECT;
        entry->redirect_index = tz__le32(b);
        if (entry->redirect_index >= h->entry_count)
            return TZ_ERR_FORMAT;
        pos = off + 12;
    } else {
        if (entry->mime_field >= archive->mime_count)
            return TZ_ERR_FORMAT;
        err = tz__read_at(archive, off + 8, b, 8);
        if (err != TZ_OK)
            return err;
        entry->kind = TZ_ENTRY_CONTENT;
        entry->cluster_number = tz__le32(b);
        entry->blob_number = tz__le32(b + 4);
        if (entry->cluster_number >= h->cluster_count)
            return TZ_ERR_FORMAT;
        pos = off + 16;
    }
    err = read_texts(archive, pos, &data, &path_len, &title_len);
    if (err != TZ_OK)
        return err;
    /* The parameter: param_len bytes after the title. */
    pos += path_len + title_len + 2;
    if (param_len > archive->size - pos) {
        free(data);
        return TZ_ERR_RANGE;
    }
    entry->path = data;
    entry->path_len = (uint32_t)path_len;
    if (title_len == 0) {
        /* "in case it is empty, the path is used as title" */
        entry->title = data;
        entry->title_len = (uint32_t)path_len;
    } else {
        entry->title = data + path_len + 1;
        entry->title_len = (uint32_t)title_len;
    }
    return TZ_OK;
}

/* Compares "<ns_a><a>" with "<ns_b><b>" as unsigned bytes. */
static int compare_key(char ns_a, const char *a, size_t a_len, char ns_b,
                       const char *b, size_t b_len)
{
    unsigned char x = (unsigned char)ns_a, y = (unsigned char)ns_b;
    size_t n = a_len < b_len ? a_len : b_len;
    int c;

    if (x != y)
        return x < y ? -1 : 1;
    c = n == 0 ? 0 : memcmp(a, b, n);
    if (c != 0)
        return c < 0 ? -1 : 1;
    if (a_len == b_len)
        return 0;
    return a_len < b_len ? -1 : 1;
}

/* A list of entries, for the searches below and for the list handle of the
 * public header: the path pointer list (LIST_PATHS, only in this
 * file), or a list of titles: the title pointer list at titlePtrPos, or the
 * listing of articles in a cluster with no compression. Both lists of titles
 * are bytes of the archive: pos is the position of the first item, and
 * count is the number of items. */
struct tz_list {
    const tz_archive *archive;
    int kind;                /* a tz_list_kind, or LIST_PATHS */
    uint64_t pos;            /* LIST_PATHS does not use it */
    uint64_t count;
};
#define LIST_PATHS (-1)

/* Reads the item k (less than list->count) of a list of titles. The caller
 * checked that the list is in the archive, so pos + 4 * k does not wrap. */
static tz_error list_item(const tz_list *list, uint64_t k, uint32_t *index)
{
    unsigned char b[4];
    tz_error err;

    err = tz__read_at(list->archive, list->pos + k * 4u, b, 4);
    if (err != TZ_OK)
        return err;
    *index = tz__le32(b);
    if (*index >= list->archive->header.entry_count)
        return TZ_ERR_FORMAT;
    return TZ_OK;
}

/* Reads the entry of the item k (less than list->count). */
static tz_error list_entry(const tz_list *list, uint64_t k,
                           tz_entry_info *entry)
{
    uint32_t index = (uint32_t)k;

    entry->path = NULL;
    entry->title = NULL;
    if (list->kind != LIST_PATHS) {
        tz_error err = list_item(list, k, &index);

        if (err != TZ_OK)
            return err;
    }
    return tz_entry(list->archive, index, entry);
}

/* Reads the first entry from the position k, and before end, that is not
 * deprecated. *at is its position; when there is none, *at is end, and
 * there is no entry to free. A deprecated entry has no path and no title,
 * so a binary search cannot compare it: it must not decide the half in
 * which the search continues. */
static tz_error live_entry(const tz_list *list, uint64_t k, uint64_t end,
                           uint64_t *at, tz_entry_info *entry)
{
    for (; k < end; k++) {
        tz_error err = list_entry(list, k, entry);

        if (err != TZ_OK)
            return err;
        if (entry->kind != TZ_ENTRY_DEPRECATED)
            break;
        tz_entry_free(entry);
    }
    *at = k;
    return TZ_OK;
}

/* The answer for an empty path or prefix in a namespace ns that has only
 * deprecated entries: these entries. They are directly before end, the
 * position of the first entry that is not deprecated and that is after
 * "<ns>". *first is the position of the first of them, and *after is the
 * position after the last. TZ_ERR_NOT_FOUND when there is none. */
static tz_error only_deprecated(const tz_list *list, char ns, uint64_t end,
                                uint64_t *first, uint64_t *after)
{
    int found = 0;

    while (end > 0) {
        tz_entry_info e;
        tz_error err = list_entry(list, end - 1u, &e);

        if (err != TZ_OK)
            return err;
        tz_entry_free(&e);
        if (e.kind != TZ_ENTRY_DEPRECATED)
            break;
        end--;
        if (e.ns == ns) {
            *first = end;
            if (!found)
                *after = end + 1u;
            found = 1;
        }
    }
    return found ? TZ_OK : TZ_ERR_NOT_FOUND;
}

tz_error tz_find_path(const tz_archive *archive, char ns, const char *path,
                      uint32_t *index)
{
    tz_list list;
    uint64_t lo = 0, hi, next, after;
    size_t len;
    int next_ns = -1;  /* the namespace of the entry at next */
    tz_error err;

    if (archive == NULL || path == NULL || index == NULL)
        return TZ_ERR_ARG;
    list.archive = archive;
    list.kind = LIST_PATHS;
    list.pos = 0;
    list.count = archive->header.entry_count;
    len = strlen(path);
    /* next: the first entry that is not deprecated and that is greater than
     * "<ns><path>", of the entries that the search read. */
    hi = next = list.count;
    while (lo < hi) {
        uint64_t mid = lo + (hi - lo) / 2, at;
        tz_entry_info e;
        int c;

        err = live_entry(&list, mid, hi, &at, &e);
        if (err != TZ_OK)
            return err;
        if (at == hi) {
            hi = mid;
            continue;
        }
        c = compare_key(e.ns, e.path, e.path_len, ns, path, len);
        tz_entry_free(&e);
        if (c == 0) {
            *index = (uint32_t)at;
            return TZ_OK;
        }
        if (c < 0) {
            lo = at + 1u;
        } else {
            next = at;
            next_ns = (unsigned char)e.ns;
            hi = mid;
        }
    }
    if (len > 0 || next_ns == (unsigned char)ns)
        return TZ_ERR_NOT_FOUND;
    err = only_deprecated(&list, ns, next, &lo, &after);
    if (err == TZ_OK)
        *index = (uint32_t)lo;
    return err;
}

/* 1 when the whole title pointer list is in the archive. */
static int has_title_list(const tz_archive *archive)
{
    uint64_t pos = archive->header.title_ptr_pos;
    uint64_t n = (uint64_t)archive->header.entry_count * 4u;

    return pos <= archive->size && n <= archive->size - pos;
}

tz_error tz_title_list(const tz_archive *archive)
{
    if (archive == NULL)
        return TZ_ERR_ARG;
    if (has_title_list(archive))
        return TZ_OK;
    if (archive->header.title_ptr_pos == TZ_NO_TITLE_LIST_POS)
        return TZ_ERR_NO_TITLE_LIST;
    return TZ_ERR_RANGE;
}

/* The title pointer list as a list. The caller checks that it is in the
 * archive. */
static void title_list(const tz_archive *archive, tz_list *list)
{
    list->archive = archive;
    list->kind = TZ_LIST_TITLES;
    list->pos = archive->header.title_ptr_pos;
    list->count = archive->header.entry_count;
}

tz_error tz_title_index(const tz_archive *archive, uint32_t position,
                        uint32_t *index)
{
    tz_list list;

    if (archive == NULL || index == NULL)
        return TZ_ERR_ARG;
    if (!has_title_list(archive))
        return TZ_ERR_NO_TITLE_LIST;
    if (position >= archive->header.entry_count)
        return TZ_ERR_RANGE;
    title_list(archive, &list);
    return list_item(&list, position, index);
}

/* A binary search in a list of titles, in the positions [lo, hi). It
 * compares the start of the key of each item with "<ns><prefix>": the
 * namespace, then the first len bytes of the title (or the whole title, when
 * it is shorter). For the listing of articles, the namespace of each item
 * counts as C. Deprecated entries are not in the compare.
 *   above 0: the first item whose start of the key is not less.
 *   above 1: the first item whose start of the key is greater.
 * *found is the position of this item, or hi when no item in [lo, hi) is
 * one. *before is the position after the last item that is not one, or lo.
 * *greater, if greater is not NULL, is a position in [lo, hi] from which
 * each item that is not deprecated is greater. */
static tz_error search_titles(const tz_list *list, char ns,
                              const char *prefix, size_t len, int above,
                              uint64_t lo, uint64_t hi, uint64_t *found,
                              uint64_t *before, uint64_t *greater)
{
    uint64_t first = hi, limit = hi;

    while (lo < hi) {
        uint64_t mid = lo + (hi - lo) / 2, at;
        tz_entry_info e;
        tz_error err = live_entry(list, mid, hi, &at, &e);
        int c;

        if (err != TZ_OK)
            return err;
        if (at == hi) {
            hi = mid;
            continue;
        }
        c = compare_key(list->kind == TZ_LIST_ARTICLES ? 'C' : e.ns, e.title,
                        e.title_len < len ? e.title_len : len, ns, prefix,
                        len);
        tz_entry_free(&e);
        if (c < 0 || (above && c == 0)) {
            lo = at + 1u;
        } else {
            first = at;
            hi = mid;
            if (c > 0)
                limit = mid;
        }
    }
    *found = first;
    *before = lo;
    if (greater != NULL)
        *greater = limit;
    return TZ_OK;
}

/* Finds the first item whose title starts with the prefix, as
 * search_titles compares them: *first is its position, and *entry is its
 * index and its namespace, with no strings. *greater is as in
 * search_titles. When only deprecated entries match (only_deprecated),
 * *first is the first of them, and *greater is the position after the last.
 * TZ_ERR_NOT_FOUND: no item. */
static tz_error first_title(const tz_list *list, char ns, const char *prefix,
                            uint64_t *first, tz_entry_info *entry,
                            uint64_t *greater)
{
    size_t len = strlen(prefix);
    uint64_t before;
    int match = 0;
    tz_error err;

    err = search_titles(list, ns, prefix, len, 0, 0, list->count, first,
                        &before, greater);
    if (err != TZ_OK)
        return err;
    if (*first < list->count) {
        err = list_entry(list, *first, entry);
        if (err != TZ_OK)
            return err;
        match = (list->kind == TZ_LIST_ARTICLES || entry->ns == ns)
                && entry->title_len >= len
                && (len == 0 || memcmp(entry->title, prefix, len) == 0);
        tz_entry_free(entry);
    }
    if (match)
        return TZ_OK;
    /* No title starts with an empty prefix: the namespace has no entry that
     * is not deprecated. */
    if (len > 0 || list->kind == TZ_LIST_ARTICLES)
        return TZ_ERR_NOT_FOUND;
    err = only_deprecated(list, ns, *first, first, greater);
    if (err != TZ_OK)
        return err;
    err = list_entry(list, *first, entry);
    if (err == TZ_OK)
        tz_entry_free(entry);
    return err;
}

tz_error tz_find_title_prefix(const tz_archive *archive, char ns,
                              const char *prefix, uint32_t *index)
{
    tz_list list;
    tz_entry_info e;
    uint64_t first, greater;
    tz_error err;

    if (archive == NULL || prefix == NULL || index == NULL)
        return TZ_ERR_ARG;
    if (!has_title_list(archive))
        return TZ_ERR_NO_TITLE_LIST;
    title_list(archive, &list);
    err = first_title(&list, ns, prefix, &first, &e, &greater);
    if (err == TZ_OK)
        *index = e.index;
    return err;
}

/* The listing of articles X/listing/titleOrdered/v1 as a list. The listing
 * is in a cluster with no compression, so the items are bytes of the
 * archive: tz__raw_blob checks that they are in it. */
static tz_error article_list(const tz_archive *archive, tz_list *list)
{
    uint32_t index;
    uint64_t pos, size;
    tz_error err;

    err = tz_find_path(archive, 'X', TZ_ARTICLE_LIST_PATH, &index);
    if (err == TZ_ERR_NOT_FOUND)
        return TZ_ERR_NO_ARTICLE_LIST;
    if (err != TZ_OK)
        return err;
    err = tz__raw_blob(archive, index, &pos, &size);
    /* A redirect or a deprecated entry at the path of the listing. */
    if (err == TZ_ERR_NOT_CONTENT)
        return TZ_ERR_FORMAT;
    if (err != TZ_OK)
        return err;
    if (size % 4u != 0)
        return TZ_ERR_FORMAT;
    list->archive = archive;
    list->kind = TZ_LIST_ARTICLES;
    list->pos = pos;
    list->count = size / 4u;
    return TZ_OK;
}

tz_error tz_find_article_prefix(const tz_archive *archive, const char *prefix,
                                uint32_t *index)
{
    tz_list list;
    tz_entry_info e;
    uint64_t first, greater;
    tz_error err;

    if (archive == NULL || prefix == NULL || index == NULL)
        return TZ_ERR_ARG;
    err = article_list(archive, &list);
    if (err != TZ_OK)
        return err;
    err = first_title(&list, 'C', prefix, &first, &e, &greater);
    if (err != TZ_OK)
        return err;
    if (e.ns != 'C')
        return TZ_ERR_FORMAT;
    *index = e.index;
    return TZ_OK;
}

/* ------------------------------------------------------------ list handle */

tz_error tz_list_open(const tz_archive *archive, tz_list_kind kind,
                      tz_list **list)
{
    tz_list found, *l;
    tz_error err;

    if (list != NULL)
        *list = NULL;
    if (archive == NULL || list == NULL)
        return TZ_ERR_ARG;
    if (kind == TZ_LIST_TITLES) {
        if (!has_title_list(archive))
            return TZ_ERR_NO_TITLE_LIST;
        title_list(archive, &found);
    } else if (kind == TZ_LIST_ARTICLES) {
        err = article_list(archive, &found);
        if (err != TZ_OK)
            return err;
    } else {
        return TZ_ERR_ARG;
    }
    l = malloc(sizeof(*l));
    if (l == NULL)
        return TZ_ERR_NOMEM;
    *l = found;
    *list = l;
    return TZ_OK;
}

uint64_t tz_list_count(const tz_list *list)
{
    return list == NULL ? 0 : list->count;
}

tz_error tz_list_close(tz_list *list)
{
    free(list);
    return TZ_OK;
}

tz_error tz_list_item(const tz_list *list, uint64_t position,
                      uint32_t *index)
{
    if (list == NULL || index == NULL)
        return TZ_ERR_ARG;
    if (position >= list->count)
        return TZ_ERR_RANGE;
    return list_item(list, position, index);
}

tz_error tz_list_prefix(const tz_list *list, char ns, const char *prefix,
                        uint64_t *first, uint64_t *end)
{
    uint64_t start, greater, found, after;
    tz_entry_info e;
    tz_error err;

    if (first != NULL)
        *first = 0;
    if (end != NULL)
        *end = 0;
    if (list == NULL || prefix == NULL || first == NULL || end == NULL)
        return TZ_ERR_ARG;
    if (list->kind == TZ_LIST_ARTICLES && ns != 'C')
        return TZ_ERR_ARG;
    err = first_title(list, ns, prefix, &start, &e, &greater);
    if (err != TZ_OK)
        return err;
    /* The first item must be in C, as for tz_find_article_prefix. */
    if (list->kind == TZ_LIST_ARTICLES && e.ns != 'C')
        return TZ_ERR_FORMAT;
    if (e.kind == TZ_ENTRY_DEPRECATED) {
        *first = start;
        *end = greater;
        return TZ_OK;
    }
    /* The position after the last item, from start, whose title starts with
     * the prefix. */
    err = search_titles(list, ns, prefix, strlen(prefix), 1, start + 1u,
                        greater, &found, &after, NULL);
    if (err != TZ_OK)
        return err;
    *first = start;
    *end = after;
    return TZ_OK;
}
