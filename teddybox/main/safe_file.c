#include "safe_file.h"
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

bool safe_file_replace(const char *tmp, const char *path)
{
    FILE *in = fopen(tmp, "rb");
    FILE *out = in ? fopen(path, "wb") : NULL;
    bool ok = out != NULL;
    char buf[256];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof(buf), in)) > 0)
    {
        ok = fwrite(buf, 1, n, out) == n;
    }
    ok = ok && !ferror(in);
    if (out)
    {
        ok = fclose(out) == 0 && ok;
    }
    if (in)
    {
        fclose(in);
    }
    if (ok)
    {
        unlink(tmp);
    }
    /* else tmp stays: it is complete, the next start tries again */
    return ok;
}

bool safe_file_recover(const char *tmp, const char *path)
{
    struct stat st;
    if (stat(tmp, &st) != 0)
    {
        return false;
    }
    if (st.st_size == 0)
    {
        unlink(tmp);
        return false;
    }
    return safe_file_replace(tmp, path);
}
