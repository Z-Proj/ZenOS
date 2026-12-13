#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "vault_core.h"

#define TAR_MAX (768u * 1024u * 1024u)

static void seterr(char *err, size_t cap, const char *msg)
{
    if (err && cap)
        snprintf(err, cap, "%s", msg);
}

static int add_entry(varch_t *a, const char *name, uint64_t size, uint64_t csize, uint64_t off,
                     int is_dir, int index)
{
    ventry_t *e;
    if (a->n == a->cap)
    {
        int nc = a->cap ? a->cap * 2 : 256;
        ventry_t *ne = (ventry_t *)realloc(a->e, (size_t)nc * sizeof(ventry_t));
        if (!ne)
            return -1;
        a->e = ne;
        a->cap = nc;
    }
    e = &a->e[a->n++];
    e->name = strdup(name);
    e->size = size;
    e->csize = csize;
    e->off = off;
    e->is_dir = is_dir;
    e->index = index;
    return e->name ? 0 : -1;
}

static uint64_t tar_num(const uint8_t *p, int len)
{
    uint64_t v = 0;
    int i;
    if (p[0] & 0x80)
    {
        v = p[0] & 0x7F;
        for (i = 1; i < len; i++)
            v = (v << 8) | p[i];
        return v;
    }
    for (i = 0; i < len && (p[i] == ' ' || p[i] == 0); i++)
        ;
    for (; i < len && p[i] >= '0' && p[i] <= '7'; i++)
        v = (v << 3) | (uint64_t)(p[i] - '0');
    return v;
}

static int tar_valid(const uint8_t *h)
{
    uint32_t sum = 0, want;
    int i;
    for (i = 0; i < 512; i++)
        sum += (i >= 148 && i < 156) ? ' ' : h[i];
    want = (uint32_t)tar_num(h + 148, 8);
    return sum == want;
}

static int parse_tar(varch_t *a, char *err, size_t cap)
{
    size_t pos = 0;
    char longname[1024];
    int have_long = 0;
    if (a->tar_len < 512 || !tar_valid(a->tar))
    {
        seterr(err, cap, "Not a valid tar archive");
        return -1;
    }
    while (pos + 512 <= a->tar_len)
    {
        const uint8_t *h = a->tar + pos;
        uint64_t size;
        char type;
        char name[1100];
        int zero = 1, i;
        for (i = 0; i < 512; i++)
            if (h[i])
            {
                zero = 0;
                break;
            }
        if (zero)
            break;
        size = tar_num(h + 124, 12);
        type = (char)h[156];
        if (size > a->tar_len - pos - 512)
            size = a->tar_len - pos - 512;
        if (type == 'L')
        {
            size_t n = size < sizeof(longname) - 1 ? (size_t)size : sizeof(longname) - 1;
            memcpy(longname, h + 512, n);
            longname[n] = 0;
            have_long = 1;
        }
        else if (type == 'x')
        {
            const char *p = (const char *)(h + 512), *end = p + size;
            while (p < end)
            {
                char *sp;
                long rec = strtol(p, &sp, 10);
                if (rec <= 0 || p + rec > end)
                    break;
                if (sp && p + rec > sp + 6 && *sp == ' ' && !strncmp(sp + 1, "path=", 5))
                {
                    size_t n = (size_t)(p + rec - (sp + 6)) - 1;
                    if (n > sizeof(longname) - 1)
                        n = sizeof(longname) - 1;
                    memcpy(longname, sp + 6, n);
                    longname[n] = 0;
                    have_long = 1;
                }
                p += rec;
            }
        }
        else if (type == '0' || type == 0 || type == '5' || type == '7')
        {
            if (have_long)
            {
                snprintf(name, sizeof(name), "%s", longname);
                have_long = 0;
            }
            else
            {
                char base[101], prefix[156];
                memcpy(base, h, 100);
                base[100] = 0;
                memcpy(prefix, h + 345, 155);
                prefix[155] = 0;
                if (!memcmp(h + 257, "ustar", 5) && prefix[0])
                    snprintf(name, sizeof(name), "%s/%s", prefix, base);
                else
                    snprintf(name, sizeof(name), "%s", base);
            }
            if (add_entry(a, name, size, size, pos + 512, type == '5', 0) != 0)
            {
                seterr(err, cap, "Out of memory");
                return -1;
            }
        }
        pos += 512 + ((size + 511) & ~(uint64_t)511);
    }
    return 0;
}

static uint8_t *read_all(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    long n;
    uint8_t *buf;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || (unsigned long)n > TAR_MAX)
    {
        fclose(f);
        return NULL;
    }
    buf = (uint8_t *)malloc((size_t)n + 1);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n)
    {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *len = (size_t)n;
    return buf;
}

static int gunzip(varch_t *a, uint8_t *src, size_t len, char *err, size_t cap)
{
    size_t pos = 10, out_len = 0;
    uint8_t flg;
    uint32_t isize;
    void *out;
    if (len < 18 || src[2] != 8)
    {
        seterr(err, cap, "Bad gzip header");
        return -1;
    }
    flg = src[3];
    isize = (uint32_t)src[len - 4] | ((uint32_t)src[len - 3] << 8) |
            ((uint32_t)src[len - 2] << 16) | ((uint32_t)src[len - 1] << 24);
    if (isize > TAR_MAX)
    {
        seterr(err, cap, "Archive too large to open in memory");
        return -1;
    }
    if (flg & 4)
        pos += 2 + (size_t)(src[pos] | (src[pos + 1] << 8));
    if (flg & 8)
        while (pos < len && src[pos++])
            ;
    if (flg & 16)
        while (pos < len && src[pos++])
            ;
    if (flg & 2)
        pos += 2;
    if (pos + 8 >= len)
    {
        seterr(err, cap, "Bad gzip header");
        return -1;
    }
    out = tinfl_decompress_mem_to_heap(src + pos, len - pos - 8, &out_len, 0);
    if (!out)
    {
        seterr(err, cap, "Decompression failed");
        return -1;
    }
    a->tar = (uint8_t *)out;
    a->tar_len = out_len;
    a->gz = 1;
    return 0;
}

int va_open(varch_t *a, const char *path, char *err, size_t errcap)
{
    uint8_t magic[4] = {0};
    FILE *f;
    memset(a, 0, sizeof(*a));
    snprintf(a->path, sizeof(a->path), "%s", path);
    f = fopen(path, "rb");
    if (!f)
    {
        seterr(err, errcap, "Cannot open file");
        return -1;
    }
    if (fread(magic, 1, 4, f) < 2)
        magic[0] = 0;
    fclose(f);

    if (magic[0] == 'P' && magic[1] == 'K')
    {
        int i, n;
        if (!mz_zip_reader_init_file(&a->zip, path, 0))
        {
            seterr(err, errcap, "Not a valid zip file");
            return -1;
        }
        a->kind = VA_ZIP;
        n = (int)mz_zip_reader_get_num_files(&a->zip);
        for (i = 0; i < n; i++)
        {
            mz_zip_archive_file_stat st;
            if (!mz_zip_reader_file_stat(&a->zip, (mz_uint)i, &st))
                continue;
            add_entry(a, st.m_filename, st.m_uncomp_size, st.m_comp_size, 0,
                      mz_zip_reader_is_file_a_directory(&a->zip, (mz_uint)i), i);
        }
        return 0;
    }

    {
        size_t len = 0;
        uint8_t *raw = read_all(path, &len);
        if (!raw)
        {
            seterr(err, errcap, "Cannot read file (too large or out of memory)");
            return -1;
        }
        if (magic[0] == 0x1f && magic[1] == 0x8b)
        {
            int rc = gunzip(a, raw, len, err, errcap);
            free(raw);
            if (rc != 0)
                return -1;
        }
        else
        {
            a->tar = raw;
            a->tar_len = len;
        }
        a->kind = VA_TAR;
        if (parse_tar(a, err, errcap) != 0)
        {
            va_close(a);
            return -1;
        }
    }
    return 0;
}

void va_close(varch_t *a)
{
    int i;
    for (i = 0; i < a->n; i++)
        free(a->e[i].name);
    free(a->e);
    if (a->kind == VA_ZIP)
        mz_zip_reader_end(&a->zip);
    free(a->tar);
    memset(a, 0, sizeof(*a));
}

static int mkdir_p(const char *path)
{
    char tmp[1024];
    size_t i, n = strlen(path);
    if (n >= sizeof(tmp))
        return -1;
    memcpy(tmp, path, n + 1);
    for (i = 1; i < n; i++)
    {
        if (tmp[i] == '/')
        {
            tmp[i] = 0;
            mkdir(tmp, 0777);
            tmp[i] = '/';
        }
    }
    if (mkdir(tmp, 0777) != 0 && errno != EEXIST)
    {
        struct stat st;
        if (stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode))
            return -1;
    }
    return 0;
}

static int safe_path(char *out, size_t cap, const char *dest, const char *name)
{
    char rel[1100];
    char *tok, *save = NULL, *p;
    size_t used;
    snprintf(rel, sizeof(rel), "%s", name);
    for (p = rel; *p; p++)
        if (*p == '\\')
            *p = '/';
    snprintf(out, cap, "%s", dest);
    used = strlen(out);
    while (used > 1 && out[used - 1] == '/')
        out[--used] = 0;
    for (tok = strtok_r(rel, "/", &save); tok; tok = strtok_r(NULL, "/", &save))
    {
        if (!strcmp(tok, ".") || !*tok)
            continue;
        if (!strcmp(tok, ".."))
            return -1;
        if (used + strlen(tok) + 2 >= cap)
            return -1;
        out[used++] = '/';
        strcpy(out + used, tok);
        used += strlen(tok);
    }
    return 0;
}

static int parent_dir(const char *path)
{
    char tmp[1100];
    char *slash;
    snprintf(tmp, sizeof(tmp), "%s", path);
    slash = strrchr(tmp, '/');
    if (!slash || slash == tmp)
        return 0;
    *slash = 0;
    return mkdir_p(tmp);
}

int va_extract(varch_t *a, int idx, const char *dest, char *err, size_t errcap)
{
    ventry_t *e = &a->e[idx];
    char path[1100];
    if (safe_path(path, sizeof(path), dest, e->name) != 0)
    {
        seterr(err, errcap, "Unsafe path in archive, skipped");
        return -1;
    }
    if (e->is_dir)
    {
        if (mkdir_p(path) != 0)
        {
            seterr(err, errcap, "Cannot create directory");
            return -1;
        }
        return 0;
    }
    if (parent_dir(path) != 0)
    {
        seterr(err, errcap, "Cannot create directory");
        return -1;
    }
    if (a->kind == VA_ZIP)
    {
        if (!mz_zip_reader_extract_to_file(&a->zip, (mz_uint)e->index, path, 0))
        {
            seterr(err, errcap, "Extraction failed (unsupported or corrupt entry)");
            return -1;
        }
        return 0;
    }
    {
        FILE *f = fopen(path, "wb");
        size_t put;
        if (!f)
        {
            seterr(err, errcap, "Cannot create file");
            return -1;
        }
        put = e->size ? fwrite(a->tar + e->off, 1, (size_t)e->size, f) : 0;
        fclose(f);
        if (put != (size_t)e->size)
        {
            seterr(err, errcap, "Write failed (disk full?)");
            return -1;
        }
    }
    return 0;
}

static int vl_push(vlist_t *l, const char *real, const char *name)
{
    if (l->n == l->cap)
    {
        int nc = l->cap ? l->cap * 2 : 128;
        char **nr = (char **)realloc(l->real, (size_t)nc * sizeof(char *));
        char **nn;
        if (!nr)
            return -1;
        l->real = nr;
        nn = (char **)realloc(l->name, (size_t)nc * sizeof(char *));
        if (!nn)
            return -1;
        l->name = nn;
        l->cap = nc;
    }
    l->real[l->n] = strdup(real);
    l->name[l->n] = strdup(name);
    l->n++;
    return 0;
}

static int walk(vlist_t *l, const char *real, const char *rel, int depth)
{
    DIR *d = opendir(real);
    struct dirent *de;
    if (!d || depth > 32)
    {
        if (d)
            closedir(d);
        return 0;
    }
    while ((de = readdir(d)) != NULL)
    {
        char r[1100], n[1100];
        struct stat st;
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
            continue;
        snprintf(r, sizeof(r), "%s/%s", real, de->d_name);
        snprintf(n, sizeof(n), "%s%s%s", rel, rel[0] ? "/" : "", de->d_name);
        if (stat(r, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            walk(l, r, n, depth + 1);
        else if (S_ISREG(st.st_mode))
            vl_push(l, r, n);
    }
    closedir(d);
    return 0;
}

int vl_collect(vlist_t *l, const char *dir)
{
    const char *base = strrchr(dir, '/');
    char root[512];
    size_t n = strlen(dir);
    memset(l, 0, sizeof(*l));
    snprintf(root, sizeof(root), "%s", dir);
    while (n > 1 && root[n - 1] == '/')
        root[--n] = 0;
    base = strrchr(root, '/');
    base = base && base[1] ? base + 1 : "";
    return walk(l, root, base, 0);
}

void vl_free(vlist_t *l)
{
    int i;
    for (i = 0; i < l->n; i++)
    {
        free(l->real[i]);
        free(l->name[i]);
    }
    free(l->real);
    free(l->name);
    memset(l, 0, sizeof(*l));
}

int vz_begin(mz_zip_archive *z, const char *out)
{
    memset(z, 0, sizeof(*z));
    return mz_zip_writer_init_file(z, out, 0) ? 0 : -1;
}

int vz_add(mz_zip_archive *z, const char *real, const char *name)
{
    return mz_zip_writer_add_file(z, name, real, NULL, 0, MZ_DEFAULT_LEVEL) ? 0 : -1;
}

int vz_end(mz_zip_archive *z)
{
    int ok = mz_zip_writer_finalize_archive(z);
    mz_zip_writer_end(z);
    return ok ? 0 : -1;
}

void vf_size(uint64_t v, char *out, size_t cap)
{
    if (v < 1024)
        snprintf(out, cap, "%u B", (unsigned)v);
    else if (v < 1024u * 1024u)
        snprintf(out, cap, "%.1f KB", (double)v / 1024.0);
    else if (v < 1024ull * 1024ull * 1024ull)
        snprintf(out, cap, "%.1f MB", (double)v / (1024.0 * 1024.0));
    else
        snprintf(out, cap, "%.2f GB", (double)v / (1024.0 * 1024.0 * 1024.0));
}
