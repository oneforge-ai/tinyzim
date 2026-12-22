/* tinyzim: a small, read-only reader for ZIM archives.
 *
 * Written from the ZIM specification only
 * (https://wiki.openzim.org/wiki/ZIM_file_format, revision 31500 of
 * 2026-09-12).
 *
 * Rules of the library: each offset in the archive is uint64_t; each read
 * of the archive goes through one read-at function; the library has no
 * exit, no abort, no print, and no global state. Each function that can
 * fail returns a tz_error. A handle is not safe for use by two threads at
 * the same time; two handles are independent.
 */
#ifndef TINYZIM_H
#define TINYZIM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The shared library (make shared) builds the code with
 * -fvisibility=hidden: only the functions that this header declares are
 * exported. The internal functions (src/internal.h, names that start with
 * "tz__") are not. */
#if defined(__GNUC__)
#pragma GCC visibility push(default)
#endif

/* The number of the binary interface (ABI) of the library. A caller in a
 * different language (for example Python with ctypes, or LuaJIT with its
 * FFI) writes the structs and the signatures of this header again. It
 * compares tz_abi_version() with the number that its copy was written for.
 * The number increases by 1 when a struct of this header changes (a
 * field, its type, or its order), when the signature of a function or the
 * value of an enum constant changes, or when a function goes away. A new
 * function, a new enum constant, and a new #define do not increase it.
 * After ABI 1, the three structs that a caller allocates or reads
 * (tz_header_fields, tz_entry_info, and tz_blob_part) do not change: no new
 * field, no new type, and no new order. New data comes from a new
 * function. */
#define TZ_ABI_VERSION 1

/* The ABI number of the library that is loaded: TZ_ABI_VERSION of the
 * header that the library was built with. */
uint32_t tz_abi_version(void);

/* The handle of one open archive. */
typedef struct tz_archive tz_archive;

typedef enum tz_error {
    TZ_OK = 0,
    TZ_ERR_ARG = 1,     /* a bad argument, for example a NULL pointer */
    TZ_ERR_IO = 2,      /* a file cannot be opened or read */
    TZ_ERR_NOMEM = 3,   /* a memory allocation failed */
    TZ_ERR_FORMAT = 4,  /* the bytes are not a ZIM archive that the reader can read */
    TZ_ERR_VERSION = 5, /* the major version is not 5 or 6 */
    TZ_ERR_RANGE = 6,   /* an index or a position is out of the archive */
    TZ_ERR_NOT_FOUND = 7,    /* no entry has the path or the title prefix */
    TZ_ERR_NO_TITLE_LIST = 8, /* the title pointer list is not in the archive */
    TZ_ERR_NOT_CONTENT = 9,  /* the entry is a redirect or a deprecated entry */
    TZ_ERR_BUFFER = 10,      /* the buffer of the caller is too small */
    TZ_ERR_UNSUPPORTED = 11, /* a compression that this build cannot read */
    TZ_ERR_NO_ARTICLE_LIST = 12 /* the listing X/listing/titleOrdered/v1 is
                                 * not in the archive */
} tz_error;

/* The fields of the header (the specification, "Header"). The names are
 * the names of the specification. */
typedef struct tz_header_fields {
    uint32_t magic_number;    /* 72173914 */
    uint16_t major_version;
    uint16_t minor_version;
    uint8_t uuid[16];
    uint32_t entry_count;
    uint32_t cluster_count;
    uint64_t path_ptr_pos;
    uint64_t title_ptr_pos;
    uint64_t cluster_ptr_pos;
    uint64_t mime_list_pos;
    uint32_t main_page;       /* 0xffffffff: no main page */
    uint32_t layout_page;
    uint64_t checksum_pos;
} tz_header_fields;

/* The limit of the reader for the length of the MIME type list, with its
 * zero bytes. The specification gives no limit. */
#define TZ_MIME_LIST_MAX (1024u * 1024u)

/* The namespace of the articles. The functions below that have an argument
 * ns do not choose the namespace: the caller does. Two fields of the header
 * decide it (the specification, "Major & Minor versions"):
 *   - major_version 5, or major_version 6 with minor_version 0: the "old"
 *     namespaces. The articles are in 'A'; images and files are in 'I', the
 *     layout (for example CSS) is in '-', and the metadata is in 'M' (the
 *     page "ZIM file format old namespace", section "Namespaces",
 *     https://wiki.openzim.org/wiki/ZIM_file_format_old_namespace, revision
 *     31302 of 2023-11-11, which has the other old namespaces too).
 *   - major_version 6 with minor_version 1 or more: the "new" namespaces.
 *     All the content of the user (articles, images, and files) is in 'C';
 *     the metadata is in 'M', the well known entries (for example the main
 *     page) are in 'W', and the search indexes are in 'X' (the
 *     specification, "Namespaces"). */

/* Opens the archive at path, and reads its header and its MIME type list.
 * Which bytes are the archive:
 *   - a name "<name>.zimXY" (X and Y from 'a' to 'z'): a chunk of a split
 *     archive (the specification, "Split ZIM archives in chunks"). The
 *     archive is the chunks "<name>.zimaa", "<name>.zimab", ... joined, in
 *     order, while they exist. The chunk at path must be one of them. A
 *     chunk that exists and that cannot be opened gives TZ_ERR_IO. When
 *     the first chunk "<name>.zimaa" does not exist, the name is not the
 *     name of a chunk: the file at path is one file, as below.
 *   - a file that starts with the magic number: the archive starts at 0.
 *   - a different file: an embedded archive (the specification, "Header").
 *     The archive starts at the first magic number in the file.
 * A path that is not a regular file, for example a pipe or a folder, gives
 * TZ_ERR_IO; the call does not wait for a writer of a pipe. A program that
 * the caller starts does not get the open files (O_CLOEXEC).
 * On success, *out is the new handle and the result is TZ_OK. On a failure,
 * *out is NULL. */
tz_error tz_open(const char *path, tz_archive **out);

/* Closes the archive and frees its memory. A NULL archive does nothing. */
void tz_close(tz_archive *archive);

/* The fields of the header. The pointer is valid until tz_close. NULL for
 * a NULL archive. */
const tz_header_fields *tz_header(const tz_archive *archive);

/* The size of the archive in bytes, from its magic number to the end of
 * its last file. 0 for a NULL archive. */
uint64_t tz_archive_size(const tz_archive *archive);

/* The number of MIME types in the MIME type list. */
uint32_t tz_mime_count(const tz_archive *archive);

/* The MIME type for an index of the MIME type list, as a zero-terminated
 * string in *mime. The string is valid until tz_close. TZ_ERR_RANGE when
 * index is tz_mime_count() or more. */
tz_error tz_mime(const tz_archive *archive, uint32_t index, const char **mime);

/* The kinds of directory entries (the specification, "Directory Entries"). */
typedef enum tz_entry_kind {
    TZ_ENTRY_CONTENT = 0,   /* a content entry: a MIME index, a cluster, a blob */
    TZ_ENTRY_REDIRECT = 1,  /* mimetype 0xffff: a redirect index */
    TZ_ENTRY_DEPRECATED = 2 /* mimetype 0xfffe or 0xfffd: "ignore the whole
                             * dirent"; the path and the title are empty */
} tz_entry_kind;

/* The value of the mimetype field of a redirect entry. */
#define TZ_MIME_REDIRECT 0xffffu

/* The limit of the reader for the length of the path and the title of one
 * entry, with their zero bytes. The specification gives no limit. */
#define TZ_ENTRY_TEXT_MAX (1024u * 1024u)

/* One directory entry. tz_entry fills it; tz_entry_free frees it. */
typedef struct tz_entry_info {
    uint32_t index;        /* the index in the path pointer list */
    tz_entry_kind kind;
    uint16_t mime_field;   /* the mimetype field as in the archive: the index
                            * in the MIME type list for a content entry */
    char ns;               /* the namespace */
    uint32_t redirect_index; /* a redirect: the index of the target entry */
    uint32_t cluster_number; /* a content entry: the cluster */
    uint32_t blob_number;    /* a content entry: the blob in the cluster */
    char *path;            /* zero-terminated; the archive has no zero byte in
                            * a path */
    uint32_t path_len;
    char *title;           /* zero-terminated. A title that is empty in the
                            * archive is the path ("in case it is empty, the
                            * path is used as title"); then title == path */
    uint32_t title_len;
} tz_entry_info;

/* The number of entries (entryCount of the header). 0 for a NULL archive. */
uint32_t tz_entry_count(const tz_archive *archive);

/* Reads the entry with the index in the path pointer list (0 to
 * tz_entry_count() - 1) into *entry. On success, free it with
 * tz_entry_free. On a failure, entry->path and entry->title are NULL.
 * TZ_ERR_RANGE: the index is tz_entry_count() or more, or a part of the
 * entry is out of the archive. TZ_ERR_FORMAT: a MIME index, a cluster
 * number, or a redirect index that is out of its list, or a path and a
 * title longer than TZ_ENTRY_TEXT_MAX. */
tz_error tz_entry(const tz_archive *archive, uint32_t index,
                  tz_entry_info *entry);

/* Frees the strings of an entry that tz_entry filled. A NULL entry, or an
 * entry with NULL strings, does nothing. */
void tz_entry_free(tz_entry_info *entry);

/* The searches (tz_find_path, tz_find_title_prefix, tz_find_article_prefix,
 * and tz_list_prefix) ignore the deprecated entries: a deprecated entry has
 * no path and no title, and it does not hide a different entry. One
 * exception: in a namespace that has only deprecated entries, tz_find_path
 * with the path "", and tz_find_title_prefix and tz_list_prefix (for the
 * title pointer list) with the prefix "", give these entries. */

/* Finds the entry with the namespace ns and the exact path, with a binary
 * search in the path pointer list. The order is the order of the
 * specification: the bytes of "<namespace><path>", compared as unsigned
 * bytes. On success, *index is the index of the entry. TZ_ERR_NOT_FOUND
 * when no entry has this namespace and path. It also gives the errors of
 * tz_entry for an entry that the search reads. */
tz_error tz_find_path(const tz_archive *archive, char ns, const char *path,
                      uint32_t *index);

/* Finds the first entry, in the order of the title pointer list, whose
 * namespace is ns and whose title starts with the exact bytes of prefix.
 * It is not a search: no case folding, and no other change of the bytes.
 * The title pointer list is ordered by "<namespace><title>"; the reader
 * does a binary search in it. On success, *index is the index of the entry
 * in the path pointer list. TZ_ERR_NOT_FOUND: no title starts with the
 * prefix. TZ_ERR_NO_TITLE_LIST: the title pointer list (titlePtrPos, 4
 * bytes for each entry) is not in the archive; the archives of major
 * version 6, minor version 3 or more, can have no title pointer list. A
 * list that starts in the archive and ends after it gives this error too.
 * TZ_ERR_FORMAT: a title pointer to an index that is entryCount or more.
 * It also gives the errors of tz_entry. */
tz_error tz_find_title_prefix(const tz_archive *archive, char ns,
                              const char *prefix, uint32_t *index);

/* The item at the position (0 to tz_entry_count() - 1) of the title
 * pointer list: *index is the index of an entry in the path pointer list.
 * TZ_ERR_NO_TITLE_LIST: the title pointer list is not in the archive (as
 * for tz_find_title_prefix). TZ_ERR_RANGE: the position is
 * tz_entry_count() or more. TZ_ERR_FORMAT: the item is entryCount or
 * more. */
tz_error tz_title_index(const tz_archive *archive, uint32_t position,
                        uint32_t *index);

/* The titlePtrPos of an archive with no title pointer list. The
 * specification gives no value for this; the files of version 6.3 of the
 * test suite (noTitleListingV0) have this value. */
#define TZ_NO_TITLE_LIST_POS UINT64_C(0xffffffffffffffff)

/* The state of the title pointer list (titlePtrPos, 4 bytes for each
 * entry). TZ_OK: the whole list is in the archive. TZ_ERR_NO_TITLE_LIST:
 * titlePtrPos is TZ_NO_TITLE_LIST_POS, and the archive has no list.
 * TZ_ERR_RANGE: a different titlePtrPos, and the list is not in the
 * archive, or starts in it and ends after it; this is a defect of the
 * archive. tz_find_title_prefix and tz_title_index give
 * TZ_ERR_NO_TITLE_LIST in both cases, and read no item of the list. */
tz_error tz_title_list(const tz_archive *archive);

/* The listings of titles (the page "Search indexes",
 * https://wiki.openzim.org/wiki/Search_indexes). A listing is the content
 * of an entry in the namespace X: an array of 4-byte little-endian entry
 * numbers (indexes in the path pointer list), in a cluster with no
 * compression.
 *   - the title pointer list (titlePtrPos) and X/listing/titleOrdered/v0:
 *     each entry of the archive, of each namespace, in the order of
 *     "<namespace><title>". The two have the same content.
 *     tz_find_title_prefix reads the title pointer list.
 *   - X/listing/titleOrdered/v1: only the "article entries" (they can be
 *     redirects), all in the namespace C, in the order of "<title>". The
 *     archive creator chooses which entries are articles. The archives of
 *     major version 6, minor version 3 (for example
 *     wikipedia_en_100_full_2026-11.zim), can have this listing and no
 *     title pointer list. tz_find_article_prefix reads it. */

/* The path of the listing of articles, in the namespace X. */
#define TZ_ARTICLE_LIST_PATH "listing/titleOrdered/v1"

/* Finds the first item of X/listing/titleOrdered/v1 whose title starts with
 * the exact bytes of prefix, as tz_find_title_prefix does in the title
 * pointer list: no case folding, and no other change of the bytes. Each
 * item is in the namespace C, so the call has no namespace. The reader
 * does a binary search in the listing. It keeps no copy of the listing: it
 * reads one item of 4 bytes for each step. On success, *index is the index
 * of the entry in the path pointer list.
 * TZ_ERR_NOT_FOUND: no item has a title that starts with the prefix.
 * TZ_ERR_NO_ARTICLE_LIST: the archive has no entry with the namespace X and
 * the path TZ_ARTICLE_LIST_PATH.
 * TZ_ERR_FORMAT: the listing is not usable: the entry is not a content
 * entry, its cluster has a compression, its blob is not in the cluster, its
 * size is not a multiple of 4, an item that the search reads is entryCount
 * or more, or the entry of the result is not in the namespace C.
 * It also gives the errors of tz_find_path and tz_entry. */
tz_error tz_find_article_prefix(const tz_archive *archive, const char *prefix,
                                uint32_t *index);

/* The list handle: one list of titles, which the reader finds
 * one time. A reader that shows the titles while the user types uses it:
 * tz_list_prefix gives the range of the items whose title starts with a
 * prefix, and tz_list_item gives each item of the range. The handle keeps
 * the position and the number of items of the list, and no copy of the
 * list. The handle uses the archive: after tz_close, tz_list_close is
 * permitted, and each other use of the handle is not. */
typedef struct tz_list tz_list;

/* The kinds of lists (see "The listings of titles" above). */
typedef enum tz_list_kind {
    TZ_LIST_TITLES = 0,  /* the title pointer list: each entry, in the
                          * order of "<namespace><title>" */
    TZ_LIST_ARTICLES = 1 /* X/listing/titleOrdered/v1: the articles, all in
                          * the namespace C, in the order of "<title>" */
} tz_list_kind;

/* Opens a handle on the list of the kind. It finds the list, and checks it
 * as tz_find_title_prefix (TZ_LIST_TITLES) or tz_find_article_prefix
 * (TZ_LIST_ARTICLES) does, with the same error codes:
 * TZ_ERR_NO_TITLE_LIST, TZ_ERR_NO_ARTICLE_LIST, TZ_ERR_FORMAT for a listing
 * of articles that is not usable, and the errors of tz_find_path. It reads
 * no item of the list. On TZ_OK, *list is the new handle; free it with
 * tz_list_close. On a failure, *list is NULL. TZ_ERR_ARG: a NULL archive or
 * list, or a kind that is not a tz_list_kind. */
tz_error tz_list_open(const tz_archive *archive, tz_list_kind kind,
                      tz_list **list);

/* The number of items of the list: entryCount for the title pointer list,
 * the size of the listing / 4 for the listing of articles. 0 for a NULL
 * list. */
uint64_t tz_list_count(const tz_list *list);

/* The item at the position (0 to tz_list_count() - 1) of the list: *index
 * is the index of an entry in the path pointer list. The call reads the 4
 * bytes of the item, and no other byte of the archive.
 * TZ_ERR_RANGE: the position is tz_list_count() or more.
 * TZ_ERR_FORMAT: the item is entryCount or more. */
tz_error tz_list_item(const tz_list *list, uint64_t position,
                      uint32_t *index);

/* The range of the items whose namespace is ns and whose title starts with
 * the exact bytes of prefix, as tz_find_title_prefix compares them: no case
 * folding, and no other change of the bytes. On TZ_OK, *first is the
 * position of the first item, and *end is the position after the last
 * item (*end > *first); the first item is the item that
 * tz_find_title_prefix or tz_find_article_prefix gives. Two binary searches
 * in the list: each step reads one item and one entry, and more when the
 * entry is deprecated. A deprecated entry can be between the first and the
 * last item of the range: tz_entry gives its kind.
 * TZ_ERR_NOT_FOUND: no item. TZ_ERR_ARG: a NULL argument, or, for the
 * listing of articles, an ns that is not 'C'. TZ_ERR_FORMAT: an item that
 * the search reads is entryCount or more, or, for the listing of articles,
 * the first item is not in the namespace C. It also gives the errors of
 * tz_entry. On a failure, *first and *end are 0. */
tz_error tz_list_prefix(const tz_list *list, char ns, const char *prefix,
                        uint64_t *first, uint64_t *end);

/* Closes the handle and frees its memory. A NULL list does nothing. The
 * result is always TZ_OK. */
tz_error tz_list_close(tz_list *list);

/* The checksum of the archive (the specification, "Header": checksumPos
 * points to the MD5 of the archive without the checksum itself). *stored
 * is the 16 bytes at checksumPos; *computed is the MD5 of the bytes of the
 * archive from 0 to checksumPos. The archive is correct when the two are
 * equal. The call reads all the bytes before checksumPos.
 * TZ_ERR_FORMAT: checksumPos is in the header, or checksumPos + 16 is
 * after the end of the archive. */
tz_error tz_checksum(const tz_archive *archive, uint8_t stored[16],
                     uint8_t computed[16]);

/* The content of a content entry: one blob of one cluster (the
 * specification, "Clusters"). The reader reads clusters with no
 * compression (0 and 1), XZ (4), and Zstandard (5), with 4-byte offsets
 * and, in archives of major version 6, extended clusters with 8-byte
 * offsets. It decompresses the cluster from its start to the end of the
 * blob for each call: it keeps no cache of clusters. To read many blobs of
 * a cluster, use the cluster reader (tz_cluster_open) below: it reads the
 * cluster one time.
 * The end of a compressed stream can have a checksum of its data. After the
 * last blob of the cluster, the reader reads the stream to its end, and a
 * checksum that is different gives TZ_ERR_FORMAT. For a blob that is not
 * the last one, the reader stops before the checksum: a changed byte in the
 * blob can then give wrong content with TZ_OK (tz_checksum finds it).
 *
 * Errors of tz_content and tz_content_alloc:
 *   TZ_ERR_NOT_CONTENT: the entry is a redirect or a deprecated entry.
 *   TZ_ERR_UNSUPPORTED: the cluster has the compression 2 (zlib) or 3
 *     (bzip2), which the specification removed, or a compression that the
 *     build has no decoder for (a build with no libzstd and no liblzma).
 *   TZ_ERR_FORMAT: a different compression value, an extended cluster in
 *     an archive of major version 5, bad compressed data, a first blob
 *     offset that is 0 or not a multiple of the offset size, a blob number
 *     that is not in the cluster, blob offsets that are not in order (the
 *     reader checks each offset of the cluster), an offset after the end of
 *     a cluster with no compression, or a blob that ends after the end of
 *     the data of the cluster. The end of a cluster is
 *     the first of these that is after its start: the next cluster in the
 *     cluster pointer list, checksumPos, and the end of the archive.
 *   It also gives the errors of tz_entry, and TZ_ERR_RANGE for a cluster
 *   pointer that is out of the archive. */

/* Reads the content of the entry index (in the path pointer list) into
 * buf, which has buf_size bytes. On TZ_OK, *size is the size of the
 * content. TZ_ERR_BUFFER: the content is longer than buf_size; *size is
 * the size of the content, and buf is not changed. buf can be NULL when
 * buf_size is 0: then the call gives the size of the content. For the other
 * errors, *size is 0. */
tz_error tz_content(const tz_archive *archive, uint32_t index, void *buf,
                    size_t buf_size, uint64_t *size);

/* Reads the content of the entry index into a new buffer. On TZ_OK, *data
 * is the buffer and *size is the size of the content; free the buffer with
 * tz_content_free. A content of 0 bytes gives a buffer too. On a failure,
 * *data is NULL and *size is 0. TZ_ERR_NOMEM also when the content is
 * longer than SIZE_MAX. */
tz_error tz_content_alloc(const tz_archive *archive, uint32_t index,
                          void **data, size_t *size);

/* Frees a buffer of tz_content_alloc. NULL does nothing. */
void tz_content_free(void *data);

/* The cluster reader: the blobs of one cluster in one pass, in order (the
 * specification, "Clusters": the blob offsets, then the blobs). The reader
 * keeps one decoder and buffers of a fixed size: no buffer for the whole
 * cluster, and no buffer whose size comes from a blob offset. It keeps at
 * most 8193 blob offsets at a time; in a compressed cluster with more than
 * 8192 blobs, it decompresses the cluster again from its start for each
 * next 8192 blobs. The reader uses the archive: after tz_close,
 * tz_cluster_close is permitted, and each other use of the reader is not. */
typedef struct tz_cluster_reader tz_cluster_reader;

/* One part of a blob, which tz_cluster_next gives. */
typedef struct tz_blob_part {
    uint64_t blob;      /* the number of the blob in the cluster */
    uint64_t blob_size; /* the size of the whole blob */
    uint64_t offset;    /* the position of the part in the blob */
    size_t length;      /* the number of bytes of the part in the buffer */
    int end;            /* 1: the cluster has no more blobs, and the other
                         * fields are 0 */
} tz_blob_part;

/* Opens a reader on the cluster number cluster (0 to clusterCount - 1).
 * It reads each blob offset of the cluster, and checks them as tz_content
 * does. On TZ_OK, *reader is the new reader; free it with
 * tz_cluster_close. On a failure, *reader is NULL.
 * TZ_ERR_RANGE: cluster is clusterCount or more, or the cluster pointer is
 * out of the archive. It also gives the errors of tz_content for a defect
 * of the cluster or of its offsets. */
tz_error tz_cluster_open(const tz_archive *archive, uint32_t cluster,
                         tz_cluster_reader **reader);

/* Reads the next part of the blobs into buf (buf_size bytes, 1 or more),
 * and fills *part. The parts come in order: blob 0 from its start to its
 * end, then blob 1, and so on. A part with offset 0 is the start of a new
 * blob. A blob of n bytes gives n / buf_size parts, rounded up; a blob of
 * 0 bytes gives one part of length 0. After the last blob, part->end is 1
 * (also for each later call).
 * TZ_ERR_ARG: reader, buf, or part is NULL, or buf_size is 0. It also
 * gives the errors of tz_content for the data of a blob, for example
 * TZ_ERR_FORMAT for a blob that ends after the data of a compressed
 * cluster. The call that gives the last part of the last blob also reads
 * the checksum at the end of a compressed stream. After an error, each
 * later call gives the same error. */
tz_error tz_cluster_next(tz_cluster_reader *reader, void *buf,
                         size_t buf_size, tz_blob_part *part);

/* Closes the reader and frees its memory. A NULL reader does nothing. The
 * result is always TZ_OK. */
tz_error tz_cluster_close(tz_cluster_reader *reader);

/* A short English text for an error code. */
const char *tz_strerror(tz_error error);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif
