/*
 * mcproto_test.c - framing checks, including the compressed path.
 *
 * The compressed direction needs a deflate *compressor*, which this toolchain
 * does not ship, so the test reuses a zlib blob produced by Python (see
 * tools/inflate_vectors.h) and wraps it exactly like a server would.
 *
 *   gcc -std=c11 -Isrc tools/mcproto_test.c src/mcproto.c src/zlib_inflate.c
 *       src/log.c src/trace.c -o build\mcproto_test.exe -lws2_32
 */
#include "mcproto.h"

#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <winsock2.h>

#include "inflate_vectors.h"

static int failures = 0;

static void check(int ok, const char *what, const char *detail)
{
    if (ok) {
        printf("ok    %s\n", what);
    } else {
        printf("FAIL  %s  %s\n", what, detail != NULL ? detail : "");
        failures++;
    }
}

/* A socket pair over loopback, so mc_read_frame gets a real fd to read. */
static int make_pair(SOCKET *server_side)
{
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in addr;
    int len;
    SOCKET c;
    SOCKET a;

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (ls == INVALID_SOCKET || bind(ls, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        return -1;
    }
    len = sizeof(addr);
    getsockname(ls, (struct sockaddr *)&addr, &len);
    listen(ls, 1);
    a = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    connect(a, (struct sockaddr *)&addr, sizeof(addr));
    c = accept(ls, NULL, NULL);
    closesocket(ls);
    if (c == INVALID_SOCKET) {
        closesocket(a);
        return -1;
    }
    *server_side = c;
    return (int)a;
}

int main(void)
{
    WSADATA wsa;
    unsigned char body[512];
    MrBuf r;
    MwBuf w;
    int i;

    WSAStartup(MAKEWORD(2, 2), &wsa);

    /* readers */
    {
        const unsigned char data[] = {0xFF, 0x01, 0x02, 0x41, 0x42, 0x00, 0x00, 0x00, 0x00,
                                      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05};
        mr_init(&r, data, sizeof(data));
        check(mr_varint(&r) == 255, "varint 0xFF 0x01 == 255", NULL);
        check(mr_byte(&r) == 0x02, "byte", NULL);
        check(mr_short(&r) == 0x4142, "short big endian", NULL);
        check(mr_int(&r) == 0, "int", NULL);
        check(mr_long(&r) == 5, "long", NULL);
        check(!r.bad, "nothing overran", NULL);
    }
    {
        const unsigned char data[] = {0x05, 'h', 'e', 'l', 'l', 'o'};
        char text[16];
        mr_init(&r, data, sizeof(data));
        check(mr_string(&r, text, sizeof(text)) && strcmp(text, "hello") == 0, "string", text);
    }

    /* writers */
    {
        unsigned char out[64];
        mw_init(&w, out, sizeof(out));
        mw_varint(&w, 300);
        mw_string(&w, "ab");
        mw_int(&w, 0x01020304);
        check(w.len == 9 && out[0] == 0xAC && out[1] == 0x02, "varint 300 is AC 02", NULL);
        check(out[2] == 0x02 && out[3] == 'a' && out[4] == 'b', "string length prefixed", NULL);
        check(out[5] == 0x01 && out[8] == 0x04, "int big endian", NULL);
    }

    /* uncompressed frame over a real socket */
    {
        SOCKET server;
        int client = make_pair(&server);
        unsigned char *got = NULL;
        size_t got_len = 0;
        char err[128];
        mw_init(&w, body, sizeof(body));
        mw_varint(&w, 0x00);
        mw_string(&w, "hello");
        check(client >= 0, "socket pair", NULL);
        check(mc_send_frame(client, -1, NULL, body, w.len), "send uncompressed frame", NULL);
        check(mc_read_frame((int)server, -1, NULL, &got, &got_len, err, sizeof(err)),
              "read uncompressed frame", err);
        check(got != NULL && got_len == w.len && memcmp(got, body, w.len) == 0,
              "frame round-trip", NULL);
        free(got);
        closesocket((SOCKET)client);
        closesocket(server);
    }

    /* encrypted frame: the same bytes wrapped in AES-128-CFB8 both ways */
    {
        SOCKET server;
        int client = make_pair(&server);
        unsigned char *got = NULL;
        size_t got_len = 0;
        char err[128];
        unsigned char secret[16];
        McCipher out_c;
        McCipher in_c;
        int i;
        for (i = 0; i < 16; ++i) {
            secret[i] = (unsigned char)(0x40 + i);
        }
        mc_cipher_begin(&out_c, secret);
        mc_cipher_begin(&in_c, secret);
        mw_init(&w, body, sizeof(body));
        mw_varint(&w, 0x07);
        mw_string(&w, "encrypted hello");
        check(mc_send_frame(client, -1, &out_c, body, w.len), "send encrypted frame", NULL);
        check(mc_read_frame((int)server, -1, &in_c, &got, &got_len, err, sizeof(err)),
              "read encrypted frame", err);
        check(got != NULL && got_len == w.len && memcmp(got, body, w.len) == 0,
              "encrypted frame round-trip", NULL);
        free(got);
        closesocket((SOCKET)client);
        closesocket(server);
    }

    /* compressed frame: varint(len) + varint(plain_len) + zlib bytes */
    for (i = 0; i < VEC_COUNT; ++i) {
        const Vec *v = &VECS[i];
        SOCKET server;
        int client;
        unsigned char *got = NULL;
        size_t got_len = 0;
        char err[128];
        size_t payload_len;
        unsigned char *payload;
        unsigned char head[8];

        if (strstr(v->name, "raw_") != NULL || v->plain_len == 0) {
            continue; /* raw deflate has no zlib header; empty has no body */
        }
        client = make_pair(&server);
        payload_len = (size_t)v->comp_len + 5 + 5;
        payload = (unsigned char *)malloc(payload_len);
        {
            size_t o = 0;
            int n = 0;
            /* frame length = varint(plain) + comp bytes */
            unsigned int frame_len = 0;
            unsigned char tmp[8];
            int fl = 0;
            /* build the frame body: varint(plain_len) + comp */
            {
                unsigned int pv = (unsigned int)v->plain_len;
                do {
                    unsigned char b = (unsigned char)(pv & 0x7F);
                    pv >>= 7;
                    if (pv != 0) {
                        b |= 0x80;
                    }
                    tmp[fl++] = b;
                } while (pv != 0);
            }
            frame_len = (unsigned int)fl + (unsigned int)v->comp_len;
            {
                unsigned int fv = frame_len;
                do {
                    unsigned char b = (unsigned char)(fv & 0x7F);
                    fv >>= 7;
                    if (fv != 0) {
                        b |= 0x80;
                    }
                    head[n++] = b;
                } while (fv != 0);
            }
            memcpy(payload + o, head, (size_t)n);
            o += (size_t)n;
            memcpy(payload + o, tmp, (size_t)fl);
            o += (size_t)fl;
            memcpy(payload + o, v->comp, (size_t)v->comp_len);
            o += (size_t)v->comp_len;
            if (o != payload_len) {
                payload_len = o;
            }
        }
        send(client >= 0 ? client : 0, NULL, 0, 0); /* no-op keep compilers quiet */
        (void)0;
        if (client >= 0 && server != INVALID_SOCKET) {
            int sent = 0;
            while (sent < (int)payload_len) {
                int n = send((SOCKET)client, (const char *)payload + sent,
                             (int)payload_len - sent, 0);
                if (n <= 0) {
                    break;
                }
                sent += n;
            }
            if (mc_read_frame((int)server, 256, NULL, &got, &got_len, err, sizeof(err))) {
                check(got_len == v->plain_len &&
                          (v->plain_len == 0 || memcmp(got, v->plain, v->plain_len) == 0),
                      v->name, "decompressed payload mismatch");
            } else {
                char label[96];
                _snprintf(label, sizeof(label), "compressed frame (%s)", v->name);
                label[sizeof(label) - 1] = 0;
                check(0, label, err);
            }
            free(got);
        }
        free(payload);
        closesocket((SOCKET)client);
        closesocket(server);
    }

    printf("\n%s (%d failures)\n", failures == 0 ? "mcproto_test PASS" : "mcproto_test FAIL",
           failures);
    WSACleanup();
    return failures == 0 ? 0 : 1;
}
