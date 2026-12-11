#include "credentials.h"

#include "log.h"
#include "trace.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <dpapi.h>

#define CRED_MAGIC "MCCRED01"
#define CRED_MAGIC_LEN 8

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

/* Extra entropy ties the blob to this program, so another app cannot simply ask
 * DPAPI to decrypt a stolen file. */
static DATA_BLOB entropy_blob(void)
{
    static const char tag[] = "MinecraftC/credentials/v1";
    DATA_BLOB b;
    b.pbData = (BYTE *)tag;
    b.cbData = (DWORD)strlen(tag);
    return b;
}

static bool cred_protect(const void *plain, size_t len, unsigned char **out, size_t *out_len)
{
    DATA_BLOB in;
    DATA_BLOB ent = entropy_blob();
    DATA_BLOB res;

    in.pbData = (BYTE *)plain;
    in.cbData = (DWORD)len;
    memset(&res, 0, sizeof(res));
    if (!CryptProtectData(&in, L"MinecraftC account", &ent, NULL, NULL,
                          CRYPTPROTECT_UI_FORBIDDEN, &res)) {
        return false;
    }
    *out = (unsigned char *)malloc(res.cbData);
    if (*out == NULL) {
        LocalFree(res.pbData);
        return false;
    }
    memcpy(*out, res.pbData, res.cbData);
    *out_len = res.cbData;
    SecureZeroMemory(res.pbData, res.cbData);
    LocalFree(res.pbData);
    return true;
}

static bool cred_unprotect(const void *blob, size_t len, unsigned char **out, size_t *out_len)
{
    DATA_BLOB in;
    DATA_BLOB ent = entropy_blob();
    DATA_BLOB res;

    in.pbData = (BYTE *)blob;
    in.cbData = (DWORD)len;
    memset(&res, 0, sizeof(res));
    if (!CryptUnprotectData(&in, NULL, &ent, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &res)) {
        return false;
    }
    *out = (unsigned char *)malloc(res.cbData + 1);
    if (*out == NULL) {
        LocalFree(res.pbData);
        return false;
    }
    memcpy(*out, res.pbData, res.cbData);
    (*out)[res.cbData] = 0;
    *out_len = res.cbData;
    SecureZeroMemory(res.pbData, res.cbData);
    LocalFree(res.pbData);
    return true;
}

void cred_default_path(const char *exe_dir, char *out, size_t cap)
{
    _snprintf(out, cap, "%s\\credentials.bin", exe_dir != NULL ? exe_dir : ".");
    if (cap > 0) {
        out[cap - 1] = 0;
    }
}

/* Blob layout (before encryption): magic, then NUL-separated key/value lines. */
static size_t pack(const Credentials *c, char *buf, size_t cap)
{
    size_t used = 0;
    int n;
    n = _snprintf(buf, cap, "%s\nversion=%d\nsource=%d\nusername=%s\nuuid=%s\nxuid=%s\nsite=%s\ntoken=%s\nrefresh=%s\n",
                  CRED_MAGIC, c->version, c->source, c->username, c->uuid, c->xuid, c->site,
                  c->token, c->refresh);
    if (n < 0) {
        return 0;
    }
    used = (size_t)n < cap ? (size_t)n : cap - 1;
    return used;
}

static const char *field(const char *blob, const char *key, char *out, size_t cap)
{
    char pattern[64];
    const char *p;
    const char *nl;
    _snprintf(pattern, sizeof(pattern), "%s=", key);
    pattern[sizeof(pattern) - 1] = 0;
    p = strstr(blob, pattern);
    if (p == NULL) {
        return NULL;
    }
    p += strlen(pattern);
    nl = strchr(p, '\n');
    if (nl != NULL) {
        size_t n = (size_t)(nl - p);
        if (n >= cap) {
            n = cap - 1;
        }
        memcpy(out, p, n);
        out[n] = 0;
    } else {
        copy_str(out, cap, p);
    }
    return out;
}

bool cred_save(const char *path, const Credentials *c)
{
    char plain[8192];
    size_t plain_len;
    unsigned char *enc = NULL;
    size_t enc_len = 0;
    FILE *f;
    bool ok = false;

    plain_len = pack(c, plain, sizeof(plain));
    if (plain_len == 0) {
        return false;
    }
    if (!cred_protect(plain, plain_len, &enc, &enc_len)) {
        mc_logf("cred: CryptProtectData failed (%lu)", (unsigned long)GetLastError());
        trace_add("[cred] 加密失败，未保存");
        SecureZeroMemory(plain, sizeof(plain));
        return false;
    }
    SecureZeroMemory(plain, sizeof(plain));

    f = fopen(path, "wb");
    if (f != NULL) {
        ok = fwrite(enc, 1, enc_len, f) == enc_len;
        fclose(f);
    }
    SecureZeroMemory(enc, enc_len);
    free(enc);
    if (ok) {
        mc_logf("cred: saved %u bytes to %s", (unsigned)enc_len, path);
        trace_add("[cred] 已加密保存登录凭证（%u 字节）", (unsigned)enc_len);
    } else {
        mc_logf("cred: cannot write %s", path);
    }
    return ok;
}

bool cred_load(const char *path, Credentials *c)
{
    FILE *f;
    long size;
    unsigned char *blob = NULL;
    unsigned char *plain = NULL;
    size_t plain_len = 0;
    bool ok = false;

    memset(c, 0, sizeof(*c));
    f = fopen(path, "rb");
    if (f == NULL) {
        return false;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0 || size > 65536) {
        fclose(f);
        return false;
    }
    blob = (unsigned char *)malloc((size_t)size);
    if (blob == NULL) {
        fclose(f);
        return false;
    }
    if (fread(blob, 1, (size_t)size, f) != (size_t)size) {
        free(blob);
        fclose(f);
        return false;
    }
    fclose(f);

    if (cred_unprotect(blob, (size_t)size, &plain, &plain_len) &&
        plain_len > CRED_MAGIC_LEN && memcmp(plain, CRED_MAGIC, CRED_MAGIC_LEN) == 0) {
        char *text = (char *)plain;
        char tmp[2048];
        c->version = 1;
        if (field(text, "version", tmp, sizeof(tmp)) != NULL) {
            c->version = atoi(tmp);
        }
        if (field(text, "source", tmp, sizeof(tmp)) != NULL) {
            c->source = atoi(tmp);
        }
        field(text, "username", c->username, sizeof(c->username));
        field(text, "uuid", c->uuid, sizeof(c->uuid));
        field(text, "xuid", c->xuid, sizeof(c->xuid));
        field(text, "site", c->site, sizeof(c->site));
        field(text, "token", c->token, sizeof(c->token));
        field(text, "refresh", c->refresh, sizeof(c->refresh));
        ok = c->username[0] != 0;
        mc_logf("cred: loaded account %s (source %d)", c->username, c->source);
        trace_add("[cred] 已解密读取登录凭证：%s", c->username);
    } else {
        mc_logf("cred: cannot decrypt %s (different user or corrupt)", path);
        trace_add("[cred] 解密失败：文件不属于当前用户或已损坏");
    }
    if (plain != NULL) {
        SecureZeroMemory(plain, plain_len);
        free(plain);
    }
    free(blob);
    return ok;
}

void cred_clear(const char *path)
{
    if (path == NULL) {
        return;
    }
    DeleteFileA(path);
    mc_logf("cred: removed %s", path);
    trace_add("[cred] 已删除本地登录凭证");
}

bool cred_exists(const char *path)
{
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}
