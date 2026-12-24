#include <stdio.h>
#include "tinyzim.h"

#define MAX_RESULTS 10

static tz_error print_entry(const tz_archive *archive, uint32_t index)
{
    tz_entry_info entry;
    tz_error error = tz_entry(archive, index, &entry);

    if (error != TZ_OK)
        return error;
    printf("%s\t%s\n", entry.path, entry.title);
    tz_entry_free(&entry);
    return TZ_OK;
}

static tz_error print_matches(const tz_archive *archive, const char *start)
{
    tz_list *list;
    uint64_t position, end;
    uint32_t index;
    tz_error error = tz_list_open(archive, TZ_LIST_ARTICLES, &list);

    if (error != TZ_OK)
        return error;
    error = tz_list_prefix(list, 'C', start, &position, &end);
    if (error == TZ_OK && end - position > MAX_RESULTS)
        end = position + MAX_RESULTS;
    while (error == TZ_OK && position < end) {
        error = tz_list_item(list, position++, &index);
        if (error == TZ_OK)
            error = print_entry(archive, index);
    }
    tz_list_close(list);
    return error;
}

int main(int argc, char **argv)
{
    tz_archive *archive;
    tz_error error;

    if (argc != 3) {
        fprintf(stderr, "usage: find_title <file> <start of a title>\n");
        return 64;
    }
    error = tz_open(argv[1], &archive);
    if (error == TZ_OK) {
        error = print_matches(archive, argv[2]);
        tz_close(archive);
    }
    if (error == TZ_ERR_NOT_FOUND) {
        fprintf(stderr, "find_title: no title starts with \"%s\"\n", argv[2]);
        return 1;
    }
    if (error != TZ_OK) {
        fprintf(stderr, "find_title: %s: %s\n", argv[1], tz_strerror(error));
        return 2;
    }
    if (fflush(stdout) != 0 || ferror(stdout)) {
        perror("find_title: stdout");
        return 2;
    }
    return 0;
}
