#include "net.h"

#include "log.h"
#include "trace.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>

static bool g_wsa;

static bool wait_readable(SOCKET s, int timeout_ms);

void net_init(void)
{
    WSADATA wsa;
    if (g_wsa) {
        return;
    }
    if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
        g_wsa = true;
        mc_logf("net: winsock %d.%d", LOBYTE(wsa.wVersion), HIBYTE(wsa.wVersion));
    } else {
        mc_logf("net: WSAStartup failed (%d)", WSAGetLastError());
    }
}

void net_shutdown(void)
{
    if (g_wsa) {
        WSACleanup();
        g_wsa = false;
    }
}

int net_varint_write(unsigned char *out, int value)
{
    unsigned int v = (unsigned int)value;
    int n = 0;
    do {
        unsigned char byte = (unsigned char)(v & 0x7F);
        v >>= 7;
        if (v != 0) {
            byte |= 0x80;
        }
        out[n++] = byte;
    } while (v != 0 && n < 5);
    return n;
}

static int net_varint_read_socket(int sock, int *value)
{
    int result = 0;
    int shift = 0;
    int n = 0;
    while (n < 5) {
        unsigned char byte = 0;
        int got;
        if (!wait_readable((SOCKET)sock, 4000)) {
            return 0;
        }
        got = recv((SOCKET)sock, (char *)&byte, 1, 0);
        if (got != 1) {
            return 0;
        }
        n++;
        result |= (int)(byte & 0x7F) << shift;
        if ((byte & 0x80) == 0) {
            *value = result;
            return n;
        }
        shift += 7;
    }
    return 0;
}

int net_frame(unsigned char *out, const unsigned char *body, int body_len)
{
    int n = net_varint_write(out, body_len);
    memcpy(out + n, body, (size_t)body_len);
    return n + body_len;
}

static int write_string(unsigned char *out, const char *s)
{
    int len = (int)strlen(s);
    int n = net_varint_write(out, len);
    memcpy(out + n, s, (size_t)len);
    return n + len;
}

int net_connect(const char *host, unsigned short port, int timeout_ms, char *err, size_t cap)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *it;
    char port_text[16];
    SOCKET s = INVALID_SOCKET;
    u_long nonblock = 1;
    int rc;

    if (err != NULL && cap > 0) {
        err[0] = 0;
    }
    if (!g_wsa) {
        net_init();
    }
    if (host == NULL || host[0] == 0) {
        if (err) {
            _snprintf(err, cap, "地址为空");
            err[cap - 1] = 0;
        }
        return -1;
    }

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    _snprintf(port_text, sizeof(port_text), "%u", (unsigned)port);
    port_text[sizeof(port_text) - 1] = 0;

    rc = getaddrinfo(host, port_text, &hints, &res);
    if (rc != 0) {
        if (err) {
            _snprintf(err, cap, "解析地址失败（%s 错误 %d）", host, rc);
            err[cap - 1] = 0;
        }
        return -1;
    }

    for (it = res; it != NULL; it = it->ai_next) {
        s = socket(it->ai_family, it->ai_socktype, it->ai_protocol);
        if (s == INVALID_SOCKET) {
            continue;
        }
        /* non-blocking connect with a deadline */
        ioctlsocket(s, FIONBIO, &nonblock);
        rc = connect(s, it->ai_addr, (int)it->ai_addrlen);
        if (rc == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
            fd_set wr;
            struct timeval tv;
            FD_ZERO(&wr);
            FD_SET(s, &wr);
            tv.tv_sec = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;
            rc = select(0, NULL, &wr, NULL, &tv);
            if (rc > 0) {
                int soerr = 0;
                int len = sizeof(soerr);
                getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&soerr, &len);
                if (soerr == 0) {
                    rc = 0;
                } else {
                    WSASetLastError(soerr);
                    rc = SOCKET_ERROR;
                }
            } else {
                WSASetLastError(WSAETIMEDOUT);
                rc = SOCKET_ERROR;
            }
        }
        if (rc == 0) {
            break; /* connected */
        }
        if (err) {
            int e = WSAGetLastError();
            _snprintf(err, cap, "连接失败（%d%s）", e, e == WSAETIMEDOUT ? "，超时" : "");
            err[cap - 1] = 0;
        }
        closesocket(s);
        s = INVALID_SOCKET;
    }
    freeaddrinfo(res);
    if (s == INVALID_SOCKET) {
        if (err && cap > 0 && err[0] == 0) {
            _snprintf(err, cap, "无法连接到 %s:%u", host, (unsigned)port);
            err[cap - 1] = 0;
        }
        return -1;
    }
    ioctlsocket(s, FIONBIO, &nonblock); /* stays non-blocking; recv uses select */
    return (int)s;
}

void net_close(int sock)
{
    if (sock >= 0) {
        closesocket((SOCKET)sock);
    }
}

static bool wait_readable(SOCKET s, int timeout_ms)
{
    fd_set rd;
    struct timeval tv;
    FD_ZERO(&rd);
    FD_SET(s, &rd);
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    return select(0, &rd, NULL, NULL, &tv) > 0;
}

bool net_send_all(int sock, const void *data, size_t len, char *err, size_t cap)
{
    const char *p = (const char *)data;
    size_t sent = 0;
    while (sent < len) {
        int n = send((SOCKET)sock, p + sent, (int)(len - sent), 0);
        if (n <= 0) {
            int e = WSAGetLastError();
            if (e == WSAEWOULDBLOCK) {
                Sleep(5);
                continue;
            }
            if (err) {
                _snprintf(err, cap, "发送失败（%d）", e);
                err[cap - 1] = 0;
            }
            return false;
        }
        sent += (size_t)n;
    }
    return true;
}

static bool read_exact(SOCKET s, void *buf, size_t len, int timeout_ms)
{
    char *p = (char *)buf;
    size_t got = 0;
    while (got < len) {
        int n;
        if (!wait_readable(s, timeout_ms)) {
            return false;
        }
        n = recv(s, p + got, (int)(len - got), 0);
        if (n <= 0) {
            return false;
        }
        got += (size_t)n;
    }
    return true;
}

/* ------------------------------------------------------- status JSON parsing */

/* Decodes the JSON string literal that starts at *p (p points at the quote). */
static bool read_string_at(const char *p, char *out, size_t cap)
{
    size_t o = 0;
    if (p == NULL || *p != '"' || cap == 0) {
        return false;
    }
    ++p;
    while (*p != 0 && *p != '"') {
        if (*p == '\\' && p[1] != 0) {
            char c = p[1];
            p += 2;
            switch (c) {
            case 'n':
            case 'r':
            case 't':
                c = ' ';
                break;
            case 'u':
                /* \u00a7 style colour codes: skip the 4 hex digits */
                if (p[0] != 0 && p[1] != 0 && p[2] != 0 && p[3] != 0) {
                    if (_strnicmp(p, "00a7", 4) == 0) {
                        p += 4;
                        if (*p != 0) {
                            ++p; /* the colour letter */
                        }
                    } else {
                        p += 4;
                    }
                }
                continue;
            default:
                break;
            }
            if (o + 1 < cap) {
                out[o++] = c;
            }
            continue;
        }
        if (o + 1 < cap) {
            out[o++] = *p;
        }
        ++p;
    }
    out[o] = 0;
    return true;
}

static bool find_key(const char *json, const char *key, const char **at)
{
    char pattern[64];
    const char *p;
    _snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    pattern[sizeof(pattern) - 1] = 0;
    p = strstr(json, pattern);
    if (p == NULL) {
        return false;
    }
    *at = p + strlen(pattern);
    return true;
}

bool net_status_players(const char *json, int *online, int *max)
{
    const char *players;
    double v = 0.0;
    if (json == NULL || !find_key(json, "players", &players)) {
        return false;
    }
    if (json_number(players, "online", &v)) {
        *online = (int)v;
    } else {
        *online = -1;
    }
    if (json_number(players, "max", &v)) {
        *max = (int)v;
    } else {
        *max = -1;
    }
    return true;
}

bool net_status_version(const char *json, int *protocol, char *name, size_t cap)
{
    const char *ver;
    double pv = -1.0;
    if (json == NULL || !find_key(json, "version", &ver)) {
        return false;
    }
    if (json_number(ver, "protocol", &pv)) {
        *protocol = (int)pv;
    } else {
        *protocol = -1;
    }
    json_string(ver, "name", name, cap);
    return true;
}

/* Drops §x colour codes and control characters. */
static void append_clean(const char *s, char *out, size_t cap, size_t *used)
{
    size_t i;
    for (i = 0; s != NULL && s[i] != 0; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0xC2 && (unsigned char)s[i + 1] == 0xA7 && s[i + 2] != 0) {
            i += 2; /* § */
            continue;
        }
        if (c == '\n' || c == '\r') {
            if (*used + 1 < cap) {
                out[(*used)++] = ' ';
            }
            continue;
        }
        if (c < 0x20) {
            continue;
        }
        if (*used == 0 && c == ' ') {
            continue; /* no leading space once colour codes are gone */
        }
        if (*used + 1 < cap) {
            out[(*used)++] = (char)c;
        }
    }
    if (*used < cap) {
        out[*used] = 0;
    }
}

/* Flattens one component object; the description handler below is the same
 * walk, but it first has to find the "description" key. */
static void flatten_component(const char *json, char *out, size_t cap)
{
    char piece[256];
    size_t used = 0;
    int guard = 0;

    if (cap == 0) {
        return;
    }
    out[0] = 0;
    if (json == NULL) {
        return;
    }
    while (*json == ':' || *json == ' ' || *json == '\n' || *json == '\r' || *json == '\t') {
        ++json;
    }
    if (*json == '"') {
        if (read_string_at(json, piece, sizeof(piece))) {
            append_clean(piece, out, cap, &used);
        }
        return;
    }
    {
        const char *p = json;
        while (p != NULL && *p != 0 && guard++ < 256) {
            const char *next_key = strstr(p, "\"text\"");
            if (next_key == NULL) {
                break;
            }
            if (json_string(next_key, "text", piece, sizeof(piece))) {
                append_clean(piece, out, cap, &used);
            }
            p = next_key + 6;
        }
        p = json;
        while (used == 0 && p != NULL && *p != 0 && guard++ < 256) {
            const char *next_key = strstr(p, "\"translate\"");
            if (next_key == NULL) {
                break;
            }
            if (json_string(next_key, "translate", piece, sizeof(piece))) {
                append_clean(piece, out, cap, &used);
            }
            p = next_key + 11;
        }
    }
}

void net_text_flatten(const char *json, char *out, size_t cap)
{
    flatten_component(json, out, cap);
}

void net_motd_from_json(const char *json, char *out, size_t cap)
{
    const char *desc;
    char piece[256];
    size_t used = 0;
    int guard = 0;

    if (cap == 0) {
        return;
    }
    out[0] = 0;
    if (json == NULL) {
        return;
    }
    if (!find_key(json, "description", &desc)) {
        return;
    }
    while (*desc == ':' || *desc == ' ' || *desc == '\n' || *desc == '\r' || *desc == '\t') {
        ++desc;
    }

    /* description may be a bare string, an object with "text"/"extra", or an
     * array of components: collect every text value we can find, in order */
    if (*desc == '"') {
        if (read_string_at(desc, piece, sizeof(piece))) {
            append_clean(piece, out, cap, &used);
        }
    }
    {
        const char *p = desc;
        while (p != NULL && *p != 0 && guard++ < 256) {
            const char *next_key = strstr(p, "\"text\"");
            if (next_key == NULL) {
                break;
            }
            if (json_string(next_key, "text", piece, sizeof(piece))) {
                append_clean(piece, out, cap, &used);
            }
            p = next_key + 6;
        }
        /* Paper sometimes uses "translate" with plain words */
        p = desc;
        while (used == 0 && p != NULL && *p != 0 && guard++ < 256) {
            const char *next_key = strstr(p, "\"translate\"");
            if (next_key == NULL) {
                break;
            }
            if (json_string(next_key, "translate", piece, sizeof(piece))) {
                append_clean(piece, out, cap, &used);
            }
            p = next_key + 11;
        }
    }
}

/* ------------------------------------------------------------------ ping */

void net_ping(const char *host, unsigned short port, int timeout_ms, NetPing *out)
{
    unsigned char buf[2048];
    char addr[NET_HOST_MAX];
    char host_only[NET_HOST_MAX];
    int sock;
    int body_len = 0;
    int frame_len;
    DWORD t0;
    DWORD t1;

    memset(out, 0, sizeof(*out));
    out->online = -1;
    out->max = -1;
    out->protocol = -1;
    _snprintf(addr, sizeof(addr), "%s", host != NULL ? host : "");
    addr[sizeof(addr) - 1] = 0;

    /* allow "host:port" in the address field */
    {
        char *colon = strrchr(addr, ':');
        if (colon != NULL && strchr(addr, ':') == colon) {
            *colon = 0;
            port = (unsigned short)atoi(colon + 1);
        }
    }
    _snprintf(host_only, sizeof(host_only), "%s", addr);

    sock = net_connect(host_only, port, timeout_ms, out->error, sizeof(out->error));
    if (sock < 0) {
        trace_add("[net] 连接 %s:%u 失败：%s", host_only, (unsigned)port, out->error);
        return;
    }
    trace_add("[net] 已连接 %s:%u", host_only, (unsigned)port);

    /* handshake */
    buf[body_len++] = 0x00; /* packet id */
    body_len += net_varint_write(buf + body_len, NET_PROTOCOL_VERSION);
    body_len += write_string(buf + body_len, host_only);
    buf[body_len++] = (unsigned char)((port >> 8) & 0xFF);
    buf[body_len++] = (unsigned char)(port & 0xFF);
    body_len += net_varint_write(buf + body_len, 1); /* next state: status */
    {
        unsigned char packet[512];
        frame_len = net_frame(packet, buf, body_len);
        trace_add("[net] 发送握手 %d 字节", frame_len);
        if (!net_send_all(sock, packet, (size_t)frame_len, out->error, sizeof(out->error))) {
            net_close(sock);
            return;
        }
    }
    /* status request: body is just the packet id 0x00 */
    {
        unsigned char packet[8];
        unsigned char body = 0x00;
        int n = net_frame(packet, &body, 1);
        trace_add("[net] 发送状态请求 %d 字节", n);
        if (!net_send_all(sock, packet, (size_t)n, out->error, sizeof(out->error))) {
            net_close(sock);
            return;
        }
    }

    /* response */
    {
        int length = 0;
        unsigned char *payload;
        int head;
        char *json = NULL;
        int id = 0;

        t0 = GetTickCount();
        if (net_varint_read_socket(sock, &length) == 0 || length <= 0 || length > 300000) {
            _snprintf(out->error, sizeof(out->error), "没有收到状态响应");
            out->error[sizeof(out->error) - 1] = 0;
            trace_add("[net] 读取长度失败或响应过大（%d）", length);
            net_close(sock);
            return;
        }
        payload = (unsigned char *)malloc((size_t)length);
        if (payload == NULL) {
            _snprintf(out->error, sizeof(out->error), "内存不足");
            net_close(sock);
            return;
        }
        if (!read_exact((SOCKET)sock, payload, (size_t)length, timeout_ms)) {
            _snprintf(out->error, sizeof(out->error), "读取状态响应超时");
            out->error[sizeof(out->error) - 1] = 0;
            free(payload);
            net_close(sock);
            return;
        }
        t1 = GetTickCount();
        /* packet id (varint) then a VarInt-prefixed string */
        head = 0;
        {
            int shift = 0;
            while (head < length && head < 5) {
                unsigned char b = payload[head++];
                id |= (int)(b & 0x7F) << shift;
                shift += 7;
                if ((b & 0x80) == 0) {
                    break;
                }
            }
        }
        if (id != 0x00) {
            _snprintf(out->error, sizeof(out->error), "响应包 id 异常（%d）", id);
            out->error[sizeof(out->error) - 1] = 0;
            free(payload);
            net_close(sock);
            return;
        }
        {
            long long slen = 0;
            int shift = 0;
            while (head < length && head < 10) {
                unsigned char b = payload[head++];
                slen |= (long long)(b & 0x7F) << shift;
                shift += 7;
                if ((b & 0x80) == 0) {
                    break;
                }
            }
            /* the JSON includes the base64 favicon and can be tens of KB */
            if (slen <= 0 || head + slen > length) {
                _snprintf(out->error, sizeof(out->error), "响应 JSON 长度异常（%d）",
                          (int)slen);
                out->error[sizeof(out->error) - 1] = 0;
                free(payload);
                net_close(sock);
                return;
            }
            json = (char *)malloc((size_t)slen + 1);
            if (json == NULL) {
                _snprintf(out->error, sizeof(out->error), "内存不足");
                free(payload);
                net_close(sock);
                return;
            }
            memcpy(json, payload + head, (size_t)slen);
            json[slen] = 0;
        }
        free(payload);

        out->latency_ms = (int)(t1 - t0);
        out->ok = true;
        net_status_players(json, &out->online, &out->max);
        net_status_version(json, &out->protocol, out->version, sizeof(out->version));
        net_motd_from_json(json, out->motd, sizeof(out->motd));
        free(json);
        if (out->version[0] == 0) {
            _snprintf(out->version, sizeof(out->version), "?");
        }
        trace_add("[net] 状态响应 %d ms · %s · %d/%d · %s", out->latency_ms, out->version,
                  out->online, out->max, out->motd);
    }

    /* ping/pong for a real round-trip number (optional, ignore failures) */
    {
        unsigned char packet[16];
        unsigned char body[9];
        int n = 0;
        long long payload = (long long)GetTickCount64();
        int i;
        body[n++] = 0x01;
        for (i = 7; i >= 0; --i) {
            body[n++] = (unsigned char)((payload >> (8 * i)) & 0xFF);
        }
        {
            int fl = net_frame(packet, body, n);
            DWORD p0;
            DWORD p1;
            int length = 0;
            if (net_send_all(sock, packet, (size_t)fl, NULL, 0)) {
                p0 = GetTickCount();
                if (net_varint_read_socket(sock, &length) > 0 && length > 0 && length < 16) {
                    unsigned char echo[16];
                    if (read_exact((SOCKET)sock, echo, (size_t)length, timeout_ms)) {
                        p1 = GetTickCount();
                        out->latency_ms = (int)(p1 - p0);
                        trace_add("[net] pong %d ms", out->latency_ms);
                    }
                }
            }
        }
    }

    net_close(sock);
    mc_logf("net: ping %s:%u ok=%d %s %d/%d %dms", host_only, (unsigned)port, (int)out->ok,
            out->version, out->online, out->max, out->latency_ms);
}
