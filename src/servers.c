#include "servers.h"

#include "log.h"
#include "trace.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static void lock(Servers *sv)
{
    EnterCriticalSection(&sv->cs);
}

static void unlock(Servers *sv)
{
    LeaveCriticalSection(&sv->cs);
}

void servers_init(Servers *sv, const char *exe_dir)
{
    char line[512];
    FILE *f;

    memset(sv, 0, sizeof(*sv));
    InitializeCriticalSection(&sv->cs);
    sv->selected = 0;

    /* servers.txt sits next to the executable (UTF-8, name|host|port) */
    _snprintf(sv->path, sizeof(sv->path), "%s\\servers.txt", exe_dir != NULL ? exe_dir : ".");
    sv->path[sizeof(sv->path) - 1] = 0;

    f = fopen(sv->path, "rb");
    if (f == NULL) {
        /* first run: a couple of well-known public servers as examples */
        servers_add(sv, "Hypixel", "mc.hypixel.net", 25565);
        servers_add(sv, "本地服务器", "127.0.0.1", 25565);
        servers_save(sv);
        return;
    }
    while (fgets(line, sizeof(line), f) != NULL && sv->count < SERVERS_MAX) {
        char *bar1;
        char *bar2;
        ServerEntry *e;
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
            line[--n] = 0;
        }
        if (line[0] == 0 || line[0] == '#') {
            continue;
        }
        bar1 = strchr(line, '|');
        if (bar1 == NULL) {
            continue;
        }
        *bar1 = 0;
        bar2 = strchr(bar1 + 1, '|');
        if (bar2 == NULL) {
            continue;
        }
        *bar2 = 0;
        e = &sv->list[sv->count];
        copy_str(e->name, sizeof(e->name), line);
        copy_str(e->host, sizeof(e->host), bar1 + 1);
        e->port = (unsigned short)atoi(bar2 + 1);
        if (e->port == 0) {
            e->port = 25565;
        }
        if (e->name[0] == 0) {
            copy_str(e->name, sizeof(e->name), e->host);
        }
        e->state = SRV_IDLE;
        sv->count++;
    }
    fclose(f);
    mc_logf("servers: loaded %d entries from %s", sv->count, sv->path);
}

void servers_shutdown(Servers *sv)
{
    InterlockedExchange(&sv->cancel, 1);
    if (sv->thread != NULL) {
        WaitForSingleObject(sv->thread, 4000);
        CloseHandle(sv->thread);
        sv->thread = NULL;
    }
    DeleteCriticalSection(&sv->cs);
}

int servers_add(Servers *sv, const char *name, const char *host, unsigned short port)
{
    ServerEntry *e;
    if (sv->count >= SERVERS_MAX || host == NULL || host[0] == 0) {
        return -1;
    }
    lock(sv);
    e = &sv->list[sv->count];
    memset(e, 0, sizeof(*e));
    copy_str(e->name, sizeof(e->name), name != NULL && name[0] != 0 ? name : host);
    copy_str(e->host, sizeof(e->host), host);
    e->port = port != 0 ? port : 25565;
    e->state = SRV_IDLE;
    sv->selected = sv->count;
    sv->count++;
    unlock(sv);
    trace_add("[srv] 添加 %s -> %s:%u", e->name, e->host, (unsigned)e->port);
    mc_logf("servers: added %s:%u", host, (unsigned)port);
    return sv->count - 1;
}

void servers_edit(Servers *sv, int idx, const char *name, const char *host, unsigned short port)
{
    if (idx < 0) {
        return;
    }
    lock(sv);
    if (idx < sv->count) {
        ServerEntry *e = &sv->list[idx];
        copy_str(e->name, sizeof(e->name), name != NULL && name[0] != 0 ? name : e->name);
        if (host != NULL && host[0] != 0) {
            copy_str(e->host, sizeof(e->host), host);
        }
        if (port != 0) {
            e->port = port;
        }
        e->state = SRV_IDLE;
        memset(&e->ping, 0, sizeof(e->ping));
    }
    unlock(sv);
    trace_add("[srv] 编辑 #%d", idx);
}

void servers_remove(Servers *sv, int idx)
{
    int i;
    lock(sv);
    if (idx >= 0 && idx < sv->count) {
        for (i = idx; i + 1 < sv->count; ++i) {
            sv->list[i] = sv->list[i + 1];
        }
        sv->count--;
        if (sv->selected >= sv->count) {
            sv->selected = sv->count - 1;
        }
        if (sv->selected < 0) {
            sv->selected = 0;
        }
    }
    unlock(sv);
    trace_add("[srv] 删除 #%d", idx);
}

void servers_save(Servers *sv)
{
    FILE *f;
    int i;
    lock(sv);
    f = fopen(sv->path, "wb");
    if (f == NULL) {
        unlock(sv);
        mc_logf("servers: cannot write %s", sv->path);
        return;
    }
    fprintf(f, "# MinecraftC 服务器列表: 名称|地址|端口\n");
    for (i = 0; i < sv->count; ++i) {
        fprintf(f, "%s|%s|%u\n", sv->list[i].name, sv->list[i].host,
                (unsigned)sv->list[i].port);
    }
    fclose(f);
    unlock(sv);
}

static DWORD WINAPI ping_thread(LPVOID param)
{
    Servers *sv = (Servers *)param;
    int i;
    int total;
    lock(sv);
    total = sv->count;
    for (i = 0; i < total; ++i) {
        sv->list[i].state = SRV_PINGING;
    }
    unlock(sv);
    trace_add("[srv] 开始探测 %d 个服务器", total);

    for (i = 0; i < total; ++i) {
        char host[NET_HOST_MAX];
        unsigned short port;
        NetPing p;
        if (InterlockedCompareExchange(&sv->cancel, 1, 1) == 1) {
            break;
        }
        lock(sv);
        if (i >= sv->count) {
            unlock(sv);
            break;
        }
        copy_str(host, sizeof(host), sv->list[i].host);
        port = sv->list[i].port;
        unlock(sv);

        trace_add("[srv] 探测 %s:%u", host, (unsigned)port);
        net_ping(host, port, 4000, &p);

        lock(sv);
        if (i < sv->count) {
            sv->list[i].ping = p;
            sv->list[i].state = p.ok ? SRV_OK : SRV_FAIL;
        }
        unlock(sv);
    }
    trace_add("[srv] 探测结束");
    lock(sv);
    sv->threading = false;
    unlock(sv);
    return 0;
}

void servers_ping_all(Servers *sv)
{
    lock(sv);
    if (sv->threading) {
        unlock(sv);
        return;
    }
    if (sv->count == 0) {
        unlock(sv);
        return;
    }
    sv->threading = true;
    InterlockedExchange(&sv->cancel, 0);
    if (sv->thread != NULL) {
        CloseHandle(sv->thread);
        sv->thread = NULL;
    }
    unlock(sv);
    sv->thread = CreateThread(NULL, 0, ping_thread, sv, 0, NULL);
    if (sv->thread == NULL) {
        lock(sv);
        sv->threading = false;
        unlock(sv);
        mc_logf("servers: cannot start ping thread");
    }
}

bool servers_get(Servers *sv, int idx, ServerEntry *out)
{
    bool ok = false;
    lock(sv);
    if (idx >= 0 && idx < sv->count) {
        *out = sv->list[idx];
        ok = true;
    }
    unlock(sv);
    return ok;
}

int servers_count(Servers *sv)
{
    int n;
    lock(sv);
    n = sv->count;
    unlock(sv);
    return n;
}

bool servers_select(Servers *sv, int idx)
{
    bool ok;
    lock(sv);
    ok = idx >= 0 && idx < sv->count;
    if (ok) {
        sv->selected = idx;
    }
    unlock(sv);
    return ok;
}

int servers_selected(Servers *sv)
{
    int i;
    lock(sv);
    i = sv->selected;
    unlock(sv);
    return i;
}
