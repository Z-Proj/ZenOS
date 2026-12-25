/**
 * 
 * @file : /src/drv/net/net.h
 * @brief : Network front-end on top of lwIP - netif, DHCP, DNS and TCP sockets.
 * 
 * This file is a part of the Zen (ZenOS)
 * Operating System, and is released under
 * the terms of the MIT Licensing : Read
 * LICENSE at the root of the repository.
 * 
 * @copyright (c) 2026
 * @author : Rishies2010
 * 
 */

#ifndef NET_H
#define NET_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define ZS_IN 1
#define ZS_OUT 2
#define ZS_ERR 4
#define ZS_HUP 8

typedef struct zsock zsock_t;

static inline uint16_t htons(uint16_t v)
{
    return (uint16_t)((v >> 8) | (v << 8));
}
static inline uint32_t htonl(uint32_t v)
{
    return ((v >> 24) & 0xFF) | (((v >> 16) & 0xFF) << 8) |
           (((v >> 8) & 0xFF) << 16) | ((v & 0xFF) << 24);
}
#define ntohs htons
#define ntohl htonl

void net_init(void);
void net_daemon(void);
void net_rx_irq(void);
void net_set_ip(const uint8_t ip[4], const uint8_t gw[4]);
bool net_is_up(void);

zsock_t *zsock_create(void);
void zsock_retain(zsock_t *z);
void zsock_release(zsock_t *z);
int zsock_connect(zsock_t *z, const uint8_t ip[4], uint16_t port);
int zsock_send(zsock_t *z, const void *buf, size_t len);
int zsock_recv(zsock_t *z, void *buf, size_t len);
int zsock_shutdown(zsock_t *z, int how);
uint32_t zsock_poll(zsock_t *z);
void zsock_set_nonblock(zsock_t *z, int on);
int zsock_take_error(zsock_t *z);
int zsock_rx_avail(zsock_t *z);
int zsock_names(zsock_t *z, int peer, uint8_t ip[4], uint16_t *port);

int net_ping(const uint8_t ip[4], uint32_t timeout_ms);
int dns_resolve(const char *hostname, uint8_t ip_out[4]);

#endif
