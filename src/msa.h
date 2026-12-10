/*
 * msa.h - Microsoft account login over the OAuth 2.0 device-code flow
 * (the same idea launchers use), then Xbox Live -> XSTS -> Minecraft services.
 *
 * Everything network-bound runs on a worker thread; the UI reads snapshots.
 * Tokens live only in memory -- nothing is written to disk.
 */
#ifndef MC_MSA_H
#define MC_MSA_H

#include <windows.h>

#include <stdbool.h>
#include <stddef.h>

#include "http.h"

typedef enum {
    MSA_IDLE = 0,
    MSA_REQUESTING,  /* asking Microsoft for a device code */
    MSA_WAITING,     /* code shown, waiting for the user in the browser */
    MSA_SIGNING_IN,  /* Microsoft ok, trading the token for Minecraft */
    MSA_SUCCESS,
    MSA_FAILED,
    MSA_CANCELLED
} MsaPhase;

#define MSA_TOKEN_MAX 8192
#define MSA_UUID_MAX 64
#define MSA_NAME_MAX 64

typedef struct {
    CRITICAL_SECTION cs;
    bool inited;
    HANDLE thread;
    bool running;
    volatile LONG cancel;

    MsaPhase phase;
    char user_code[32];
    char verify_uri[256];
    int interval;   /* seconds between polls */
    int expires_in; /* seconds until the code expires */
    ULONGLONG deadline_ms;
    int polls;
    char device_code[2048];

    char msa_token[MSA_TOKEN_MAX];
    char mc_token[MSA_TOKEN_MAX];
    char username[MSA_NAME_MAX];
    char uuid[MSA_UUID_MAX];
    char xuid[64];

    char error[512];
    char step[96];
} MsaSession;

typedef struct {
    MsaPhase phase;
    char user_code[32];
    char verify_uri[256];
    int seconds_left;
    int polls;
    char username[MSA_NAME_MAX];
    char uuid[MSA_UUID_MAX];
    char mc_token[MSA_TOKEN_MAX];
    char error[512];
    char step[96];
} MsaSnapshot;

void msa_init(MsaSession *s);
void msa_shutdown(MsaSession *s);
/* Starts the flow (no-op when one is already running). */
bool msa_begin(MsaSession *s);
void msa_cancel(MsaSession *s);
void msa_snapshot(MsaSession *s, MsaSnapshot *out);
/* Screenshot/demo helper: fabricates a waiting session without any network. */
void msa_debug_seed(MsaSession *s, const char *code, const char *uri);
/* Screenshot helper: pretend the last attempt failed with this message. */
void msa_debug_seed_error(MsaSession *s, const char *msg);
const char *msa_phase_text(MsaPhase p);
/* Opens the default browser; false when the shell refused (see mc.log). */
bool msa_open_url(const char *utf8_url);

/* ---------------------------------------------------------------- testing
 * The transport is swappable so tools/msa_test.c can drive the whole flow --
 * device code, polling, Xbox Live, XSTS, Minecraft services, profile -- with
 * canned responses, no network involved. */
typedef struct {
    bool (*post)(const wchar_t *host, const wchar_t *path, const char *content_type,
                 const char *body, size_t body_len, const wchar_t *extra_headers,
                 HttpResult *out);
    bool (*get)(const wchar_t *host, const wchar_t *path, const wchar_t *extra_headers,
                HttpResult *out);
} MsaHttpOps;

void msa_set_http_ops(const MsaHttpOps *ops);

#endif /* MC_MSA_H */
