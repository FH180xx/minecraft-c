/*
 * join_test.c - the whole "join and fetch chunks" path against a fake server.
 *
 * The server below speaks the same framing as a real one: handshake, login
 * start, set compression, login success, configuration, then two chunk data
 * packets with palette containers. It runs over loopback, so the test needs no
 * internet access and no Minecraft installation.
 *
 *   gcc -std=c11 -Isrc tools/join_test.c src/join.c src/mcproto.c
 *       src/zlib_inflate.c src/net.c src/world.c src/texture.c src/gfx3d.c
 *       src/log.c src/trace.c -o build\join_test.exe -lws2_32 -lopengl32 -lgdi32
 */
#include "join.h"
#include "mcproto.h"
#include "net.h"
#include "trace.h"
#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>

static int failures = 0;

/* gfx3d's projection helper asks the UI for its size; the headless test has no
 * UI, so give it the design canvas size. */
float ui_w(void)
{
    return 1280.0f;
}

float ui_h(void)
{
    return 800.0f;
}

static void check(int ok, const char *what, const char *detail)
{
    if (ok) {
        printf("ok    %s\n", what);
    } else {
        printf("FAIL  %s  %s\n", what, detail != NULL ? detail : "");
        failures++;
    }
}

/* --------------------------------------------------------- fake server ----- */

typedef struct {
    int port;
    int ready;
    int saw_handshake_state;
    int saw_login;
    int saw_login_ack;
    int saw_client_info;
    int saw_config_ack;
    int chunks_sent;
    int inv_sent;
    int saw_click;
    int click_slot;
    int click_button;
    int click_mode;
} Fake;

static int frame_read(SOCKET s, int compression, unsigned char **out, size_t *len)
{
    char err[128];
    return mc_read_frame((int)s, compression, NULL, out, len, err, sizeof(err)) ? 1 : 0;
}

static void put_varint(unsigned char *buf, int *o, int v)
{
    unsigned int u = (unsigned int)v;
    do {
        unsigned char b = (unsigned char)(u & 0x7F);
        u >>= 7;
        if (u != 0) {
            b |= 0x80;
        }
        buf[(*o)++] = b;
    } while (u != 0);
}

static void put_i16(unsigned char *buf, int *o, int v)
{
    buf[(*o)++] = (unsigned char)((v >> 8) & 0xFF);
    buf[(*o)++] = (unsigned char)(v & 0xFF);
}

static void put_i32(unsigned char *buf, int *o, int v)
{
    buf[(*o)++] = (unsigned char)((v >> 24) & 0xFF);
    buf[(*o)++] = (unsigned char)((v >> 16) & 0xFF);
    buf[(*o)++] = (unsigned char)((v >> 8) & 0xFF);
    buf[(*o)++] = (unsigned char)(v & 0xFF);
}

static void put_nbt_string(unsigned char *buf, int *o, const char *s)
{
    size_t n = strlen(s);
    buf[(*o)++] = (unsigned char)((n >> 8) & 0xFF);
    buf[(*o)++] = (unsigned char)(n & 0xFF);
    memcpy(buf + *o, s, n);
    *o += (int)n;
}

/* Builds one chunk data packet body for chunk (cx,cz) with one section. */
static int build_chunk(unsigned char *out, int cx, int cz, int grass_every, int layout_b)
{
    int o = 0;
    int i;
    int l;
    unsigned char data[8192];
    int d = 0;
    int data_len;

    /* the 4096-entry block palette container: 4 bits per entry */
    data[d++] = 0x00; /* block_count hi */
    data[d++] = 0x10; /* block_count lo */
    data[d++] = 4;    /* bits per entry */
    put_varint(data, &d, 2);
    put_varint(data, &d, 0); /* air */
    put_varint(data, &d, 8); /* grass block */
    memset(data + d, 0, 256 * 8);
    for (i = 0; i < 4096; ++i) {
        /* packed values are palette *indices*: 1 -> palette[1] = grass block */
        int value = (i % grass_every == 0) ? 1 : 0;
        int bit = i * 4;
        int byte = bit / 8;
        int shift = bit % 8;
        data[d + byte] |= (unsigned char)((value << shift) & 0xFF);
        if (shift > 4) {
            data[d + byte + 1] |= (unsigned char)(value >> (8 - shift));
        }
    }
    d += 256 * 8;
    data[d++] = 0; /* biome palette: bits = 0 */
    put_varint(data, &d, 0);
    data_len = d;

    out[o++] = 0x27; /* some play-state id; detection is structural */
    out[o++] = (unsigned char)((cx >> 24) & 0xFF);
    out[o++] = (unsigned char)((cx >> 16) & 0xFF);
    out[o++] = (unsigned char)((cx >> 8) & 0xFF);
    out[o++] = (unsigned char)(cx & 0xFF);
    out[o++] = (unsigned char)((cz >> 24) & 0xFF);
    out[o++] = (unsigned char)((cz >> 16) & 0xFF);
    out[o++] = (unsigned char)((cz >> 8) & 0xFF);
    out[o++] = (unsigned char)(cz & 0xFF);
    if (layout_b) {
        out[o++] = 0x00; /* 1.21.5+ heightmaps: VarInt count = 0 */
    } else {
        out[o++] = 0x0A; /* 1.20.x heightmaps: empty compound */
        out[o++] = 0x00;
    }
    put_varint(out, &o, data_len);
    memcpy(out + o, data, (size_t)data_len);
    o += data_len;
    (void)l;
    return o;
}

static DWORD WINAPI fake_server(LPVOID param)
{
    Fake *f = (Fake *)param;
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in addr;
    int len;
    SOCKET c;
    unsigned char *frame = NULL;
    size_t frame_len = 0;
    unsigned char out[9000];
    int o;
    int compression = -1;
    int i;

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
    f->port = ntohs(addr.sin_port);
    listen(ls, 1);
    f->ready = 1;
    c = accept(ls, NULL, NULL);
    closesocket(ls);
    if (c == INVALID_SOCKET) {
        return 0;
    }

    /* 1. handshake */
    if (frame_read(c, -1, &frame, &frame_len) && frame_len > 5) {
        MrBuf b;
        int id;
        int proto;
        char host[64];
        int port;
        int next;
        mr_init(&b, frame, frame_len);
        id = mr_varint(&b);
        proto = mr_varint(&b);
        mr_string(&b, host, sizeof(host));
        port = mr_ushort(&b);
        next = mr_varint(&b);
        f->saw_handshake_state = (id == 0 && next == 2 && proto > 0 && port > 0);
    }
    free(frame);
    frame = NULL;

    printf("      [srv] handshake read (state2=%d)\n", f->saw_handshake_state);
    /* 2. login start */
    if (frame_read(c, -1, &frame, &frame_len)) {
        MrBuf b;
        char name[64];
        mr_init(&b, frame, frame_len);
        if (mr_varint(&b) == 0 && mr_string(&b, name, sizeof(name))) {
            f->saw_login = strcmp(name, "Steve") == 0;
        }
    }
    free(frame);
    frame = NULL;

    printf("      [srv] login start read (name ok=%d)\n", f->saw_login);
    /* 3. set compression (still unframed-compressed for this packet) */
    o = 0;
    put_varint(out, &o, 0x03);
    put_varint(out, &o, 256);
    mc_send_frame((int)c, -1, NULL, out, (size_t)o);
    compression = 256;

    /* 4. login success: uuid + name + property count */
    o = 0;
    put_varint(out, &o, 0x02);
    {
        int i;
        for (i = 0; i < 16; ++i) {
            out[o++] = (unsigned char)(i * 17);
        }
    }
    {
        const char *name = "Steve";
        put_varint(out, &o, (int)strlen(name));
        memcpy(out + o, name, strlen(name));
        o += (int)strlen(name);
    }
    put_varint(out, &o, 0);
    mc_send_frame((int)c, compression, NULL, out, (size_t)o);

    printf("      [srv] sent compression + login success\n");
    /* 5. login acknowledged */
    if (frame_read(c, compression, &frame, &frame_len)) {
        f->saw_login_ack = frame_len >= 1 && frame[0] == 0x03;
    }
    free(frame);
    frame = NULL;

    printf("      [srv] login ack read=%d\n", f->saw_login_ack);
    /* 6. configuration: ask for client information, then finish */
    o = 0;
    put_varint(out, &o, 0x00);
    mc_send_frame((int)c, compression, NULL, out, (size_t)o);
    if (frame_read(c, compression, &frame, &frame_len)) {
        MrBuf b;
        mr_init(&b, frame, frame_len);
        f->saw_client_info = mr_varint(&b) == 0x00;
    }
    free(frame);
    frame = NULL;

    /* registry data: one item registry with two named entries */
    o = 0;
    put_varint(out, &o, 0x07);
    out[o++] = 0x0A; /* root compound */
    out[o++] = 0x0A; /* child: minecraft:item (compound) */
    put_nbt_string(out, &o, "minecraft:item");
    out[o++] = 0x08; /* "type": "minecraft:item" */
    put_nbt_string(out, &o, "type");
    put_nbt_string(out, &o, "minecraft:item");
    out[o++] = 0x09; /* "value": list of compounds */
    put_nbt_string(out, &o, "value");
    out[o++] = 0x0A;
    put_i32(out, &o, 2);
    /* entry 0: stone, id 1 */
    out[o++] = 0x08;
    put_nbt_string(out, &o, "name");
    put_nbt_string(out, &o, "minecraft:stone");
    out[o++] = 0x03;
    put_nbt_string(out, &o, "id");
    put_i32(out, &o, 1);
    out[o++] = 0x00;
    /* entry 1: iron_sword, id 2 */
    out[o++] = 0x08;
    put_nbt_string(out, &o, "name");
    put_nbt_string(out, &o, "minecraft:iron_sword");
    out[o++] = 0x03;
    put_nbt_string(out, &o, "id");
    put_i32(out, &o, 2);
    out[o++] = 0x00;
    out[o++] = 0x00; /* end of registry compound */
    out[o++] = 0x00; /* end of root */
    mc_send_frame((int)c, compression, NULL, out, (size_t)o);

    o = 0;
    put_varint(out, &o, 0x03);
    mc_send_frame((int)c, compression, NULL, out, (size_t)o);
    {
        /* The client may queue client-information / brand packets before the
         * configuration ack; read a few frames until the ack shows up. */
        int tries;
        for (tries = 0; tries < 4 && !f->saw_config_ack; ++tries) {
            if (!frame_read(c, compression, &frame, &frame_len)) {
                break;
            }
            if (frame_len >= 1 && frame[0] == 0x03) {
                f->saw_config_ack = 1;
            }
            free(frame);
            frame = NULL;
        }
    }
    free(frame);
    frame = NULL;

    printf("      [srv] config: clientinfo=%d ack=%d\n", f->saw_client_info, f->saw_config_ack);
    /* 7. play: a grid larger than the old 256-slot cache. The old client
     * silently ignored every chunk after the first 256, so walking away from
     * spawn kept drawing the spawn terrain. */
    {
        int i;
        for (i = 0; i < 600; ++i) {
            /* alternate the two heightmap layouts */
            int n = build_chunk(out, i % 20, i / 20, 2, (i & 1) != 0);
            if (mc_send_frame((int)c, compression, NULL, out, (size_t)n)) {
                f->chunks_sent++;
            }
            if ((i & 31) == 0) {
                Sleep(1);
            }
        }
    }
    /* Window Items for window 0: a stack at hotbar 36 (stone x3) and armour 5
     * (iron sword x1), everything else empty. */
    o = 0;
    put_varint(out, &o, 0x12);
    put_varint(out, &o, 0); /* window 0 */
    put_varint(out, &o, 7); /* state id */
    put_varint(out, &o, 46);
    for (i = 0; i < 46; ++i) {
        if (i == 36) {
            put_varint(out, &o, 3);
            put_varint(out, &o, 1);
            put_varint(out, &o, 0);
            put_varint(out, &o, 0);
        } else if (i == 5) {
            put_varint(out, &o, 1);
            put_varint(out, &o, 2);
            put_varint(out, &o, 0);
            put_varint(out, &o, 0);
        } else {
            put_varint(out, &o, 0);
        }
    }
    put_varint(out, &o, 0); /* carried item: empty */
    if (mc_send_frame((int)c, compression, NULL, out, (size_t)o)) {
        f->inv_sent = 1;
    }

    /* Wait for the client's Window Click and answer with an authoritative
     * Set Slot, exactly like a real server. */
    {
        int tries;
        for (tries = 0; tries < 200 && !f->saw_click; ++tries) {
            MrBuf b;
            int id;
            if (!frame_read(c, compression, &frame, &frame_len)) {
                break;
            }
            mr_init(&b, frame, frame_len);
            id = mr_varint(&b);
            if (id == 0x12) {
                int win = mr_varint(&b);
                int state = mr_varint(&b);
                int slot = mr_short(&b);
                int button = (signed char)mr_byte(&b);
                int mode = mr_varint(&b);
                f->saw_click = 1;
                f->click_slot = slot;
                f->click_button = button;
                f->click_mode = mode;
                printf("      [srv] window_click window=%d state=%d slot=%d button=%d mode=%d\n",
                       win, state, slot, button, mode);
            }
            free(frame);
            frame = NULL;
            if (!f->saw_click) {
                Sleep(5);
            }
        }
    }
    o = 0;
    put_varint(out, &o, 0x14);
    put_varint(out, &o, 0);
    put_varint(out, &o, 8);
    put_i16(out, &o, 36);
    put_varint(out, &o, 2); /* stone x2 after picking one up */
    put_varint(out, &o, 1);
    put_varint(out, &o, 0);
    put_varint(out, &o, 0);
    mc_send_frame((int)c, compression, NULL, out, (size_t)o);

    printf("      [srv] sent %d chunks + inventory, closing\n", f->chunks_sent);
    Sleep(200);
    closesocket(c);
    return 0;
}

/* ----------------------------------------------------------------- main ---- */

int main(void)
{
    Fake f;
    JoinSession js;
    JoinSnapshot snap;
    HANDLE th;
    int spins = 0;
    World w;
    int cx = 0;
    int cz = 0;
    int written = 0;
    int i;
    int grass = 0;

    net_init();
    trace_set_enabled(true);
    memset(&f, 0, sizeof(f));
    setvbuf(stdout, NULL, _IONBF, 0);

    th = CreateThread(NULL, 0, fake_server, &f, 0, NULL);
    while (f.port == 0 && spins++ < 300) {
        Sleep(10);
    }
    check(f.port > 0, "fake server listening", NULL);

    join_init(&js);
    check(join_start(&js, "127.0.0.1", (unsigned short)f.port, "Steve", "", ""),
          "join session started", NULL);
    /* ask the server to pick the hotbar stack up; the worker sends it in Play */
    join_inventory_click(&js, 36, 0, 0);

    for (spins = 0; spins < 800; ++spins) {
        join_snapshot(&js, &snap);
        if (snap.phase == JOIN_DONE || snap.phase == JOIN_FAILED) {
            break;
        }
        Sleep(20);
    }
    WaitForSingleObject(th, 5000);
    CloseHandle(th);
    join_snapshot(&js, &snap);

    printf("      phase=%s chunks=%d blocks=%d keepalives=%d ignored=%d\n",
           join_phase_text(snap.phase), snap.chunk_count, snap.block_count, snap.keep_alives,
           snap.ignored);
    if (snap.error[0] != 0) {
        printf("      error: %s\n", snap.error);
    }

    check(f.saw_handshake_state, "handshake carried next-state=2", NULL);
    check(f.saw_login, "login start carried the name", NULL);
    check(f.saw_login_ack, "client acknowledged the login", NULL);
    check(f.saw_client_info, "client sent client information", NULL);
    check(f.saw_config_ack, "client acknowledged the configuration", NULL);
    check(snap.phase == JOIN_DONE, "session finished", join_phase_text(snap.phase));
    check(snap.chunk_count == 600, "600 chunks received (cache no longer caps at 256)", NULL);
    check(snap.block_count > 0, "chunks contained blocks", NULL);

    /* server inventory: registry names + Window Items + Window Click */
    {
        JoinInvSlot inv[46];
        JoinInvSlot cursor;
        bool valid = false;
        bool partial = false;
        const char *n1;
        join_inventory(&js, inv, 46, &cursor, &valid, &partial);
        n1 = join_item_name(&js, 1);
        printf("      inventory valid=%d partial=%d hotbar36=%d x%d armour5=%d x%d name1=%s\n",
               (int)valid, (int)partial, inv[36].id, inv[36].count, inv[5].id, inv[5].count, n1);
        check(valid, "window items accepted", NULL);
        check(inv[36].id == 1 && inv[36].count >= 2, "hotbar stack decoded", NULL);
        check(inv[5].id == 2 && inv[5].count == 1, "armour stack decoded", NULL);
        check(strcmp(n1, "minecraft:stone") == 0, "item registry name decoded", n1);
        check(f.inv_sent, "fake server sent window items", NULL);
        check(f.saw_click, "client sent Window Click", NULL);
        check(f.click_slot == 36 && f.click_button == 0 && f.click_mode == 0,
              "click carried window/slot/button/mode", NULL);
    }

    /* feed them to the renderer's world */
    memset(&w, 0, sizeof(w));
    w.sx = WORLD_SX;
    w.sy = WORLD_SY;
    w.sz = WORLD_SZ;
    w.blocks = (BlkId *)calloc((size_t)w.sx * w.sy * w.sz, sizeof(BlkId));
    written = join_fill_world(&js, &w, &cx, &cz);
    check(written > 0, "world filled from the chunks", NULL);
    for (i = 0; i < w.sx * w.sy * w.sz; ++i) {
        if (w.blocks[i] == BLK_GRASS) {
            grass++;
        }
        if (grass > 100) {
            break;
        }
    }
    check(grass > 0, "grass blocks landed in the world", NULL);
    printf("      wrote %d blocks, grass seen=%d, chunk center %d,%d\n", written, grass, cx, cz);
    free(w.blocks);

    join_shutdown(&js);
    net_shutdown();
    printf("\n%s (%d failures)\n", failures == 0 ? "join_test PASS" : "join_test FAIL", failures);
    return failures == 0 ? 0 : 1;
}

/* The headless join test does not link the UI/chat formatter. Real system
 * chat parsing is exercised in the full build; this stub only satisfies the
 * symbol dependency. */
void chat_component_nbt_ex(const unsigned char *data, size_t len, char *out, size_t cap,
                           char *click, size_t click_cap);
void chat_component_nbt_ex(const unsigned char *data, size_t len, char *out, size_t cap,
                           char *click, size_t click_cap)
{
    (void)data;
    (void)len;
    if (out != NULL && cap > 0) {
        out[0] = 0;
    }
    if (click != NULL && click_cap > 0) {
        click[0] = 0;
    }
}

void chat_component_nbt(const unsigned char *data, size_t len, char *out, size_t cap)
{
    (void)data;
    (void)len;
    if (out != NULL && cap > 0) {
        out[0] = 0;
    }
}
