/*
 * lanserver.c - a minimal LAN host for the single-player world.
 *
 * Protocol 772 (1.21.8). Frames are sent uncompressed, which the vanilla client
 * accepts: the server only has to send Set Compression when it wants to.
 */
#include "lanserver.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"
#include "mcproto.h"
#include "net.h"
#include "trace.h"

#define LAN_MAX_CLIENTS 8
#define LAN_PROTOCOL 772
#define LAN_MOTD "MinecraftC 局域网世界"
#define LAN_MAX_PLAYERS 8

struct LanServer {
    SOCKET listen_sock;
    volatile LONG stopping;
    volatile LONG players;
    int port;
    char bind_ip[64];
    HANDLE thread;
    char replay_path[512];
    unsigned char *replay;
    size_t replay_len;
};

/* ------------------------------------------------------------------ framing -- */

static bool srv_read_exact(SOCKET s, void *buf, size_t len)
{
    unsigned char *p = (unsigned char *)buf;
    size_t got = 0;
    while (got < len) {
        int n = recv(s, (char *)p + got, (int)(len - got), 0);
        if (n <= 0) {
            return false;
        }
        got += (size_t)n;
    }
    return true;
}

static bool srv_read_varint(SOCKET s, int *out)
{
    int value = 0;
    int shift = 0;
    while (shift < 35) {
        unsigned char b;
        if (!srv_read_exact(s, &b, 1)) {
            return false;
        }
        value |= (int)(b & 0x7F) << shift;
        if ((b & 0x80) == 0) {
            *out = value;
            return true;
        }
        shift += 7;
    }
    return false;
}

/* Reads one frame (id + body) into buf; returns the body length. */
static int srv_read_frame(SOCKET s, unsigned char *buf, size_t cap, int *out_id)
{
    int len;
    MrBuf b;
    if (!srv_read_varint(s, &len) || len <= 0 || (size_t)len > cap) {
        return -1;
    }
    if (!srv_read_exact(s, buf, (size_t)len)) {
        return -1;
    }
    mr_init(&b, buf, (size_t)len);
    *out_id = mr_varint(&b);
    if (b.bad) {
        return -1;
    }
    /* keep the payload only */
    memmove(buf, buf + b.pos, (size_t)len - b.pos);
    return (int)((size_t)len - b.pos);
}

static bool srv_send_frame(SOCKET s, const unsigned char *payload, size_t len)
{
    unsigned char head[5];
    int n = 0;
    size_t v = len;
    do {
        unsigned char byte = (unsigned char)(v & 0x7F);
        v >>= 7;
        if (v != 0) {
            byte |= 0x80;
        }
        head[n++] = byte;
    } while (v != 0);
    if (!net_send_all((int)s, head, (size_t)n, NULL, 0)) {
        return false;
    }
    return len == 0 || net_send_all((int)s, payload, len, NULL, 0);
}

/* --------------------------------------------------------------- helpers ---- */

static void srv_w_varint(MwBuf *w, int v)
{
    mw_varint(w, v);
}

static void srv_w_string(MwBuf *w, const char *s)
{
    mw_string(w, s);
}

/* The recording made from a real 1.21.8 server: 26 configuration packets. */
#define LAN_CFG_RES 102

/* the recording is embedded in the exe; the file on disk is a dev fallback */
static const unsigned char *srv_replay_from_resource(size_t *len)
{
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(LAN_CFG_RES), (LPCWSTR)RT_RCDATA);
    HGLOBAL h;
    if (r == NULL) {
        return NULL;
    }
    h = LoadResource(NULL, r);
    if (h == NULL) {
        return NULL;
    }
    *len = (size_t)SizeofResource(NULL, r);
    return (const unsigned char *)LockResource(h);
}

static bool srv_load_replay(LanServer *s, const char *path)
{
    {
        size_t n = 0;
        const unsigned char *blob = srv_replay_from_resource(&n);
        if (blob != NULL && n > 8) {
            s->replay = (unsigned char *)malloc(n);
            if (s->replay != NULL) {
                memcpy(s->replay, blob, n);
                s->replay_len = n;
                mc_logf("lan: configuration recording %u bytes (embedded)", (unsigned)n);
                return true;
            }
        }
    }

    FILE *f = fopen(path, "rb");
    long size;
    if (f == NULL) {
        mc_logf("lan: no config recording at %s", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 8) {
        fclose(f);
        return false;
    }
    s->replay = (unsigned char *)malloc((size_t)size);
    if (s->replay == NULL) {
        fclose(f);
        return false;
    }
    if (fread(s->replay, 1, (size_t)size, f) != (size_t)size) {
        free(s->replay);
        s->replay = NULL;
        fclose(f);
        return false;
    }
    fclose(f);
    s->replay_len = (size_t)size;
    mc_logf("lan: configuration recording %ld bytes", size);
    return true;
}

static bool srv_replay_configuration(LanServer *s, SOCKET c)
{
    size_t off = 8; /* magic + count */
    int records = 0;
    while (off + 4 <= s->replay_len) {
        unsigned len = (unsigned)s->replay[off] | ((unsigned)s->replay[off + 1] << 8) |
                       ((unsigned)s->replay[off + 2] << 16) |
                       ((unsigned)s->replay[off + 3] << 24);
        off += 4;
        if (len == 0 || off + len > s->replay_len) {
            break;
        }
        if (!srv_send_frame(c, s->replay + off, len)) {
            return false;
        }
        off += len;
        records++;
    }
    mc_logf("lan: sent %d configuration packets", records);
    return true;
}

/* -------------------------------------------------------------- per client -- */

static void srv_send_status(SOCKET c, LanServer *s)
{
    char json[512];
    unsigned char out[600];
    MwBuf w;
    _snprintf(json, sizeof(json),
              "{\"version\":{\"name\":\"1.21.8\",\"protocol\":%d},"
              "\"players\":{\"max\":%d,\"online\":%d},"
              "\"description\":{\"text\":\"%s\"}}",
              LAN_PROTOCOL, LAN_MAX_PLAYERS, (int)s->players, LAN_MOTD);
    json[sizeof(json) - 1] = 0;
    mw_init(&w, out, sizeof(out));
    srv_w_varint(&w, 0x00); /* status response */
    srv_w_string(&w, json);
    srv_send_frame(c, w.data, w.len);
}

static void srv_handle_client(LanServer *s, SOCKET c)
{
    unsigned char buf[65536];
    int id = -1;
    int body;
    char name[64];
    char uuid[40];
    bool in_play = false;

    /* handshake */
    body = srv_read_frame(c, buf, sizeof(buf), &id);
    if (body < 0 || id != 0x00) {
        closesocket(c);
        return;
    }
    {
        MrBuf b;
        int proto;
        int next;
        char host[256];
        mr_init(&b, buf, (size_t)body);
        proto = mr_varint(&b);
        mr_string(&b, host, sizeof(host));
        mr_skip(&b, 2); /* port */
        next = mr_varint(&b);
        mc_logf("lan: handshake proto=%d next=%d host=%s", proto, next, host);
        if (proto != LAN_PROTOCOL) {
            mc_logf("lan: protocol mismatch (client %d, server %d)", proto, LAN_PROTOCOL);
        }
        if (next == 1) {
            /* status: request -> response -> ping -> pong */
            body = srv_read_frame(c, buf, sizeof(buf), &id);
            if (body >= 0 && id == 0x00) {
                srv_send_status(c, s);
            }
            body = srv_read_frame(c, buf, sizeof(buf), &id);
            if (body >= 8 && id == 0x01) {
                unsigned char pong[16];
                MwBuf w;
                mw_init(&w, pong, sizeof(pong));
                srv_w_varint(&w, 0x01);
                mw_long(&w, 0);
                srv_send_frame(c, w.data, w.len);
            }
            closesocket(c);
            return;
        }
        if (next != 2) {
            closesocket(c);
            return;
        }
    }

    /* login start */
    body = srv_read_frame(c, buf, sizeof(buf), &id);
    if (body < 0 || id != 0x00) {
        closesocket(c);
        return;
    }
    {
        MrBuf b;
        mr_init(&b, buf, (size_t)body);
        name[0] = 0;
        mr_string(&b, name, sizeof(name));
        if (b.bad || name[0] == 0) {
            _snprintf(name, sizeof(name), "Player");
        }
    }
    mc_logf("lan: login as %s", name);

    /* offline uuid: the same java name-based uuid the vanilla client uses */
    {
        extern void uuid_offline(const char *name, char *out);
        uuid_offline(name, uuid);
    }
    {
        unsigned char out[256];
        MwBuf w;
        mw_init(&w, out, sizeof(out));
        srv_w_varint(&w, 0x02); /* login success */
        srv_w_string(&w, uuid);
        srv_w_string(&w, name);
        srv_w_varint(&w, 0); /* no properties */
        if (!srv_send_frame(c, w.data, w.len)) {
            closesocket(c);
            return;
        }
    }

    /* login acknowledged (0x03) */
    body = srv_read_frame(c, buf, sizeof(buf), &id);
    if (body < 0 || id != 0x03) {
        mc_logf("lan: expected login acknowledged, got 0x%02X", id);
        closesocket(c);
        return;
    }

    /* configuration: replay the recorded registries, then finish */
    if (!srv_replay_configuration(s, c)) {
        closesocket(c);
        return;
    }
    {
        unsigned char out[16];
        MwBuf w;
        mw_init(&w, out, sizeof(out));
        srv_w_varint(&w, 0x03); /* finish configuration */
        if (!srv_send_frame(c, w.data, w.len)) {
            closesocket(c);
            return;
        }
    }
    InterlockedIncrement(&s->players);
    trace_add("[lan] %s 正在配置（注册表已发送）", name);

    /* from here on we only keep the link alive and log what the client says */
    for (;;) {
        DWORD start = GetTickCount();
        while (!s->stopping && GetTickCount() - start < 8000) {
            fd_set rf;
            struct timeval tv;
            FD_ZERO(&rf);
            FD_SET(c, &rf);
            tv.tv_sec = 0;
            tv.tv_usec = 100000;
            if (select(0, &rf, NULL, NULL, &tv) <= 0) {
                continue;
            }
            if (recv(c, (char *)buf, sizeof(buf), MSG_PEEK) <= 0) {
                InterlockedDecrement(&s->players);
                closesocket(c);
                mc_logf("lan: %s 断开", name);
                return;
            }
            body = srv_read_frame(c, buf, sizeof(buf), &id);
            if (body < 0) {
                break;
            }
            if (!in_play) {
                if (id == 0x03) {
                    in_play = true;
                    mc_logf("lan: %s 完成配置", name);
                }
                continue;
            }
            if (id == 0x04) { /* keep alive from the client */
                continue;
            }
        }
        if (s->stopping) {
            break;
        }
        /* keep alive */
        {
            unsigned char out[16];
            MwBuf w;
            mw_init(&w, out, sizeof(out));
            srv_w_varint(&w, in_play ? 0x26 : 0x04);
            mw_long(&w, (long long)GetTickCount());
            if (!srv_send_frame(c, w.data, w.len)) {
                break;
            }
        }
    }
    InterlockedDecrement(&s->players);
    closesocket(c);
}

static DWORD WINAPI srv_thread(LPVOID param)
{
    LanServer *s = (LanServer *)param;
    while (!s->stopping) {
        fd_set rf;
        struct timeval tv;
        SOCKET c;
        FD_ZERO(&rf);
        FD_SET(s->listen_sock, &rf);
        tv.tv_sec = 0;
        tv.tv_usec = 200000;
        if (select(0, &rf, NULL, NULL, &tv) <= 0) {
            continue;
        }
        c = accept(s->listen_sock, NULL, NULL);
        if (c == INVALID_SOCKET) {
            continue;
        }
        mc_logf("lan: client connected");
        srv_handle_client(s, c);
    }
    return 0;
}

/* ------------------------------------------------------------------- api ---- */

LanServer *lan_start(const char *bind_ip, int port, char *err, size_t cap)
{
    LanServer *s;
    SOCKET sock;
    struct sockaddr_in addr;
    int yes = 1;

    if (err != NULL && cap > 0) {
        err[0] = 0;
    }
    s = (LanServer *)calloc(1, sizeof(*s));
    if (s == NULL) {
        return NULL;
    }
    s->port = port;
    _snprintf(s->bind_ip, sizeof(s->bind_ip), "%s",
              (bind_ip != NULL && bind_ip[0] != 0) ? bind_ip : "0.0.0.0");
    _snprintf(s->replay_path, sizeof(s->replay_path), "%s", "build/config_replay.bin");

    sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) {
        if (err != NULL) {
            _snprintf(err, cap, "无法创建套接字");
        }
        free(s);
        return NULL;
    }
    /* no SO_REUSEADDR: a busy port must fail so the UI can hide the option */
    (void)yes;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = INADDR_ANY;
    if (s->bind_ip[0] != 0 && strcmp(s->bind_ip, "0.0.0.0") != 0) {
        addr.sin_addr.s_addr = inet_addr(s->bind_ip);
    }
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        listen(sock, SOMAXCONN) != 0) {
        if (err != NULL) {
            _snprintf(err, cap, "端口 %d 被占用或无法监听", port);
        }
        closesocket(sock);
        free(s);
        return NULL;
    }
    s->listen_sock = sock;
    srv_load_replay(s, s->replay_path);
    s->thread = CreateThread(NULL, 0, srv_thread, s, 0, NULL);
    if (s->thread == NULL) {
        closesocket(sock);
        free(s);
        return NULL;
    }
    mc_logf("lan: listening on %s:%d", s->bind_ip, port);
    return s;
}

void lan_stop(LanServer *s)
{
    if (s == NULL) {
        return;
    }
    InterlockedExchange(&s->stopping, 1);
    if (s->thread != NULL) {
        WaitForSingleObject(s->thread, 2000);
        CloseHandle(s->thread);
    }
    if (s->listen_sock != INVALID_SOCKET) {
        closesocket(s->listen_sock);
    }
    free(s->replay);
    free(s);
    mc_logf("lan: stopped");
}

int lan_players(LanServer *s)
{
    return s != NULL ? (int)s->players : 0;
}

void lan_status(LanServer *s, char *out, size_t cap)
{
    if (s == NULL) {
        _snprintf(out, cap, "未开放");
        return;
    }
    _snprintf(out, cap, "%s:%d · %d 人在线", s->bind_ip, s->port, (int)s->players);
    out[cap - 1] = 0;
}
