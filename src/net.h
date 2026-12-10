/*
 * net.h - TCP + the Minecraft packet framing needed to talk to a Java server.
 *
 * Everything here follows the published protocol (minecraft.wiki, Server List
 * Ping): every packet is a VarInt length followed by a VarInt packet id and its
 * fields. We implement exactly what a server list needs:
 *
 *   handshake  0x00  protocol VarInt, address String, port UShort(BE), next=1
 *   request    0x00  (no fields)
 *   response   0x00  JSON String
 *   ping       0x01  Long payload  ->  pong 0x01 with the same payload
 *
 * The JSON is parsed by hand (a text component flattener) because our json.c
 * helper only extracts flat keys.
 */
#ifndef MC_NET_H
#define MC_NET_H

#include <stdbool.h>
#include <stddef.h>

#include "json.h"

#define NET_HOST_MAX 192
#define NET_MOTD_MAX 192
#define NET_VER_MAX 48
#define NET_ERR_MAX 160

/* protocol version we announce; the ping works with any version, but some
 * servers drop the connection for obviously bogus numbers, so use a real one */
#define NET_PROTOCOL_VERSION 772 /* 1.21.8 */

typedef struct {
    bool ok;
    int online;   /* -1 when the server did not say */
    int max;
    int protocol;
    int latency_ms; /* round trip, measured with the ping/pong packet */
    char version[NET_VER_MAX];
    char motd[NET_MOTD_MAX];
    char error[NET_ERR_MAX];
} NetPing;

void net_init(void);
void net_shutdown(void);

/* Resolves and connects; return value is a socket cast to int, -1 on failure. */
int net_connect(const char *host, unsigned short port, int timeout_ms, char *err, size_t cap);
void net_close(int sock);
/* Sends everything or fails. */
bool net_send_all(int sock, const void *data, size_t len, char *err, size_t cap);

/* VarInt helpers. net_varint_write returns the byte count (1..5). */
int net_varint_write(unsigned char *out, int value);
/* Reads one VarInt from a socket; returns bytes read, 0 on error/timeout. */
int net_varint_read_socket(int sock, int *value);

/* Writes a length-prefixed packet: varint(len) + body. */
int net_frame(unsigned char *out, const unsigned char *body, int body_len);

/* The whole server-list ping. Never blocks longer than timeout_ms. */
void net_ping(const char *host, unsigned short port, int timeout_ms, NetPing *out);

/* Flattens an arbitrary text component ({"text":...}, {"extra":[...]}, or a
 * bare JSON string) into plain text. Used for disconnect reasons. */
void net_text_flatten(const char *json, char *out, size_t cap);

/* Flattens a status response JSON into a printable MOTD (colour codes
 * stripped). Exposed for tests. */
void net_motd_from_json(const char *json, char *out, size_t cap);
/* Pulls a number/string field out of the status JSON (exposed for tests). */
bool net_status_players(const char *json, int *online, int *max);
bool net_status_version(const char *json, int *protocol, char *name, size_t cap);

#endif /* MC_NET_H */
