#ifndef PERM_H
#define PERM_H

#include <stdint.h>
#include <stddef.h>
#include "../../kernel/sched.h"

#define PERM_R 4
#define PERM_W 2
#define PERM_X 1

cred_t *perm_cred(void);
int perm_is_root(void);
int perm_in_group(uint32_t gid);
int perm_access(const char *path, int mask, int follow);
int perm_create(const char *path, int follow);
int perm_remove(const char *path);
int perm_owner(const char *path, int follow);
int perm_open(const char *path, int flags);
int perm_chmod(const char *path, uint32_t *mode);
int perm_chown(const char *path, uint32_t uid, uint32_t gid);
void perm_chown_done(const char *path);
void perm_exec_prepare(const char *path);
void perm_exec_commit(cred_t *c);
int perm_setresuid(uint32_t r, uint32_t e, uint32_t s);
int perm_setresgid(uint32_t r, uint32_t e, uint32_t s);
int perm_setgroups(size_t n, const uint32_t *list);
int perm_getgroups(size_t n, uint32_t *list);
int perm_real_access(const char *path, int mask);
int perm_signal(uint64_t pid);
int perm_can_power(void);
int perm_ipc(uint32_t owner);
uint32_t perm_euid(void);

#endif
