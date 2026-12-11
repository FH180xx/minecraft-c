#include "http.h"

#include "trace.h"

#include <windows.h>
#include <winhttp.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif

#define MC_USER_AGENT L"MinecraftC/0.1"
/* 响应体上限：登录接口的正常响应只有几 KB，服务器返回超大内容时直接拒绝 */
#define HTTP_MAX_BODY (16u * 1024u * 1024u)

void http_url_encode(const char *in, char *out, size_t cap)
{
    static const char *hex = "0123456789ABCDEF";
    size_t o = 0;
    size_t i;

    if (cap == 0) {
        return;
    }
    for (i = 0; in[i] != 0 && o + 4 < cap; ++i) {
        unsigned char c = (unsigned char)in[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out[o++] = (char)c;
        } else {
            out[o++] = '%';
            out[o++] = hex[c >> 4];
            out[o++] = hex[c & 0xF];
        }
    }
    out[o] = 0;
}

void http_free(HttpResult *r)
{
    if (r == NULL) {
        return;
    }
    free(r->body);
    r->body = NULL;
    r->len = 0;
    r->status = 0;
}

/* Passwords must not reach the debug buffer. */
static const char *redact(const char *body)
{
    static char buf[4096];
    const char *p;
    size_t o = 0;
    size_t i = 0;

    if (body == NULL) {
        return "";
    }
    p = strstr(body, "\"password\"");
    if (p == NULL) {
        strncpy(buf, body, sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = 0;
        return buf;
    }
    while (body[i] != 0 && o + 16 < sizeof(buf)) {
        if (&body[i] == p) {
            i += 10; /* skip "password" */
            while (body[i] == ' ' || body[i] == ':') {
                ++i;
            }
            if (body[i] == '"') {
                ++i;
                while (body[i] != 0 && body[i] != '"') {
                    ++i;
                }
                if (body[i] == '"') {
                    ++i;
                }
            }
            memcpy(buf + o, "\"password\":\"***\"", 17);
            o += 17;
            continue;
        }
        buf[o++] = body[i++];
    }
    buf[o] = 0;
    return buf;
}

static void describe_winhttp_error(char *out, size_t cap, DWORD code, const char *what)
{
    const char *hint;
    switch (code) {
    case 12007:
        hint = "无法解析主机名（DNS 失败）";
        break;
    case 12029:
        hint = "无法连接到服务器（防火墙/代理可能拦截了它）";
        break;
    case 12030:
    case 12031:
        hint = "连接被重置";
        break;
    case 12175:
        hint = "TLS 握手失败（证书校验或中间人代理）";
        break;
    case 12185:
    case 12186:
        hint = "TLS 客户端证书异常（常见于代理/杀毒软件拦截 HTTPS）";
        break;
    case 12002:
        hint = "请求超时";
        break;
    default:
        hint = "网络错误";
        break;
    }
    _snprintf(out, cap, "%s：%s（WinHTTP %lu）", what, hint, (unsigned long)code);
    out[cap - 1] = 0;
}

static bool http_request(const wchar_t *verb, const wchar_t *host, const wchar_t *path,
                         const char *content_type, const char *body, size_t body_len,
                         const wchar_t *extra_headers, HttpResult *out)
{
    HINTERNET session = NULL;
    HINTERNET connect = NULL;
    HINTERNET request = NULL;
    wchar_t headers[2048];
    bool ok = false;
    DWORD read = 0;
    size_t used = 0;
    size_t cap = 4096;

    memset(out, 0, sizeof(*out));
    out->status = 0;

    memset(headers, 0, sizeof(headers));
    if (content_type != NULL && content_type[0] != 0) {
        wchar_t wct[128];
        MultiByteToWideChar(CP_UTF8, 0, content_type, -1, wct, 128);
        _snwprintf(headers, 2048, L"Content-Type: %ls\r\nAccept: application/json\r\n", wct);
    } else {
        _snwprintf(headers, 2048, L"Accept: application/json\r\n");
    }
    headers[2047] = 0;
    if (extra_headers != NULL) {
        wcsncat(headers, extra_headers, 2048 - wcslen(headers) - 1);
    }

    session = WinHttpOpen(MC_USER_AGENT, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == NULL) {
        describe_winhttp_error(out->error, sizeof(out->error), GetLastError(), "初始化网络会话失败");
        goto done;
    }
    WinHttpSetTimeouts(session, 8000, 8000, 8000, 15000);

    connect = WinHttpConnect(session, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (connect == NULL) {
        describe_winhttp_error(out->error, sizeof(out->error), GetLastError(), "建立 HTTPS 连接失败");
        goto done;
    }
    request = WinHttpOpenRequest(connect, verb, path, NULL, WINHTTP_NO_REFERER,
                                 WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (request == NULL) {
        describe_winhttp_error(out->error, sizeof(out->error), GetLastError(), "创建请求失败");
        goto done;
    }
    if (trace_enabled()) {
        trace_add("   请求头: %ls", headers);
        trace_add("→ %ls %ls://%ls%ls", verb, L"https", host, path);
        if (body != NULL && body_len > 0) {
            trace_add("   请求体: %s", redact(body));
        }
    }
    if (!WinHttpSendRequest(request, headers, (DWORD)-1L, (LPVOID)body, (DWORD)body_len,
                            (DWORD)body_len, 0)) {
        describe_winhttp_error(out->error, sizeof(out->error), GetLastError(), "发送请求失败");
        goto done;
    }
    if (!WinHttpReceiveResponse(request, NULL)) {
        describe_winhttp_error(out->error, sizeof(out->error), GetLastError(), "等待响应失败");
        goto done;
    }

    {
        wchar_t wraw[2048];
        DWORD wsz = (DWORD)sizeof(wraw);
        if (WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                                WINHTTP_HEADER_NAME_BY_INDEX, wraw, &wsz,
                                WINHTTP_NO_HEADER_INDEX)) {
            WideCharToMultiByte(CP_UTF8, 0, wraw, -1, out->headers, (int)sizeof(out->headers),
                                NULL, NULL);
            out->headers[sizeof(out->headers) - 1] = 0;
        } else {
            out->headers[0] = 0;
        }
    }
    {
        DWORD status = 0;
        DWORD size = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
        out->status = (int)status;
    }

    out->body = (char *)malloc(cap);
    if (out->body == NULL) {
        goto done;
    }
    out->body[0] = 0;
    for (;;) {
        DWORD got = 0;
        if (!WinHttpReadData(request, out->body + used, (DWORD)(cap - used - 1), &got)) {
            describe_winhttp_error(out->error, sizeof(out->error), GetLastError(),
                                   "读取响应失败");
            goto done;
        }
        if (got == 0) {
            break;
        }
        used += got;
        out->body[used] = 0;
        if (used + 1 >= cap - 1) {
            char *bigger;
            if (cap >= HTTP_MAX_BODY) {
                _snprintf(out->error, sizeof(out->error), "响应体过大（超过 %u MB）",
                          (unsigned)(HTTP_MAX_BODY / (1024u * 1024u)));
                out->error[sizeof(out->error) - 1] = 0;
                goto done;
            }
            bigger = (char *)realloc(out->body, cap * 2);
            if (bigger == NULL) {
                goto done;
            }
            out->body = bigger;
            cap *= 2;
        }
    }
    out->len = used;
    ok = true;
    if (trace_enabled()) {
        trace_add("← %d  %s%s", out->status, out->body != NULL ? out->body : "",
                  out->len >= cap - 1 ? " …(被截断)" : "");
        if (out->status < 200 || out->status >= 300) {
            char hdr[420];
            size_t k;
            strncpy(hdr, out->headers, sizeof(hdr) - 1);
            hdr[sizeof(hdr) - 1] = 0;
            for (k = 0; hdr[k] != 0; ++k) {
                if (hdr[k] == '\r' || hdr[k] == '\n') {
                    hdr[k] = ' ';
                }
            }
            trace_add("   响应头: %s", hdr);
        }
    }
    (void)read;

done:
    if (request != NULL) {
        WinHttpCloseHandle(request);
    }
    if (connect != NULL) {
        WinHttpCloseHandle(connect);
    }
    if (session != NULL) {
        WinHttpCloseHandle(session);
    }
    if (!ok) {
        http_free(out);
    }
    return ok;
}

bool http_post(const wchar_t *host, const wchar_t *path, const char *content_type,
               const char *body, size_t body_len, const wchar_t *extra_headers,
               HttpResult *out)
{
    return http_request(L"POST", host, path, content_type, body, body_len, extra_headers, out);
}

bool http_get(const wchar_t *host, const wchar_t *path, const wchar_t *extra_headers,
              HttpResult *out)
{
    return http_request(L"GET", host, path, NULL, NULL, 0, extra_headers, out);
}
