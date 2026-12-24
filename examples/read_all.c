#include <inttypes.h>
#include <stdio.h>
#include "tinyzim.h"

static tz_error read_cluster(const tz_archive *archive, uint32_t cluster,
                             uint64_t *contents, uint64_t *bytes)
{
    static unsigned char buffer[65536];
    tz_cluster_reader *reader;
    tz_blob_part part;
    tz_error error = tz_cluster_open(archive, cluster, &reader);

    if (error != TZ_OK)
        return error;
    for (;;) {
        error = tz_cluster_next(reader, buffer, sizeof buffer, &part);
        if (error != TZ_OK || part.end)
            break;
        if (part.offset == 0)
            ++*contents;
        *bytes += part.length;
    }
    tz_cluster_close(reader);
    return error;
}

int main(int argc, char **argv)
{
    tz_archive *archive;
    uint64_t contents = 0, bytes = 0;
    uint32_t cluster, count;
    tz_error error;

    if (argc != 2) {
        fprintf(stderr, "usage: read_all <file>\n");
        return 64;
    }
    error = tz_open(argv[1], &archive);
    if (error == TZ_OK) {
        count = tz_header(archive)->cluster_count;
        for (cluster = 0; error == TZ_OK && cluster < count; cluster++)
            error = read_cluster(archive, cluster, &contents, &bytes);
        tz_close(archive);
    }
    if (error != TZ_OK) {
        fprintf(stderr, "read_all: %s: %s\n", argv[1], tz_strerror(error));
        return 2;
    }
    printf("%" PRIu64 " contents, %" PRIu64 " bytes\n", contents, bytes);
    if (fflush(stdout) != 0 || ferror(stdout)) {
        perror("read_all: stdout");
        return 2;
    }
    return 0;
}
