/*
 * servers.h - the multiplayer server list.
 *
 * Entries are stored in "servers.txt" next to the executable (one per line:
 * name|host|port). Pinging happens on a worker thread, one server at a time, so
 * the UI never blocks; the list keeps its own loader/editor and the screen only
 * reads snapshots.
 */
#ifndef MC_SERVERS_H
#define MC_SERVERS_H

#include <windows.h>

#include <stdbool.h>

#include "net.h"

#define SERVERS_MAX 48

enum { SRV_IDLE = 0, SRV_PINGING, SRV_OK, SRV_FAIL };

typedef struct {
    char name[64];
    char host[NET_HOST_MAX];
    unsigned short port;
    int state;
    NetPing ping;
} ServerEntry;

typedef struct {
    CRITICAL_SECTION cs;
    ServerEntry list[SERVERS_MAX];
    int count;
    int selected;
    bool threading;
    HANDLE thread;
    volatile LONG cancel;
    char path[512];
} Servers;

void servers_init(Servers *sv, const char *exe_dir);
void servers_shutdown(Servers *sv);

int servers_add(Servers *sv, const char *name, const char *host, unsigned short port);
void servers_edit(Servers *sv, int idx, const char *name, const char *host, unsigned short port);
void servers_remove(Servers *sv, int idx);

void servers_save(Servers *sv);
void servers_ping_all(Servers *sv);

/* Copies one entry (thread-safe). Returns false when the index is invalid. */
bool servers_get(Servers *sv, int idx, ServerEntry *out);
int servers_count(Servers *sv);
bool servers_select(Servers *sv, int idx);
int servers_selected(Servers *sv);

#endif /* MC_SERVERS_H */
