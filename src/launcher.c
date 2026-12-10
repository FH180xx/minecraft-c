#include "launcher.h"

#include <stdio.h>
#include <string.h>

static bool is_flag(const char *t)
{
    return t != NULL && t[0] == '-' && strlen(t) > 1;
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    size_t n;
    if (cap == 0) {
        return;
    }
    if (src == NULL) {
        src = "";
    }
    n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

static void set_first(char *dst, size_t cap, bool *has, const char *value)
{
    if (*has) {
        return;
    }
    copy_str(dst, cap, value);
    *has = true;
}

void launcher_parse(LoginInfo *li, int argc, char **argv)
{
    int i;

    memset(li, 0, sizeof(*li));
    li->arg_count = argc > 0 ? argc - 1 : 0;

    for (i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        const char *key;
        int j;

        if (!is_flag(arg)) {
            continue;
        }
        key = arg;
        while (*key == '-') {
            ++key;
        }
        /* Options that belong to the shell, not to the login message. */
        if (strcmp(key, "full") == 0) {
            li->full_token = true;
            continue;
        }
        if (strcmp(key, "screenshot") == 0 || strcmp(key, "frames") == 0 ||
            strcmp(key, "width") == 0 || strcmp(key, "height") == 0 ||
            strcmp(key, "pointer") == 0 || strcmp(key, "dialog") == 0 ||
            strcmp(key, "selftest") == 0 || strcmp(key, "focus") == 0 ||
            strcmp(key, "login") == 0 || strcmp(key, "login-mode") == 0 ||
            strcmp(key, "trace") == 0 || strcmp(key, "fake-code") == 0 ||
            strcmp(key, "msa-probe") == 0 || strcmp(key, "fake-account") == 0 || strcmp(key, "fake-error") == 0 || strcmp(key, "settings") == 0 ||
            strcmp(key, "dev-warning") == 0 || strcmp(key, "dev-mode") == 0 ||
            strcmp(key, "help") == 0 || strcmp(key, "h") == 0) {
            j = i + 1;
            while (j < argc && !is_flag(argv[j])) {
                ++j;
            }
            i = j - 1;
            continue;
        }

        j = i + 1;
        while (j < argc && !is_flag(argv[j])) {
            const char *v = argv[j];
            if (strcmp(key, "username") == 0) {
                set_first(li->username, sizeof(li->username), &li->has_username, v);
            } else if (strcmp(key, "uuid") == 0) {
                set_first(li->uuid, sizeof(li->uuid), &li->has_uuid, v);
            } else if (strcmp(key, "accessToken") == 0) {
                set_first(li->access_token, sizeof(li->access_token), &li->has_token, v);
            } else if (strcmp(key, "userType") == 0) {
                set_first(li->user_type, sizeof(li->user_type), &li->has_user_type, v);
            } else if (strcmp(key, "xuid") == 0) {
                set_first(li->xuid, sizeof(li->xuid), &li->has_xuid, v);
            } else if (strcmp(key, "clientId") == 0) {
                set_first(li->client_id, sizeof(li->client_id), &li->has_client_id, v);
            } else if (strcmp(key, "full") == 0) {
                li->full_token = true;
            }
            ++j;
        }
        i = j - 1;
    }

    li->token_equals_uuid =
        li->has_token && li->has_uuid && _stricmp(li->access_token, li->uuid) == 0;

    if (!li->has_username) {
        copy_str(li->username, sizeof(li->username), "Player");
    }
}

LoginKind launcher_kind(const LoginInfo *li)
{
    if (!li->has_username && !li->has_uuid && !li->has_token && !li->has_user_type) {
        return LOGIN_GUEST;
    }
    if (!li->has_user_type) {
        return LOGIN_LEGACY;
    }
    if (_stricmp(li->user_type, "msa") == 0) {
        return LOGIN_MSA;
    }
    if (_stricmp(li->user_type, "mojang") == 0) {
        return LOGIN_MOJANG;
    }
    if (_stricmp(li->user_type, "legacy") == 0) {
        return LOGIN_LEGACY;
    }
    return LOGIN_OTHER;
}

const char *launcher_kind_name(const LoginInfo *li)
{
    switch (launcher_kind(li)) {
    case LOGIN_MSA:
        return "微软账户";
    case LOGIN_MOJANG:
        return "Mojang 账户";
    case LOGIN_LEGACY:
        return "离线登录";
    case LOGIN_OTHER:
        return "第三方登录";
    default:
        return "访客玩家";
    }
}

const char *launcher_kind_subtitle(const LoginInfo *li)
{
    switch (launcher_kind(li)) {
    case LOGIN_MSA:
        return "Xbox Live 令牌";
    case LOGIN_MOJANG:
        return "旧版 Mojang 令牌";
    case LOGIN_LEGACY:
        return li->token_equals_uuid ? "accessToken = UUID" : "启动器替代令牌";
    case LOGIN_OTHER:
        return "自定义 userType";
    default:
        return "未收到启动参数";
    }
}

const char *launcher_tag(const LoginInfo *li)
{
    switch (launcher_kind(li)) {
    case LOGIN_MSA:
    case LOGIN_MOJANG:
        return "正版";
    case LOGIN_LEGACY:
        return "离线";
    case LOGIN_OTHER:
        return "自定义";
    default:
        return "访客";
    }
}

void secret_mask(const char *value, char *out, size_t cap)
{
    size_t n;
    if (cap == 0) {
        return;
    }
    if (value == NULL || value[0] == 0) {
        copy_str(out, cap, "（未提供）");
        return;
    }
    n = strlen(value);
    if (n <= 2) {
        /* too short to reveal anything: two characters would be the whole thing */
        copy_str(out, cap, "••");
        return;
    }
    /* tokens and UUIDs are ASCII, so byte-wise is safe here */
    _snprintf(out, cap, "%c…%c", value[0], value[n - 1]);
    out[cap - 1] = 0;
}

void launcher_token_masked(const LoginInfo *li, char *out, size_t cap)
{
    if (!li->has_token) {
        copy_str(out, cap, "（未提供）");
        return;
    }
    /* no bypass: the full token only ever goes to the developer log */
    secret_mask(li->access_token, out, cap);
}

void launcher_uuid_masked(const LoginInfo *li, char *out, size_t cap)
{
    if (!li->has_uuid) {
        copy_str(out, cap, "（未提供）");
        return;
    }
    secret_mask(li->uuid, out, cap);
}

void launcher_report(const LoginInfo *li, char *out, size_t cap)
{
    char token[1100];
    char uuid[1100];
    char xuid[1100];
    char line[512];
    int used = 0;

    launcher_token_masked(li, token, sizeof(token));
    launcher_uuid_masked(li, uuid, sizeof(uuid));
    if (li->has_xuid) {
        secret_mask(li->xuid, xuid, sizeof(xuid));
    } else {
        copy_str(xuid, sizeof(xuid), "（未提供）");
    }
    out[0] = 0;

#define APPEND(...)                                                                  \
    do {                                                                             \
        int n = _snprintf(line, sizeof(line), __VA_ARGS__);                          \
        if (n < 0) {                                                                 \
            n = (int)sizeof(line) - 1;                                               \
        }                                                                            \
        if (used + n < (int)cap - 2) {                                               \
            memcpy(out + used, line, (size_t)n);                                     \
            used += n;                                                               \
            out[used] = 0;                                                           \
        }                                                                            \
    } while (0)

    APPEND("===== MinecraftC : 启动器登录消息 =====\n");
    APPEND("参数数量   : %d\n", li->arg_count);
    APPEND("用户名     : %s\n", li->has_username ? li->username : "Player");
    APPEND("UUID       : %s\n", uuid);
    APPEND("登录方式   : %s（%s）\n", launcher_kind_name(li),
           li->has_user_type ? li->user_type : "无 userType");
    APPEND("访问令牌   : %s\n", token);
    APPEND("XUID       : %s\n", xuid);
    APPEND("客户端 ID  : %s\n", li->has_client_id ? li->client_id : "（未提供）");
    APPEND("\n----- 判定 -----\n");
    if (!li->has_user_type) {
        APPEND("未收到 --userType，通常是离线实例；此时访问令牌由启动器代替。\n");
    } else if (_stricmp(li->user_type, "msa") == 0) {
        APPEND("userType = msa -> 微软账户（令牌由 Xbox Live + XSTS 颁发）。\n");
    } else if (_stricmp(li->user_type, "mojang") == 0) {
        APPEND("userType = mojang -> 旧版 Mojang 账户。\n");
    } else if (_stricmp(li->user_type, "legacy") == 0) {
        APPEND("userType = legacy -> 离线 / 第三方登录。\n");
    } else {
        APPEND("userType = %s\n", li->user_type);
    }
    if (li->token_equals_uuid) {
        APPEND("accessToken == uuid -> 离线登录（启动器用 UUID 顶替了令牌）。\n");
    }
    if (li->has_uuid) {
        APPEND("uuid 长度为 32（不含连字符）：%s\n", strlen(li->uuid) == 32 ? "是" : "否");
    }
    APPEND("\n----- 一行摘要 -----\n");
    APPEND("LOGIN username=%s uuid=%s userType=%s accessToken=%s\n",
           li->has_username ? li->username : "", uuid,
           li->has_user_type ? li->user_type : "", token);
#undef APPEND
}
