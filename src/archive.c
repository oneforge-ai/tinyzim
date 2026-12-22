/* Open and close, the header, and the MIME type list. */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

/* The length of one read of the MIME type list. */
#define TZ_MIME_BLOCK 4096u

static tz_error read_header(tz_archive *archive)
{
    unsigned char b[TZ_HEADER_SIZE];
    tz_header_fields *h = &archive->header;
    tz_error err;

    if (archive->size < TZ_HEADER_SIZE)
        return TZ_ERR_FORMAT;
    err = tz__read_at(archive, 0, b, sizeof(b));
    if (err != TZ_OK)
        return err;
    h->magic_number = tz__le32(b + 0);
    h->major_version = tz__le16(b + 4);
    h->minor_version = tz__le16(b + 6);
    memcpy(h->uuid, b + 8, 16);
    h->entry_count = tz__le32(b + 24);
    h->cluster_count = tz__le32(b + 28);
    h->path_ptr_pos = tz__le64(b + 32);
    h->title_ptr_pos = tz__le64(b + 40);
    h->cluster_ptr_pos = tz__le64(b + 48);
    h->mime_list_pos = tz__le64(b + 56);
    h->main_page = tz__le32(b + 64);
    h->layout_page = tz__le32(b + 68);
    h->checksum_pos = tz__le64(b + 72);
    if (h->magic_number != TZ_MAGIC)
        return TZ_ERR_FORMAT;
    if (h->major_version != 5 && h->major_version != 6)
        return TZ_ERR_VERSION;
    /* "The MIME type list always follows directly after the header". */
    if (h->mime_list_pos < TZ_HEADER_SIZE)
        return TZ_ERR_FORMAT;
    if (h->mime_list_pos >= archive->size)
        return TZ_ERR_RANGE;
    return TZ_OK;
}

/* The end of the space of the MIME type list. The list follows directly
 * after the header (the specification, "MIME Type List"), so a different
 * part of the archive that starts after mimeListPos starts after the end
 * of the list: the path pointer list, the title pointer list, the cluster
 * pointer list, the checksum, and cluster 0. *bound is the first of these
 * positions that is in the archive, or the size of the archive; *cut is 1
 * when *bound is a position of a part. A position at mimeListPos or before
 * it, or out of the archive, is not a bound: it is a different defect that
 * the read of that part finds, or a value that tells that the part is
 * absent (titlePtrPos 0xffffffffffffffff, TZ_NO_TITLE_LIST_POS). */
static tz_error mime_bound(tz_archive *archive, uint64_t *bound, int *cut)
{
    const tz_header_fields *h = &archive->header;
    uint64_t parts[5];
    unsigned n = 0, i;

    parts[n++] = h->path_ptr_pos;
    parts[n++] = h->title_ptr_pos;
    parts[n++] = h->cluster_ptr_pos;
    parts[n++] = h->checksum_pos;
    if (h->cluster_count > 0 && h->cluster_ptr_pos <= archive->size
        && archive->size - h->cluster_ptr_pos >= 8) {
        unsigned char b[8];
        tz_error err = tz__read_at(archive, h->cluster_ptr_pos, b, 8);

        if (err != TZ_OK)
            return err;
        parts[n++] = tz__le64(b);
    }
    *bound = archive->size;
    *cut = 0;
    for (i = 0; i < n; i++) {
        if (parts[i] > h->mime_list_pos && parts[i] < *bound) {
            *bound = parts[i];
            *cut = 1;
        }
    }
    return TZ_OK;
}

/* Reads the MIME type list: zero-terminated strings, and an empty string
 * at the end. TZ_ERR_FORMAT: the list has no end before a different part
 * of the archive (mime_bound), or in TZ_MIME_LIST_MAX bytes. TZ_ERR_RANGE:
 * the list has no end before the end of the archive. */
static tz_error read_mimes(tz_archive *archive)
{
    uint64_t pos = archive->header.mime_list_pos;
    uint64_t left, bound;
    size_t cap = 0, len = 0, i, start;
    uint32_t count = 0, k;
    char *data = NULL;
    int ended = 0, cut;
    tz_error err;

    err = mime_bound(archive, &bound, &cut);
    if (err != TZ_OK)
        return err;
    left = bound - pos;
    if (left > TZ_MIME_LIST_MAX) {
        left = TZ_MIME_LIST_MAX;
        cut = 1;
    }
    while (!ended) {
        size_t n, end;

        if (len == left) {
            free(data);
            return cut ? TZ_ERR_FORMAT : TZ_ERR_RANGE;
        }
        n = left - len < TZ_MIME_BLOCK ? (size_t)(left - len) : TZ_MIME_BLOCK;
        if (len + n > cap) {
            size_t want = cap == 0 ? TZ_MIME_BLOCK : cap * 2;
            char *grown;

            if (want < len + n)
                want = len + n;
            grown = realloc(data, want);
            if (grown == NULL) {
                free(data);
                return TZ_ERR_NOMEM;
            }
            data = grown;
            cap = want;
        }
        err = tz__read_at(archive, pos + len, data + len, n);
        if (err != TZ_OK) {
            free(data);
            return err;
        }
        end = len + n;
        /* The list ends at a zero byte that starts a string. */
        for (i = len; i < end; i++) {
            if (data[i] == '\0' && (i == 0 || data[i - 1] == '\0')) {
                ended = 1;
                len = i + 1;
                break;
            }
        }
        if (!ended)
            len = end;
    }
    /* Count the strings before the empty string, and keep their starts. */
    for (i = 0; i + 1 < len; i++)
        if (data[i] == '\0')
            count++;
    archive->mime_start = malloc((count ? count : 1) * sizeof(uint32_t));
    if (archive->mime_start == NULL) {
        free(data);
        return TZ_ERR_NOMEM;
    }
    start = 0;
    k = 0;
    for (i = 0; i + 1 < len; i++) {
        if (data[i] == '\0') {
            archive->mime_start[k++] = (uint32_t)start;
            start = i + 1;
        }
    }
    archive->mime_data = data;
    archive->mime_count = count;
    return TZ_OK;
}

tz_error tz_open(const char *path, tz_archive **out)
{
    tz_archive *archive;
    tz_error err;

    if (out == NULL)
        return TZ_ERR_ARG;
    *out = NULL;
    if (path == NULL)
        return TZ_ERR_ARG;
    archive = calloc(1, sizeof(*archive));
    if (archive == NULL)
        return TZ_ERR_NOMEM;
    err = tz__open_parts(archive, path);
    if (err == TZ_OK)
        err = read_header(archive);
    if (err == TZ_OK)
        err = read_mimes(archive);
    if (err != TZ_OK) {
        tz_close(archive);
        return err;
    }
    *out = archive;
    return TZ_OK;
}

void tz_close(tz_archive *archive)
{
    if (archive == NULL)
        return;
    tz__close_parts(archive);
    free(archive->mime_data);
    free(archive->mime_start);
    free(archive);
}

const tz_header_fields *tz_header(const tz_archive *archive)
{
    return archive == NULL ? NULL : &archive->header;
}

uint64_t tz_archive_size(const tz_archive *archive)
{
    return archive == NULL ? 0 : archive->size;
}

uint32_t tz_mime_count(const tz_archive *archive)
{
    return archive == NULL ? 0 : archive->mime_count;
}

tz_error tz_mime(const tz_archive *archive, uint32_t index, const char **mime)
{
    if (archive == NULL || mime == NULL)
        return TZ_ERR_ARG;
    *mime = NULL;
    if (index >= archive->mime_count)
        return TZ_ERR_RANGE;
    *mime = archive->mime_data + archive->mime_start[index];
    return TZ_OK;
}

uint32_t tz_abi_version(void)
{
    return TZ_ABI_VERSION;
}

const char *tz_strerror(tz_error error)
{
    switch (error) {
    case TZ_OK:
        return "no error";
    case TZ_ERR_ARG:
        return "bad argument";
    case TZ_ERR_IO:
        return "cannot open or read a file";
    case TZ_ERR_NOMEM:
        return "out of memory";
    case TZ_ERR_FORMAT:
        return "not a ZIM archive that tinyzim can read";
    case TZ_ERR_VERSION:
        return "the major version is not 5 or 6";
    case TZ_ERR_RANGE:
        return "a position or an index is out of the archive";
    case TZ_ERR_NOT_FOUND:
        return "not found";
    case TZ_ERR_NO_TITLE_LIST:
        return "the archive has no title pointer list";
    case TZ_ERR_NOT_CONTENT:
        return "the entry is a redirect or a deprecated entry";
    case TZ_ERR_BUFFER:
        return "the buffer is too small";
    case TZ_ERR_UNSUPPORTED:
        return "a compression that this build cannot read";
    case TZ_ERR_NO_ARTICLE_LIST:
        return "the archive has no article listing "
               "(X/listing/titleOrdered/v1)";
    }
    return "unknown error";
}
