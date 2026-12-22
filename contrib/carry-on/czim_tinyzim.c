#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "czim.h"
#include "tinyzim.h"

#define PART_SIZE 65536u
#define BLOBS_IN_ONE_PASS 8192u
#define REDIRECT_LIMIT 64u
#define METADATA_LIMIT (1024u * 1024u)

struct czim_archive {
    tz_archive *zim;
    pthread_mutex_t lock;
    uint64_t references;
    uint64_t entry_count;
    int has_content_namespace;
};

struct czim_item {
    czim_archive *arch;
    uint32_t cluster;
    uint32_t blob;
    uint16_t mime;
    char *path;
    char *title;
    uint64_t size;
    tz_cluster_reader *reader;
    unsigned char *part;
    void *whole;
    const unsigned char *held;
    uint64_t held_offset;
    uint64_t held_length;
    int sized;
    int failed;
};

static void lock(czim_archive *arch)
{
    pthread_mutex_lock(&arch->lock);
}

static void unlock(czim_archive *arch)
{
    pthread_mutex_unlock(&arch->lock);
}

static int32_t give_string(const char *text, size_t length, char *buf,
                           uint32_t buf_len)
{
    if (length >= INT32_MAX)
        return -1;
    if (buf != NULL && buf_len != 0) {
        size_t copied = length < buf_len ? length : buf_len - 1u;

        if (copied != 0)
            memcpy(buf, text, copied);
        buf[copied] = '\0';
    }
    return (int32_t)length + 1;
}

static void clear_string(char *buf, uint32_t buf_len)
{
    if (buf != NULL && buf_len != 0)
        buf[0] = '\0';
}

static int32_t give_error(char *buf, uint32_t buf_len)
{
    clear_string(buf, buf_len);
    return -1;
}

static int32_t give_absent(char *buf, uint32_t buf_len)
{
    clear_string(buf, buf_len);
    return 0;
}

static int resolve(const tz_archive *zim, uint32_t *index,
                   tz_entry_info *entry)
{
    unsigned hops;

    for (hops = 0; hops <= REDIRECT_LIMIT; hops++) {
        if (tz_entry(zim, *index, entry) != TZ_OK)
            return 0;
        if (entry->kind == TZ_ENTRY_CONTENT)
            return 1;
        if (entry->kind != TZ_ENTRY_REDIRECT) {
            tz_entry_free(entry);
            return 0;
        }
        *index = entry->redirect_index;
        tz_entry_free(entry);
    }
    return 0;
}

static char *path_of_entry(const czim_archive *arch,
                           const tz_entry_info *entry)
{
    size_t prefix = arch->has_content_namespace ? 0u : 2u;
    char *path;

    if (arch->has_content_namespace && entry->ns != 'C')
        return NULL;
    path = malloc(prefix + (size_t)entry->path_len + 1u);
    if (path == NULL)
        return NULL;
    if (prefix != 0) {
        path[0] = entry->ns;
        path[1] = '/';
    }
    memcpy(path + prefix, entry->path, (size_t)entry->path_len + 1u);
    return path;
}

static int find_entry(const czim_archive *arch, const char *path,
                      uint32_t *index)
{
    if (arch->has_content_namespace)
        return tz_find_path(arch->zim, 'C', path, index) == TZ_OK;
    if (path[0] == '\0' || path[1] != '/')
        return 0;
    return tz_find_path(arch->zim, path[0], path + 2, index) == TZ_OK;
}

static int first_of_namespace(const tz_archive *zim, unsigned char ns,
                              uint32_t *first)
{
    uint32_t low = 0;
    uint32_t high = tz_entry_count(zim);

    while (low < high) {
        uint32_t middle = low + (high - low) / 2u;
        tz_entry_info entry;

        if (tz_entry(zim, middle, &entry) != TZ_OK)
            return 0;
        if ((unsigned char)entry.ns < ns)
            low = middle + 1u;
        else
            high = middle;
        tz_entry_free(&entry);
    }
    *first = low;
    return 1;
}

static int count_entries(czim_archive *arch)
{
    uint32_t first;
    uint32_t end;

    if (!arch->has_content_namespace) {
        arch->entry_count = tz_entry_count(arch->zim);
        return 1;
    }
    if (!first_of_namespace(arch->zim, 'C', &first)
        || !first_of_namespace(arch->zim, 'D', &end) || end < first)
        return 0;
    arch->entry_count = end - first;
    return 1;
}

static int ends_with(const char *text, const char *end)
{
    size_t text_length = strlen(text);
    size_t end_length = strlen(end);

    return text_length >= end_length
           && strcmp(text + text_length - end_length, end) == 0;
}

static tz_archive *open_zim(const char *path)
{
    tz_archive *zim = NULL;
    tz_error err = tz_open(path, &zim);
    size_t length;
    char *first_chunk;

    if (err != TZ_ERR_IO || !ends_with(path, ".zim")
        || access(path, F_OK) == 0 || errno != ENOENT)
        return zim;
    length = strlen(path);
    first_chunk = malloc(length + 3u);
    if (first_chunk == NULL)
        return NULL;
    memcpy(first_chunk, path, length);
    memcpy(first_chunk + length, "aa", 3u);
    tz_open(first_chunk, &zim);
    free(first_chunk);
    return zim;
}

czim_archive *czim_open(const char *utf8_path)
{
    czim_archive *arch;
    const tz_header_fields *header;

    if (utf8_path == NULL)
        return NULL;
    arch = calloc(1, sizeof(*arch));
    if (arch == NULL)
        return NULL;
    arch->zim = open_zim(utf8_path);
    if (arch->zim == NULL) {
        free(arch);
        return NULL;
    }
    header = tz_header(arch->zim);
    arch->has_content_namespace =
        header->major_version == 6 && header->minor_version >= 1;
    arch->references = 1;
    if (!count_entries(arch) || pthread_mutex_init(&arch->lock, NULL) != 0) {
        tz_close(arch->zim);
        free(arch);
        return NULL;
    }
    return arch;
}

czim_archive *czim_open_noxapian(const char *utf8_path)
{
    return czim_open(utf8_path);
}

static void release_archive(czim_archive *arch)
{
    uint64_t left;

    lock(arch);
    left = --arch->references;
    unlock(arch);
    if (left != 0)
        return;
    pthread_mutex_destroy(&arch->lock);
    tz_close(arch->zim);
    free(arch);
}

void czim_close(czim_archive *arch)
{
    if (arch != NULL)
        release_archive(arch);
}

int32_t czim_uuid(czim_archive *arch, char *buf, uint32_t buf_len)
{
    static const char digits[] = "0123456789abcdef";
    const tz_header_fields *header;
    char text[36];
    size_t length = 0;
    size_t i;

    if (arch == NULL)
        return give_error(buf, buf_len);
    lock(arch);
    header = tz_header(arch->zim);
    for (i = 0; i < sizeof(header->uuid); i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10)
            text[length++] = '-';
        text[length++] = digits[header->uuid[i] >> 4];
        text[length++] = digits[header->uuid[i] & 0x0fu];
    }
    unlock(arch);
    return give_string(text, length, buf, buf_len);
}

static int32_t give_metadata(const tz_archive *zim, const char *name,
                             char *buf, uint32_t buf_len)
{
    tz_entry_info entry;
    uint32_t index;
    uint64_t size = 0;
    unsigned char *value;
    int32_t result;
    tz_error err = tz_find_path(zim, 'M', name, &index);

    if (err == TZ_ERR_NOT_FOUND)
        return give_absent(buf, buf_len);
    if (err != TZ_OK || !resolve(zim, &index, &entry))
        return give_error(buf, buf_len);
    tz_entry_free(&entry);
    err = tz_content(zim, index, NULL, 0, &size);
    if ((err != TZ_OK && err != TZ_ERR_BUFFER) || size > METADATA_LIMIT)
        return give_error(buf, buf_len);
    value = malloc((size_t)size + 1u);
    if (value == NULL)
        return give_error(buf, buf_len);
    if (tz_content(zim, index, value, (size_t)size, &size) != TZ_OK
        || memchr(value, '\0', (size_t)size) != NULL)
        result = give_error(buf, buf_len);
    else
        result = give_string((const char *)value, (size_t)size, buf, buf_len);
    free(value);
    return result;
}

int32_t czim_title(czim_archive *arch, char *buf, uint32_t buf_len)
{
    int32_t result;

    if (arch == NULL)
        return give_error(buf, buf_len);
    lock(arch);
    result = give_metadata(arch->zim, "Title", buf, buf_len);
    unlock(arch);
    return result;
}

uint64_t czim_filesize(czim_archive *arch)
{
    uint64_t size;

    if (arch == NULL)
        return 0;
    lock(arch);
    size = tz_archive_size(arch->zim);
    unlock(arch);
    return size;
}

uint64_t czim_entry_count(czim_archive *arch)
{
    return arch == NULL ? 0 : arch->entry_count;
}

static int find_main_entry(const czim_archive *arch, uint32_t *index)
{
    uint32_t main_page = tz_header(arch->zim)->main_page;

    if (main_page != UINT32_MAX) {
        *index = main_page;
        return 1;
    }
    return arch->has_content_namespace
           && tz_find_path(arch->zim, 'W', "mainPage", index) == TZ_OK;
}

int32_t czim_main_path(czim_archive *arch, char *buf, uint32_t buf_len)
{
    tz_entry_info entry;
    uint32_t index;
    char *path = NULL;
    int32_t result;

    if (arch == NULL)
        return give_error(buf, buf_len);
    lock(arch);
    if (find_main_entry(arch, &index) && resolve(arch->zim, &index, &entry)) {
        path = path_of_entry(arch, &entry);
        tz_entry_free(&entry);
    }
    unlock(arch);
    if (path == NULL)
        return give_error(buf, buf_len);
    result = give_string(path, strlen(path), buf, buf_len);
    free(path);
    return result;
}

static void close_reader(czim_item *item)
{
    tz_cluster_close(item->reader);
    item->reader = NULL;
    free(item->part);
    item->part = NULL;
    item->held = NULL;
    item->held_offset = 0;
    item->held_length = 0;
}

static void close_reader_at_end(czim_item *item)
{
    if (item->held_offset + item->held_length != item->size)
        return;
    tz_cluster_close(item->reader);
    item->reader = NULL;
}

static int next_part(czim_item *item, tz_blob_part *part)
{
    return tz_cluster_next(item->reader, item->part, PART_SIZE, part) == TZ_OK
           && !part->end;
}

static void hold_part(czim_item *item, const tz_blob_part *part)
{
    item->held = item->part;
    item->held_offset = part->offset;
    item->held_length = part->length;
}

static int start_stream(czim_item *item)
{
    tz_blob_part part;

    close_reader(item);
    item->part = malloc(PART_SIZE);
    if (item->part == NULL
        || tz_cluster_open(item->arch->zim, item->cluster, &item->reader)
               != TZ_OK)
        return 0;
    do {
        if (!next_part(item, &part) || part.blob > item->blob)
            return 0;
    } while (part.blob != item->blob);
    if (item->sized && part.blob_size != item->size)
        return 0;
    item->sized = 1;
    item->size = part.blob_size;
    hold_part(item, &part);
    close_reader_at_end(item);
    return 1;
}

static int continue_stream(czim_item *item)
{
    tz_blob_part part;
    uint64_t expected = item->held_offset + item->held_length;

    if (!next_part(item, &part) || part.blob != item->blob
        || part.offset != expected || part.length == 0)
        return 0;
    hold_part(item, &part);
    close_reader_at_end(item);
    return 1;
}

static int hold_whole(czim_item *item, uint32_t index)
{
    size_t size;

    if (tz_content_alloc(item->arch->zim, index, &item->whole, &size) != TZ_OK)
        return 0;
    item->size = size;
    item->held = item->whole;
    item->held_length = size;
    return 1;
}

static void free_item(czim_item *item)
{
    close_reader(item);
    tz_content_free(item->whole);
    free(item->path);
    free(item->title);
    free(item);
}

static czim_item *load_item(czim_archive *arch, const char *utf8_path)
{
    tz_entry_info entry;
    uint32_t index;
    czim_item *item;
    int loaded;

    if (!find_entry(arch, utf8_path, &index)
        || !resolve(arch->zim, &index, &entry))
        return NULL;
    item = calloc(1, sizeof(*item));
    if (item == NULL) {
        tz_entry_free(&entry);
        return NULL;
    }
    item->arch = arch;
    item->cluster = entry.cluster_number;
    item->blob = entry.blob_number;
    item->mime = entry.mime_field;
    item->path = path_of_entry(arch, &entry);
    item->title = malloc((size_t)entry.title_len + 1u);
    if (item->title != NULL)
        memcpy(item->title, entry.title, (size_t)entry.title_len + 1u);
    tz_entry_free(&entry);
    loaded = item->path != NULL && item->title != NULL
             && (item->blob < BLOBS_IN_ONE_PASS ? start_stream(item)
                                                : hold_whole(item, index));
    if (!loaded) {
        free_item(item);
        return NULL;
    }
    return item;
}

czim_item *czim_item_open(czim_archive *arch, const char *utf8_path)
{
    czim_item *item;

    if (arch == NULL || utf8_path == NULL)
        return NULL;
    lock(arch);
    item = load_item(arch, utf8_path);
    if (item != NULL)
        arch->references++;
    unlock(arch);
    return item;
}

void czim_item_close(czim_item *item)
{
    czim_archive *arch;

    if (item == NULL)
        return;
    arch = item->arch;
    lock(arch);
    free_item(item);
    unlock(arch);
    release_archive(arch);
}

uint64_t czim_item_size(czim_item *item)
{
    return item == NULL ? 0 : item->size;
}

int32_t czim_item_mimetype(czim_item *item, char *buf, uint32_t buf_len)
{
    const char *mime = NULL;
    int32_t result = -1;

    if (item == NULL)
        return give_error(buf, buf_len);
    lock(item->arch);
    if (tz_mime(item->arch->zim, item->mime, &mime) == TZ_OK)
        result = give_string(mime, strlen(mime), buf, buf_len);
    unlock(item->arch);
    return result < 0 ? give_error(buf, buf_len) : result;
}

int32_t czim_item_path(czim_item *item, char *buf, uint32_t buf_len)
{
    if (item == NULL)
        return give_error(buf, buf_len);
    return give_string(item->path, strlen(item->path), buf, buf_len);
}

int32_t czim_item_title(czim_item *item, char *buf, uint32_t buf_len)
{
    if (item == NULL)
        return give_error(buf, buf_len);
    return give_string(item->title, strlen(item->title), buf, buf_len);
}

static int64_t copy_range(czim_item *item, uint64_t offset, uint64_t length,
                          uint8_t *buf)
{
    uint64_t done = 0;

    while (done < length) {
        uint64_t at = offset + done;

        if (at >= item->held_offset
            && at - item->held_offset < item->held_length) {
            uint64_t skipped = at - item->held_offset;
            uint64_t count = item->held_length - skipped;

            if (count > length - done)
                count = length - done;
            memcpy(buf + done, item->held + skipped, (size_t)count);
            done += count;
        } else if (at < item->held_offset || item->reader == NULL) {
            if (!start_stream(item))
                return -1;
        } else if (!continue_stream(item)) {
            return -1;
        }
    }
    return (int64_t)done;
}

int64_t czim_item_read(czim_item *item, uint64_t offset, uint64_t len,
                       uint8_t *buf)
{
    int64_t result;

    if (item == NULL || buf == NULL)
        return -1;
    lock(item->arch);
    if (item->failed) {
        result = -1;
    } else if (offset >= item->size) {
        result = 0;
    } else {
        if (len > item->size - offset)
            len = item->size - offset;
        if (len > INT64_MAX)
            len = INT64_MAX;
        result = copy_range(item, offset, len, buf);
        if (result < 0) {
            item->failed = 1;
            close_reader(item);
        }
    }
    unlock(item->arch);
    return result;
}

int32_t czim_item_direct_access(czim_item *item, char *path_buf,
                                uint32_t path_len, uint64_t *offset_out)
{
    (void)path_len;
    if (item == NULL || path_buf == NULL || offset_out == NULL)
        return -1;
    return 0;
}
