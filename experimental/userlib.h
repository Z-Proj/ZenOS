#pragma once

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define ZEN_FIONREAD 0x541B
#define KEY_ARROW_UP 0x01
#define KEY_ARROW_DOWN 0x02
#define KEY_ARROW_LEFT 0x03
#define KEY_ARROW_RIGHT 0x04
#define ZEN_POWER_BATTERY 0x1u
#define ZEN_POWER_AC 0x2u
#define ZEN_POWER_CHARGING 0x4u
#define ZEN_POWER_NET 0x8u

typedef struct { int fd; } socket_file_t;
typedef struct { void *addr; uint64_t size; } shm_info_t;
typedef struct { uint64_t addr, width, height; uint8_t bpp; uint32_t pitch; } fb_info_t;
typedef struct { uint64_t pid; char name[64]; } task_info_t;
typedef struct { uint32_t flags; int32_t percent; uint32_t reserved[2]; } zen_powerinfo_t;

int socket_create(const char *name);
int socket_open(const char *name, socket_file_t **file);
ssize_t socket_read(socket_file_t *file, void *buf, uint32_t size, uint32_t *bytes_read);
ssize_t socket_write(socket_file_t *file, const void *buf, uint32_t size);
int socket_close(socket_file_t *file);
int socket_delete(const char *name);
int socket_exists(const char *name);
uint32_t socket_available(socket_file_t *file);
int zen_shm_create(const char *name, size_t size, shm_info_t *info);
int zen_shm_open(const char *name, shm_info_t *info);
int zen_shm_close(const char *name);
int zen_fbclaim(void);
int zen_fbinfo(fb_info_t *fb);
int zen_ioctl(int fd, unsigned long req, void *argp);
int zen_list_tasks(task_info_t *infos, uint32_t max);
int zen_spawn(const char *path, char *const argv[]);
int zen_set_focus(int pid);
int zen_powerinfo(zen_powerinfo_t *pi);
long zen_power(int reboot_);
void zen_shutdown(void);
void zen_reboot(void);
void zen_sleep_ms(uint32_t ms);
