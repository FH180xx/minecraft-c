#include "skinsite.h"

#include "http.h"
#include "json.h"
#include "log.h"
#include "md5.h"
#include "trace.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void lock(SkinSession *s)
{
    EnterCriticalSection(&s->cs);
}

static void unlock(SkinSession *s)
{
    LeaveCriticalSection(&s->cs);
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    size_t n = src != NULL ? strlen(src) : 0;
    if (cap == 0) {
        return;
    }
    if (n >= cap) {
        n = cap - 1;
    }
    if (n > 0) {
        memcpy(dst, src, n);
    }
    dst[n] = 0;
}

/* JSON string escaping for the credentials we send. */
static void json_escape(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    size_t i;
    if (cap == 0) {
        return;
    }
    for (i = 0; in != NULL && in[i] != 0 && o + 7 < cap; ++i) {
        unsigned char c = (unsigned char)in[i];
        switch (c) {
        case '"':
            out[o++] = '\\';
            out[o++] = '"';
            break;
        case '\\':
            out[o++] = '\\';
            out[o++] = '\\';
            break;
        case '\n':
            out[o++] = '\\';
            out[o++] = 'n';
            break;
        case '\r':
            out[o++] = '\\';
            out[o++] = 'r';
            break;
        case '\t':
            out[o++] = '\\';
            out[o++] = 't';
            break;
        default:
            if (c < 0x20) {
                _snprintf(out + o, cap - o, "\\u%04x", c);
                o += 6;
            } else {
                out[o++] = (char)c;
            }
            break;
        }
    }
    out[o] = 0;
}

/* Splits user input into host + base path, defaulting to /api/yggdrasil. */
bool skin_parse_site(const char *raw, char *host, size_t host_cap, char *base, size_t base_cap)
{
    char tmp[256];
    const char *p = raw;
    const char *slash;

    copy_str(tmp, sizeof(tmp), raw);
    /* trim spaces */
    while (*p == ' ') {
        ++p;
    }
    if (_strnicmp(p, "https://", 8) == 0) {
        p += 8;
    } else if (_strnicmp(p, "http://", 7) == 0) {
        /* plain http is refused: credentials must not travel in clear text */
        return false;
    }
    slash = strchr(p, '/');
    if (slash == NULL) {
        copy_str(host, host_cap, p);
        copy_str(base, base_cap, "/api/yggdrasil");
    } else {
        size_t n = (size_t)(slash - p);
        if (n >= host_cap) {
            n = host_cap - 1;
        }
        memcpy(host, p, n);
        host[n] = 0;
        copy_str(base, base_cap, slash);
    }
    /* strip a trailing slash from the base */
    {
        size_t n = strlen(base);
        while (n > 0 && base[n - 1] == '/') {
            base[--n] = 0;
        }
    }
    if (host[0] == 0) {
        return false;
    }
    if (base[0] == 0) {
        copy_str(base, base_cap, "/api/yggdrasil");
    } else if (strstr(base, "yggdrasil") == NULL && strstr(base, "authserver") == NULL) {
        size_t n = strlen(base);
        _snprintf(base + n, base_cap - n, "/api/yggdrasil");
        base[base_cap - 1] = 0;
    }
    return true;
}

static void set_error(SkinSession *s, const char *msg)
{
    lock(s);
    s->phase = SKIN_FAILED;
    copy_str(s->error, sizeof(s->error), msg);
    unlock(s);
    mc_logf("skin: failed: %s", msg != NULL ? msg : "?");
    trace_add("[skin] 失败: %s", msg != NULL ? msg : "?");
}

static bool do_auth(SkinSession *s)
{
    char host[192];
    char base[160];
    wchar_t whist[192];
    wchar_t wpath[256];
    char body[1024];
    char user[256];
    char pass[256];
    HttpResult r;

    lock(s);
    copy_str(host, sizeof(host), s->host);
    copy_str(user, sizeof(user), s->user);
    copy_str(pass, sizeof(pass), s->pass);
    unlock(s);

    if (!skin_parse_site(host, host, sizeof(host), base, sizeof(base))) {
        set_error(s, "站点地址无效（只支持 https://）");
        return false;
    }

    MultiByteToWideChar(CP_UTF8, 0, host, -1, whist, 192);
    {
        char path[256];
        _snprintf(path, sizeof(path), "%s/authserver/authenticate", base);
        path[sizeof(path) - 1] = 0;
        MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 256);
    }

    {
        char eu[256];
        char ep[256];
        json_escape(user, eu, sizeof(eu));
        json_escape(pass, ep, sizeof(ep));
        _snprintf(body, sizeof(body),
                  "{\"agent\":{\"name\":\"Minecraft\",\"version\":1},"
                  "\"username\":\"%s\",\"password\":\"%s\",\"requestUser\":false}",
                  eu, ep);
        body[sizeof(body) - 1] = 0;
    }

    trace_add("[skin] 登录 %s", host);
    memset(&r, 0, sizeof(r));
    if (!http_post(whist, wpath, "application/json", body, strlen(body), NULL, &r)) {
        set_error(s, r.error[0] != 0 ? r.error : "无法连接皮肤站");
        http_free(&r);
        return false;
    }
    if (r.status != 200) {
        char msg[640];
        char detail[300];
        detail[0] = 0;
        if (!json_string(r.body, "errorMessage", detail, sizeof(detail))) {
            json_string(r.body, "error_description", detail, sizeof(detail));
        }
        if (detail[0] == 0) {
            _snprintf(detail, sizeof(detail), "HTTP %d", r.status);
        }
        _snprintf(msg, sizeof(msg), "皮肤站拒绝登录：%s", detail);
        msg[sizeof(msg) - 1] = 0;
        set_error(s, msg);
        http_free(&r);
        return false;
    }

    {
        char token[2048];
        char name[64];
        char dashed[64];
        char err[512];

        if (!skin_parse_auth(r.body, name, sizeof(name), dashed, sizeof(dashed), token,
                             sizeof(token), err, sizeof(err))) {
            set_error(s, err[0] != 0 ? err : "皮肤站返回无法解析");
            http_free(&r);
            return false;
        }
        lock(s);
        copy_str(s->token, sizeof(s->token), token);
        copy_str(s->username, sizeof(s->username), name);
        copy_str(s->uuid, sizeof(s->uuid), dashed);
        s->phase = SKIN_SUCCESS;
        unlock(s);
        mc_logf("skin: ok user=%s uuid=%s", name, dashed);
        trace_add("[skin] 成功：%s（%s）", name, dashed);
    }
    http_free(&r);
    return true;
}

static DWORD WINAPI skin_worker(LPVOID param)
{
    SkinSession *s = (SkinSession *)param;
    if (!do_auth(s) && s->phase == SKIN_RUNNING) {
        set_error(s, "登录中断");
    }
    lock(s);
    s->running = false;
    unlock(s);
    return 0;
}

void skin_init(SkinSession *s)
{
    memset(s, 0, sizeof(*s));
    InitializeCriticalSection(&s->cs);
    s->inited = true;
    s->phase = SKIN_IDLE;
}

void skin_shutdown(SkinSession *s)
{
    if (!s->inited) {
        return;
    }
    skin_cancel(s);
    if (s->thread != NULL) {
        WaitForSingleObject(s->thread, 3000);
        CloseHandle(s->thread);
        s->thread = NULL;
    }
    DeleteCriticalSection(&s->cs);
    s->inited = false;
}

bool skin_begin(SkinSession *s, const char *host, const char *user, const char *pass)
{
    if (!s->inited) {
        return false;
    }
    lock(s);
    if (s->running) {
        unlock(s);
        return false;
    }
    s->running = true;
    InterlockedExchange(&s->cancel, 0);
    s->phase = SKIN_RUNNING;
    copy_str(s->host, sizeof(s->host), host);
    copy_str(s->user, sizeof(s->user), user);
    copy_str(s->pass, sizeof(s->pass), pass);
    s->username[0] = 0;
    s->uuid[0] = 0;
    s->token[0] = 0;
    s->error[0] = 0;
    if (s->thread != NULL) {
        CloseHandle(s->thread);
        s->thread = NULL;
    }
    unlock(s);

    s->thread = CreateThread(NULL, 0, skin_worker, s, 0, NULL);
    if (s->thread == NULL) {
        lock(s);
        s->running = false;
        s->phase = SKIN_FAILED;
        copy_str(s->error, sizeof(s->error), "无法创建登录线程");
        unlock(s);
        return false;
    }
    return true;
}

void skin_cancel(SkinSession *s)
{
    if (!s->inited) {
        return;
    }
    InterlockedExchange(&s->cancel, 1);
    lock(s);
    if (s->phase == SKIN_RUNNING) {
        s->phase = SKIN_FAILED;
        copy_str(s->error, sizeof(s->error), "已取消");
    }
    unlock(s);
}

void skin_snapshot(SkinSession *s, SkinSnapshot *out)
{
    memset(out, 0, sizeof(*out));
    if (!s->inited) {
        return;
    }
    lock(s);
    out->phase = s->phase;
    copy_str(out->username, sizeof(out->username), s->username);
    copy_str(out->uuid, sizeof(out->uuid), s->uuid);
    copy_str(out->token, sizeof(out->token), s->token);
    copy_str(out->error, sizeof(out->error), s->error);
    unlock(s);
}

bool skin_parse_auth(const char *json, char *user, size_t user_cap, char *uuid, size_t uuid_cap,
                     char *token, size_t token_cap, char *error, size_t error_cap)
{
    char name[64];
    char id[64];
    char tok[2048];
    char dashed[64];
    const char *sel;

    if (user == NULL || uuid == NULL || token == NULL) {
        return false;
    }
    user[0] = 0;
    uuid[0] = 0;
    token[0] = 0;
    if (error != NULL && error_cap > 0) {
        error[0] = 0;
    }
    if (json == NULL) {
        return false;
    }

    if (!json_string(json, "accessToken", tok, sizeof(tok)) || tok[0] == 0) {
        char detail[300];
        detail[0] = 0;
        if (!json_string(json, "errorMessage", detail, sizeof(detail)) &&
            !json_string(json, "error_description", detail, sizeof(detail)) &&
            !json_string(json, "error", detail, sizeof(detail))) {
            detail[0] = 0;
        }
        if (error != NULL && error_cap > 0) {
            copy_str(error, error_cap, detail[0] != 0 ? detail : "皮肤站返回里没有 accessToken");
        }
        return false;
    }

    /* selectedProfile is the authoritative profile; availableProfiles[0] holds
     * the same values, so scanning from selectedProfile (or the whole body as a
     * fallback) is enough. */
    sel = strstr(json, "\"selectedProfile\"");
    name[0] = 0;
    id[0] = 0;
    json_string(sel != NULL ? sel : json, "name", name, sizeof(name));
    json_string(sel != NULL ? sel : json, "id", id, sizeof(id));
    if (name[0] == 0) {
        if (error != NULL && error_cap > 0) {
            copy_str(error, error_cap, "皮肤站返回里没有玩家名");
        }
        return false;
    }
    uuid_dashify(id, dashed, sizeof(dashed));
    copy_str(user, user_cap, name);
    copy_str(uuid, uuid_cap, dashed);
    copy_str(token, token_cap, tok);
    return true;
}
