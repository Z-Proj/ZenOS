#pragma once

#include <stdint.h>
#include <stddef.h>
#include "miniz/miniz.h"

enum { VA_NONE, VA_ZIP, VA_TAR };

typedef struct
{
    char *name;
    uint64_t size;
    uint64_t csize;
    uint64_t off;
    int is_dir;
    int index;
} ventry_t;

typedef struct
{
    int kind;
    int gz;
    char path[512];
    ventry_t *e;
    int n;
    int cap;
    mz_zip_archive zip;
    uint8_t *tar;
    size_t tar_len;
} varch_t;

typedef struct
{
    char **real;
    char **name;
    int n;
    int cap;
} vlist_t;

int va_open(varch_t *a, const char *path, char *err, size_t errcap);
void va_close(varch_t *a);
int va_extract(varch_t *a, int idx, const char *dest, char *err, size_t errcap);
int vl_collect(vlist_t *l, const char *dir);
void vl_free(vlist_t *l);
int vz_begin(mz_zip_archive *z, const char *out);
int vz_add(mz_zip_archive *z, const char *real, const char *name);
int vz_end(mz_zip_archive *z);
void vf_size(uint64_t v, char *out, size_t cap);
