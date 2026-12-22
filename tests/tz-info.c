/* tz-info: prints the header of an archive in the format of the first 13
 * lines of "zimref.py info", and then one line "mime <index> <type>" for
 * each MIME type. It uses only the public header.
 *
 * Exit codes: 0 when tz_open succeeds; 1 for a bad command line; 2 when
 * tz_open fails, with one line on stderr. */
#include <inttypes.h>
#include <stdio.h>

#include "tinyzim.h"

int main(int argc, char **argv)
{
    const tz_header_fields *h;
    tz_archive *archive;
    tz_error err;
    uint32_t i;
    int k;

    if (argc != 2) {
        fprintf(stderr, "usage: tz-info <file>\n");
        return 1;
    }
    err = tz_open(argv[1], &archive);
    if (err != TZ_OK) {
        fprintf(stderr, "tz-info: %s: %s\n", argv[1], tz_strerror(err));
        return 2;
    }
    h = tz_header(archive);
    printf("magicNumber %" PRIu32 "\n", h->magic_number);
    printf("majorVersion %u\n", (unsigned)h->major_version);
    printf("minorVersion %u\n", (unsigned)h->minor_version);
    printf("uuid ");
    for (k = 0; k < 16; k++)
        printf("%02x", (unsigned)h->uuid[k]);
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
    for (i = 0; i < tz_mime_count(archive); i++) {
        const char *mime;

        if (tz_mime(archive, i, &mime) != TZ_OK) {
            fprintf(stderr, "tz-info: %s: tz_mime %" PRIu32 " failed\n",
                    argv[1], i);
            tz_close(archive);
            return 2;
        }
        printf("mime %" PRIu32 " %s\n", i, mime);
    }
    tz_close(archive);
    return 0;
}
