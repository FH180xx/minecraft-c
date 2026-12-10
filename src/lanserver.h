/*
 * lanserver.h - host the single-player world on the LAN.
 *
 * A real Minecraft server is huge; this one deliberately does the smallest set
 * of things a vanilla client needs to get through login and configuration:
 * status ping, offline-mode login (no authentication, so premium accounts are
 * not required), the configuration phase replayed from a recording of a real
 * 1.21.8 server (that is where all the registry data lives), and then play.
 */
#ifndef MC_LANSERVER_H
#define MC_LANSERVER_H

#include <stdbool.h>
#include <stddef.h>

typedef struct LanServer LanServer;

/* Starts listening. bind_ip may be NULL/"0.0.0.0" for every interface.
 * Returns NULL and fills err when the port cannot be opened. */
LanServer *lan_start(const char *bind_ip, int port, char *err, size_t cap);
void lan_stop(LanServer *s);

/* "127.0.0.1:25565 · 3 人在线" */
void lan_status(LanServer *s, char *out, size_t cap);

/* How many clients are connected right now. */
int lan_players(LanServer *s);

#endif /* MC_LANSERVER_H */
