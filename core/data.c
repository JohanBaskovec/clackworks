#include "data.h"

#include <string.h>

const char *clack_data_get(const char *path)
{
    for (unsigned i = 0; i < clack_data_file_count; i++)
        if (strcmp(clack_data_files[i].path, path) == 0)
            return clack_data_files[i].text;
    return NULL;
}
