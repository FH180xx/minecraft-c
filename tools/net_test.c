/*
 * net_test.c - offline checks for the packet layer and the server-list ping.
 *
 * The interesting part is the loopback server at the bottom: it speaks the same
 * protocol back (handshake -> status request -> status response -> ping/pong),
 * so the whole TCP path is exercised without any internet access.
 *
 *   gcc -std=c11 -Isrc tools/net_test.c src/net.c src/json.c src/log.c src/trace.c
 *       -o build/net_test.exe -lws2_32
 */
#include "net.h"
#include "trace.h"

#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>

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

static int read_varint_sock(SOCKET s, int *value)
{
    int result = 0;
    int shift = 0;
    int n = 0;
    while (n < 5) {
        unsigned char b = 0;
        if (recv(s, (char *)&b, 1, 0) != 1) {
            return 0;
        }
        n++;
        result |= (int)(b & 0x7F) << shift;
        if ((b & 0x80) == 0) {
            *value = result;
            return n;
        }
        shift += 7;
    }
    return 0;
}

static int read_exact_sock(SOCKET s, void *buf, int len)
{
    int got = 0;
    while (got < len) {
        int n = recv(s, (char *)buf + got, len - got, 0);
        if (n <= 0) {
            return 0;
        }
        got += n;
    }
    return 1;
}

/* --------------------------------------------------------------- loopback */

typedef struct {
    int port;
    int ok;
    int saw_handshake;
    char state[64];
} Loop;

static DWORD WINAPI loop_server(LPVOID param)
{
    Loop *lp = (Loop *)param;
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in addr;
    int len;
    SOCKET c;

    if (ls == INVALID_SOCKET) {
        return 0;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(ls, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        closesocket(ls);
        return 0;
    }
    len = sizeof(addr);
    getsockname(ls, (struct sockaddr *)&addr, &len);
    lp->port = ntohs(addr.sin_port);
    lp->ok = 1;
    listen(ls, 1);

    c = accept(ls, NULL, NULL);
    if (c == INVALID_SOCKET) {
        closesocket(ls);
        return 0;
    }
    closesocket(ls);

    /* handshake frame */
    {
        int flen = 0;
        unsigned char body[512];
        int id = 0;
        int proto = 0;
        int slen = 0;
        int port_field = 0;
        int next_state = 0;
        int p = 0;
        if (read_varint_sock(c, &flen) == 0 || flen <= 0 || flen > 500) {
            goto done;
        }
        if (!read_exact_sock(c, body, flen)) {
            goto done;
        }
        id = body[p++];
        {
            int shift = 0;
            while (p < flen) {
                unsigned char b = body[p++];
                proto |= (int)(b & 0x7F) << shift;
                shift += 7;
                if ((b & 0x80) == 0) {
                    break;
                }
            }
        }
        {
            int shift = 0;
            while (p < flen) {
                unsigned char b = body[p++];
                slen |= (int)(b & 0x7F) << shift;
                shift += 7;
                if ((b & 0x80) == 0) {
                    break;
                }
            }
        }
        {
            char host[256];
            int n = slen < (int)sizeof(host) - 1 ? slen : (int)sizeof(host) - 1;
            memcpy(host, body + p, (size_t)n);
            host[n] = 0;
            p += slen;
            _snprintf(lp->state, sizeof(lp->state), "id=%d proto=%d host=%s", id, proto, host);
        }
        port_field = (body[p] << 8) | body[p + 1];
        p += 2;
        next_state = body[p];
        lp->saw_handshake = (id == 0 && next_state == 1 && port_field > 0);
    }
    /* status request */
    {
        int flen = 0;
        unsigned char body[8];
        if (read_varint_sock(c, &flen) == 0 || !read_exact_sock(c, body, flen)) {
            goto done;
        }
    }
    /* status response */
    {
        const char *json =
            "{\"version\":{\"name\":\"1.21.8\",\"protocol\":772},"
            "\"players\":{\"max\":20,\"online\":3},"
            "\"description\":{\"text\":\"§6Loopback\",\"extra\":[{\"text\":\" server\"}]}}";
        unsigned char body[2048];
        unsigned char packet[2100];
        int n = 0;
        int jlen = (int)strlen(json);
        int fl;
        body[n++] = 0x00;
        n += net_varint_write(body + n, jlen);
        memcpy(body + n, json, (size_t)jlen);
        n += jlen;
        fl = net_frame(packet, body, n);
        send(c, (const char *)packet, fl, 0);
    }
    /* ping -> pong */
    {
        int flen = 0;
        unsigned char body[16];
        unsigned char packet[24];
        if (read_varint_sock(c, &flen) > 0 && flen > 0 && flen < 16 &&
            read_exact_sock(c, body, flen)) {
            int n = net_frame(packet, body, flen);
            send(c, (const char *)packet, n, 0);
        }
    }
done:
    closesocket(c);
    return 0;
}

int main(void)
{
    unsigned char v[8];
    char motd[200];
    int online = 0;
    int max = 0;
    int proto = 0;
    char name[64];
    HANDLE th;
    Loop lp;
    NetPing ping;

    net_init();
    trace_set_enabled(true);

    /* VarInt encoding, taken from the protocol table */
    check(net_varint_write(v, 0) == 1 && v[0] == 0x00, "varint 0", NULL);
    check(net_varint_write(v, 127) == 1 && v[0] == 0x7F, "varint 127", NULL);
    check(net_varint_write(v, 128) == 2 && v[0] == 0x80 && v[1] == 0x01, "varint 128", NULL);
    check(net_varint_write(v, 255) == 2 && v[0] == 0xFF && v[1] == 0x01, "varint 255", NULL);
    check(net_varint_write(v, 2097151) == 3 && v[0] == 0xFF && v[1] == 0xFF && v[2] == 0x7F,
          "varint 2097151", NULL);
    check(net_varint_write(v, -1) == 5, "varint -1 takes five bytes", NULL);

    /* framing: length prefix then the body */
    {
        unsigned char body[4] = {0x00, 0x01, 0x02, 0x03};
        unsigned char packet[8];
        int n = net_frame(packet, body, 4);
        check(n == 5 && packet[0] == 0x04 && packet[1] == 0x00 && packet[4] == 0x03,
              "frame = varint(len) + body", NULL);
    }

    /* JSON helpers */
    {
        const char *json =
            "{\"version\":{\"name\":\"1.20.4\",\"protocol\":765},"
            "\"players\":{\"max\":100,\"online\":7},"
            "\"description\":{\"text\":\"Hello\",\"extra\":[{\"text\":\", world\"}]}}";
        net_status_players(json, &online, &max);
        check(online == 7 && max == 100, "players parsed", NULL);
        net_status_version(json, &proto, name, sizeof(name));
        check(proto == 765 && strcmp(name, "1.20.4") == 0, "version parsed", name);
        net_motd_from_json(json, motd, sizeof(motd));
        check(strcmp(motd, "Hello, world") == 0, "motd joined from text + extra", motd);
    }
    {
        const char *legacy = "{\"description\":\"§cRed §rPlain\"}";
        net_motd_from_json(legacy, motd, sizeof(motd));
        check(strcmp(motd, "Red Plain") == 0, "colour codes stripped", motd);
        printf("      legacy motd = [%s] (%d bytes)\n", motd, (int)strlen(motd));
    }

    /* full ping against our own loopback server */
    memset(&lp, 0, sizeof(lp));
    th = CreateThread(NULL, 0, loop_server, &lp, 0, NULL);
    {
        int spins = 0;
        while (lp.port == 0 && spins++ < 200) {
            Sleep(10);
        }
    }
    check(lp.port > 0, "loopback server is listening", NULL);
    net_ping("127.0.0.1", (unsigned short)lp.port, 3000, &ping);
    WaitForSingleObject(th, 3000);
    CloseHandle(th);

    printf("      handshake seen: %s\n", lp.state);
    check(lp.saw_handshake, "server received id=0, state=1, port>0", lp.state);
    check(ping.ok, "ping succeeded", ping.error);
    check(ping.online == 3 && ping.max == 20, "player counts from the server", NULL);
    check(strcmp(ping.version, "1.21.8") == 0, "version name from the server", ping.version);
    check(ping.protocol == 772, "protocol number from the server", NULL);
    check(strcmp(ping.motd, "Loopback server") == 0, "motd from the server", ping.motd);
    check(ping.latency_ms >= 0, "latency measured", NULL);

    printf("\n%s (%d failures)\n", failures == 0 ? "net_test PASS" : "net_test FAIL", failures);
    net_shutdown();
    return failures == 0 ? 0 : 1;
}
