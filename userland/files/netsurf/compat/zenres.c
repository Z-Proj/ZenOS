#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define ZRES_SYSCALL_GETHOSTBYNAME 66

struct zres_entry {
    struct addrinfo ai;
    struct sockaddr_in sin;
    char canon[256];
};

static int zres_lookup(const char *host, uint8_t *ip)
{
    uint64_t ret;
    register uint64_t rdi __asm__("rdi") = (uint64_t)host;
    register uint64_t rsi __asm__("rsi") = (uint64_t)ip;
    __asm__ volatile("syscall" : "=a"(ret), "+D"(rdi), "+S"(rsi) : "a"((uint64_t)ZRES_SYSCALL_GETHOSTBYNAME) : "rcx", "r11", "rdx", "r10", "r8", "r9", "cc", "memory");
    return (int64_t)ret < 0 ? -1 : 0;
}

static int zres_port(const char *service, int *port)
{
    char *end;
    long v;
    if (!service || !*service) {
        *port = 0;
        return 0;
    }
    v = strtol(service, &end, 10);
    if (*end == 0 && v >= 0 && v <= 65535) {
        *port = (int)v;
        return 0;
    }
    if (!strcmp(service, "http")) {
        *port = 80;
        return 0;
    }
    if (!strcmp(service, "https")) {
        *port = 443;
        return 0;
    }
    return -1;
}

int getaddrinfo(const char *node, const char *service,
                const struct addrinfo *hints, struct addrinfo **res)
{
    struct zres_entry *e;
    uint8_t ip[4];
    int port, flags = 0, socktype = SOCK_STREAM, protocol = 0;
    size_t n;

    if (!node && !service)
        return EAI_NONAME;
    if (hints) {
        if (hints->ai_family != AF_UNSPEC && hints->ai_family != AF_INET)
            return EAI_FAMILY;
        flags = hints->ai_flags;
        if (hints->ai_socktype)
            socktype = hints->ai_socktype;
        protocol = hints->ai_protocol;
    }
    if (zres_port(service, &port) < 0)
        return EAI_SERVICE;

    e = calloc(1, sizeof(*e));
    if (!e)
        return EAI_MEMORY;

    if (!node) {
        ip[0] = flags & AI_PASSIVE ? 0 : 127;
        ip[1] = 0;
        ip[2] = 0;
        ip[3] = flags & AI_PASSIVE ? 0 : 1;
    } else if (inet_pton(AF_INET, node, ip) == 1) {
    } else if (!strcmp(node, "localhost")) {
        ip[0] = 127;
        ip[1] = 0;
        ip[2] = 0;
        ip[3] = 1;
    } else if (flags & AI_NUMERICHOST) {
        free(e);
        return EAI_NONAME;
    } else if (zres_lookup(node, ip) < 0) {
        free(e);
        return EAI_NONAME;
    }

    e->sin.sin_family = AF_INET;
    e->sin.sin_port = htons((uint16_t)port);
    memcpy(&e->sin.sin_addr.s_addr, ip, 4);

    e->ai.ai_flags = flags;
    e->ai.ai_family = AF_INET;
    e->ai.ai_socktype = socktype;
    e->ai.ai_protocol = protocol ? protocol : (socktype == SOCK_STREAM ? IPPROTO_TCP : 0);
    e->ai.ai_addrlen = sizeof(e->sin);
    e->ai.ai_addr = (struct sockaddr *)&e->sin;
    if (node && (flags & AI_CANONNAME)) {
        n = strlen(node);
        if (n >= sizeof(e->canon))
            n = sizeof(e->canon) - 1;
        memcpy(e->canon, node, n);
        e->ai.ai_canonname = e->canon;
    }
    *res = &e->ai;
    return 0;
}

void freeaddrinfo(struct addrinfo *ai)
{
    struct addrinfo *next;
    while (ai) {
        next = ai->ai_next;
        free(ai);
        ai = next;
    }
}
