#include <stdio.h>
#include "tinyzim.h"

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

static tz_error print_articles(const tz_archive *archive)
{
    tz_list *list;
    uint64_t position;
    uint32_t index;
    tz_error error = tz_list_open(archive, TZ_LIST_ARTICLES, &list);

    if (error != TZ_OK)
        return error;
    for (position = 0; position < tz_list_count(list); position++) {
        error = tz_list_item(list, position, &index);
        if (error == TZ_OK)
            error = print_entry(archive, index);
        if (error != TZ_OK)
            break;
    }
    tz_list_close(list);
    return error;
}

int main(int argc, char **argv)
{
    tz_archive *archive;
    tz_error error;

    if (argc != 2) {
        fprintf(stderr, "usage: list_articles <file>\n");
        return 64;
    }
    error = tz_open(argv[1], &archive);
    if (error == TZ_OK) {
        error = print_articles(archive);
        tz_close(archive);
    }
    if (error != TZ_OK) {
        fprintf(stderr, "list_articles: %s: %s\n", argv[1], tz_strerror(error));
        return 2;
    }
    if (fflush(stdout) != 0 || ferror(stdout)) {
        perror("list_articles: stdout");
        return 2;
    }
    return 0;
}
