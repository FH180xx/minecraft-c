/*
 * fake_server.c - a tiny Minecraft-ish server used to demo/test chunk fetching.
 *
 * It is not a game server: it accepts a login, skips the configuration state and
 * then sends a small grid of chunk data packets built from palette containers,
 * so a client's "join and fetch chunks" path can be exercised without any
 * internet access.
 *
 *   gcc -std=c11 -Isrc tools/fake_server.c src/mcproto.c src/zlib_inflate.c
 *       src/log.c src/trace.c -o build\fake_server.exe -lws2_32
 *   build\fake_server.exe [port]     (default 25566)
 */
#include "mcproto.h"
#include "trace.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>

static void put_varint(unsigned char *buf, int *o, int v)
{
    unsigned int u = (unsigned int)v;
    do {
        unsigned char b = (unsigned char)(u & 0x7F);
        u >>= 7;
        if (u != 0) {
            b |= 0x80;
        }
        buf[(*o)++] = b;
    } while (u != 0);
}

static void put_double(unsigned char *buf, int *o, double v)
{
    unsigned char raw[8];
    int i;
    memcpy(raw, &v, 8);
    for (i = 7; i >= 0; --i) {
        buf[(*o)++] = raw[i];
    }
}

static void put_float(unsigned char *buf, int *o, float v)
{
    unsigned char raw[4];
    int i;
    memcpy(raw, &v, 4);
    for (i = 3; i >= 0; --i) {
        buf[(*o)++] = raw[i];
    }
}

/* One chunk: 24 sections, of which `filled` are built from a palette. */
static int build_chunk(unsigned char *out, int cx, int cz, int seed)
{
    static unsigned char data[200000];
    int o = 0;
    int d = 0;
    int s;
    int sections = 24;

    for (s = 0; s < sections; ++s) {
        int section_y = s;
        int i;
        int height = 4 + (seed % 5); /* how tall the terrain column is */
        /* block palette: 2 entries when the section is uniform, else 4 */
        int palette[4];
        int bits;
        int n_entries;
        long long per_long;
        long long needed;
        unsigned char *raw;

        if (section_y > height) {
            /* empty section: single-value palette of air */
            data[d++] = 0x00;
            data[d++] = 0x00;
            data[d++] = 0x00; /* 26.x fluidCount */
            data[d++] = 0x00;
            data[d++] = 0;
            put_varint(data, &d, 0);
        } else if (section_y == height) {
            palette[0] = 8;  /* grass block */
            palette[1] = 9;  /* dirt */
            n_entries = 2;
            bits = 4;
            data[d++] = 0x10;
            data[d++] = 0x00;
            data[d++] = 0x00; /* 26.x fluidCount */
            data[d++] = 0x00;
            data[d++] = (unsigned char)bits;
            put_varint(data, &d, n_entries);
            put_varint(data, &d, palette[0]);
            put_varint(data, &d, palette[1]);
            per_long = 64 / bits;
            needed = (4096 + per_long - 1) / per_long;
            raw = data + d;
            memset(raw, 0, (size_t)needed * 8);
            for (i = 0; i < 4096; ++i) {
                int lx = i % 16;
                int lz = (i / 16) % 16;
                int y = i / 256;
                int value = ((lx + lz + seed) % 7 == 0) ? 1 : 0;
                if (y > 12) {
                    value = 1;
                }
                {
                    long long bit = (long long)i * bits;
                    size_t byte = (size_t)(bit / 8);
                    int shift = (int)(bit % 8);
                    raw[byte] |= (unsigned char)((value << shift) & 0xFF);
                    if (shift + bits > 8) {
                        raw[byte + 1] |= (unsigned char)(value >> (8 - shift));
                    }
                }
            }
            d += (int)needed * 8;
        } else {
            palette[0] = 3; /* stone */
            palette[1] = 9; /* dirt */
            n_entries = 2;
            bits = 4;
            data[d++] = 0x10;
            data[d++] = 0x00;
            data[d++] = 0x00; /* 26.x fluidCount */
            data[d++] = 0x00;
            data[d++] = (unsigned char)bits;
            put_varint(data, &d, n_entries);
            put_varint(data, &d, palette[0]);
            put_varint(data, &d, palette[1]);
            per_long = 64 / bits;
            needed = (4096 + per_long - 1) / per_long;
            raw = data + d;
            memset(raw, 0, (size_t)needed * 8);
            for (i = 0; i < 4096; ++i) {
                int y = i / 256;
                int value = (y > 10) ? 1 : 0;
                long long bit = (long long)i * bits;
                size_t byte = (size_t)(bit / 8);
                int shift = (int)(bit % 8);
                raw[byte] |= (unsigned char)((value << shift) & 0xFF);
                if (shift + bits > 8) {
                    raw[byte + 1] |= (unsigned char)(value >> (8 - shift));
                }
            }
            d += (int)needed * 8;
        }
        /* biome palette: single value */
        data[d++] = 0;
        put_varint(data, &d, 0);
    }

    out[o++] = 0x27;
    out[o++] = (unsigned char)((cx >> 24) & 0xFF);
    out[o++] = (unsigned char)((cx >> 16) & 0xFF);
    out[o++] = (unsigned char)((cx >> 8) & 0xFF);
    out[o++] = (unsigned char)(cx & 0xFF);
    out[o++] = (unsigned char)((cz >> 24) & 0xFF);
    out[o++] = (unsigned char)((cz >> 16) & 0xFF);
    out[o++] = (unsigned char)((cz >> 8) & 0xFF);
    out[o++] = (unsigned char)(cz & 0xFF);
    out[o++] = 0x0A; /* heightmaps: empty compound */
    out[o++] = 0x00;
    put_varint(out, &o, d);
    memcpy(out + o, data, (size_t)d);
    o += d;
    return o;
}

int main(int argc, char **argv)
{
    WSADATA wsa;
    SOCKET ls;
    struct sockaddr_in addr;
    int len;
    unsigned short port = 25566;
    int total = 0;

    if (argc > 1) {
        port = (unsigned short)atoi(argv[1]);
    }
    WSAStartup(MAKEWORD(2, 2), &wsa);
    trace_set_enabled(true);

    ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (bind(ls, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        printf("fake_server: bind %u failed (%d)\n", (unsigned)port, WSAGetLastError());
        return 1;
    }
    listen(ls, 4);
    printf("fake_server: listening on 127.0.0.1:%u\n", (unsigned)port);
    fflush(stdout);

    for (;;) {
        SOCKET c = accept(ls, NULL, NULL);
        unsigned char *frame = NULL;
        size_t frame_len = 0;
        char err[128];
        unsigned char out[300000];
        int o;
        int compression = -1;
        int cx;
        int cz;

        if (c == INVALID_SOCKET) {
            break;
        }
        len = sizeof(addr);

        /* handshake */
        if (mc_read_frame((int)c, -1, NULL, &frame, &frame_len, err, sizeof(err))) {
            free(frame);
            frame = NULL;
        }
        /* login start */
        if (mc_read_frame((int)c, -1, NULL, &frame, &frame_len, err, sizeof(err))) {
            free(frame);
            frame = NULL;
        }
        /* set compression + login success */
        o = 0;
        put_varint(out, &o, 0x03);
        put_varint(out, &o, 256);
        mc_send_frame((int)c, -1, NULL, out, (size_t)o);
        compression = 256;

        o = 0;
        put_varint(out, &o, 0x02);
        {
            int i;
            for (i = 0; i < 16; ++i) {
                out[o++] = (unsigned char)(i * 13);
            }
        }
        {
            const char *name = "ServerSteve";
            put_varint(out, &o, (int)strlen(name));
            memcpy(out + o, name, strlen(name));
            o += (int)strlen(name);
        }
        put_varint(out, &o, 0);
        mc_send_frame((int)c, compression, NULL, out, (size_t)o);

        /* login acknowledged */
        if (mc_read_frame((int)c, compression, NULL, &frame, &frame_len, err, sizeof(err))) {
            free(frame);
            frame = NULL;
        }
        /* client information request, then finish configuration */
        o = 0;
        put_varint(out, &o, 0x00);
        mc_send_frame((int)c, compression, NULL, out, (size_t)o);
        if (mc_read_frame((int)c, compression, NULL, &frame, &frame_len, err, sizeof(err))) {
            free(frame);
            frame = NULL;
        }
        o = 0;
        put_varint(out, &o, 0x03);
        mc_send_frame((int)c, compression, NULL, out, (size_t)o);
        if (mc_read_frame((int)c, compression, NULL, &frame, &frame_len, err, sizeof(err))) {
            free(frame);
            frame = NULL;
        }

        /* 26.3 Synchronize Player Position: the client places the camera from
         * this packet, like a real server. y=100 is above the fake terrain. */
        o = 0;
        put_varint(out, &o, 0x49);
        put_varint(out, &o, 1); /* teleport id */
        put_double(out, &o, 8.5);
        put_double(out, &o, 100.0);
        put_double(out, &o, 8.5);
        put_double(out, &o, 0.0);
        put_double(out, &o, 0.0);
        put_double(out, &o, 0.0);
        put_float(out, &o, 0.0f);
        put_float(out, &o, 0.0f);
        put_varint(out, &o, 0); /* relative flags */
        mc_send_frame((int)c, compression, NULL, out, (size_t)o);

        /* chunks: a 13x13 grid, enough for the client's "enter world" gate
         * even though this server never sends Join Game / player position */
        for (cz = -6; cz <= 6; ++cz) {
            for (cx = -6; cx <= 6; ++cx) {
                int n = build_chunk(out, cx, cz, cx * 7 + cz * 3 + 5);
                if (mc_send_frame((int)c, compression, NULL, out, (size_t)n)) {
                    total++;
                }
            }
        }
        printf("fake_server: sent %d chunks\n", total);
        fflush(stdout);
        /* Move the player three chunks east after the world is up, so the
         * client exercises the sliding-window path (mesh hand-off, no wipe). */
        Sleep(1500);
        o = 0;
        put_varint(out, &o, 0x49);
        put_varint(out, &o, 2);
        put_double(out, &o, 56.5);
        put_double(out, &o, 100.0);
        put_double(out, &o, 8.5);
        put_double(out, &o, 0.0);
        put_double(out, &o, 0.0);
        put_double(out, &o, 0.0);
        put_float(out, &o, 0.0f);
        put_float(out, &o, 0.0f);
        put_varint(out, &o, 0);
        mc_send_frame((int)c, compression, NULL, out, (size_t)o);
        Sleep(60000);
        closesocket(c);
    }
    WSACleanup();
    return 0;
}
