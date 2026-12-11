# Minecraft C — Project Guide (V1.0)

[中文版（主）](PROJECT_GUIDE.md) | **English**

> For anyone taking over or forking this project: sections 1–3 give the big picture, 4–7 map every file, 8–10 are the rules when changing code, and **section 11 is the licence: modified builds may never be sold.**

---

## 1. What this is

**Minecraft C** is a Minecraft Java Edition client written in pure C11 + Win32 + OpenGL 3.3, with **zero third-party dependencies**. No GLFW/SDL, no libcurl, no OpenSSL: TLS goes through WinHTTP, and every cryptographic primitive the login handshake needs is implemented in-tree.

No game assets are bundled. At runtime the client reads **your own** client jar (e.g. `build/MC-26.2-Assets/26.3-Fabric 0.19.5.jar`), extracts the block table, textures, sounds and entity models, and then can:

- run an MD3 (Material Design 3 Expressive) menu / login / settings / server-list UI, entirely hand-drawn;
- sign in with a Microsoft account (OAuth 2.0 device-code flow) or with launcher-supplied credentials, persisted through DPAPI;
- join a Java server: Handshake → Login → Configuration → Play, with zlib framing, AES-CFB8 decryption and streamed chunks;
- play single-player: voxel terrain, block collision, first-person movement, inventory + 2×2 crafting, five save slots, LAN hosting.

Size: 52 `.c` translation units under `src/`, 34,482 lines of C (37,535 with headers), clean under `-Wall -Wextra`.

---

## 2. Quick start

```powershell
# 1) drop your client jar into build\MC-26.2-Assets\ (name does not matter, any .jar is picked up)

# 2) build (either entry point)
.\build.bat                  # build + run
.\build.bat test             # build + unit tests
powershell -File .\build.ps1             # build only
powershell -File .\build.ps1 -Screenshot # headless screenshot, useful to verify rendering

# 3) output
build\MinecraftC.exe
```

Toolchain: MinGW-w64 gcc. The scripts try `C:\mingw64\mingw64\bin\gcc.exe`, `C:\mingw64\bin\gcc.exe`, `C:\msys64\mingw64\bin\gcc.exe`, then `gcc` on `PATH`.

---

## 3. Layout

| Path | Purpose |
| --- | --- |
| `src/` | all C sources and headers, flat; one `.c/.h` pair per module |
| `tools/` | headless unit tests, a fake server, code generators, reference data and helper scripts |
| `docs/` | this guide, entity-model format, V1.0 optimisation log |
| `build/` | build output (**gitignored**): exe, `obj/`, asset dir, saves, debug artefacts |
| `build/MC-26.2-Assets/` | your client jar + extracted assets — **required at runtime, do not delete** |
| `logs/` | rotating gzip logs, `latest.log` is the current one |
| `build.bat` / `build.ps1` | two equivalent build entry points (the .bat adds run/shot/test modes) |
| `README.md` | full user-facing manual (features, UI, controls, limits) |
| `CODE_WIKI.md` | deep architecture notes (protocol details, render pipeline, gotchas) |
| `LoginDump.java` | small tool that dumps official-launcher arguments; README §9 matches it |

---

## 4. Core files, by layer

### 4.1 Skeleton

| File | Lines | Responsibility | Risk |
| --- | --- | --- | --- |
| `app.c/.h` | 2754 | assembly: window, clock, DPI scaling, frame loop, screen switching, chat dispatch, CLI parsing | high |
| `platform.c/.h` | 963 | the only file touching Win32/OpenGL: window, GL 3.3 core context, input, clipboard, screenshots, UTF conversions | high |
| `gl_loader.h/.c` | 99 | hand-rolled GL function-pointer loader + `mc_gl_compile` / `mc_gl_program` | medium |
| `m3.h` | — | MD3 design tokens (type scale, palette, easing, radii, elevation) shared everywhere | low |
| `theme.c` | 224 | concrete values for the dark baseline scheme | low |
| `version.h` | — | single source of truth `MC_VERSION` ("1.0") used by logs, title, footer, client brand | very low |

### 4.2 UI layer (hand-drawn, no widget toolkit)

| File | Lines | Responsibility |
| --- | --- | --- |
| `ui.c/.h` | 867 | immediate-mode renderer: rounded rects, text, clipping, scrolling, spring animation |
| `widgets.c/.h` | 462 | buttons, switches, sliders, dropdowns, dialogs |
| `textfield.c` | 155 | text-input widget (its own file, compiled normally) |
| `text.c/.h` | 499 | glyph-atlas text rendering (CJK included) |
| `svgpath.c` + `svgicon_paths.c` | 438 + 35 | tiny SVG-path filler + HUD icon path data |
| `chat.c/.h` | 292 | chat log, fade-out, input line (shared between net thread and UI) |
| `menu.c` | 1063 | main menu + login-message dialog |
| `login.c` | 864 | sign-in page: MSA device code / launcher args / skin site |
| `settings.c` | 628 | settings page (render distance, boundary fog, …) |
| `screen_servers.c` | 513 | multiplayer server list with ping |
| `screen_loading.c` | 298 | connecting overlay and failure page |
| `screen_assets.c` | 272 | first-run asset gate |
| `screen_inventory.c` | 2282 | inventory / crafting screen (largest UI file) |
| `screen_serverinv.c` | 244 | server-sent inventory mirror |
| `screen_saves.c` | 154 | five save slots |
| `game_pause.c` | 197 | pause overlay |

### 4.3 Game layer

| File | Lines | Responsibility |
| --- | --- | --- |
| `world.c/.h` | 1913 | voxel world: block table, terrain, chunk meshing, lighting, sky/fog |
| `game.c/.h` | 1502 | gameplay: first-person camera, collision, break/place, HUD |
| `inventory.c/.h` | 1309 | persistent inventory + 2×2 crafting rules |
| `entitymodel.c` | 721 | load and draw the custom `.mcm` entity-model format (`docs/ENTITY_MODEL_FORMAT.md`) |
| `worldsave.c` | 345 | MCSV single-player save slots |
| `lanserver.c` | 475 | expose the single-player world on the LAN |
| `gfx3d.c/.h` | 140 | vectors, matrices, projection — all 3D math |

### 4.4 Network / protocol layer

| File | Lines | Responsibility |
| --- | --- | --- |
| `join.c/.h` | 2953 | join pipeline: handshake, login, configuration, registry, chunk-window streaming, player state |
| `net.c/.h` | 640 | TCP wrapper + server-list ping (status JSON) |
| `mcproto.c/.h` | 464 | framing, VarInt, compressed packets, read/write helpers |
| `mczip.c` | 316 | read-only access to a player jar (ZIP central directory), with bounds checks |
| `zlib_inflate.c` | 332 | in-tree zlib/DEFLATE decompressor |
| `json.c` | 137 | lightweight "pull this key" reader (not a strict JSON parser) |
| `chatfmt.c` | 856 | flatten JSON/NBT text components into legacy `§` colour codes |
| `servers.c` | 278 | server-list persistence |
| `trace.c` | 150 | developer "everything" ring buffer |

### 4.5 Account / crypto layer

| File | Lines | Responsibility |
| --- | --- | --- |
| `msa.c` | 707 | Microsoft OAuth 2.0 device code → XBL → XSTS → Minecraft chain |
| `launcher.c` | 241 | parse the login message an official launcher passes in |
| `credentials.c` | 235 | encrypted credential storage (`CryptProtectData` + app-specific entropy) |
| `crypto.c` | 415 | SHA-1, AES-CFB8, RSA padding, Minecraft server-hash |
| `md5.c` | 174 | MD5 for the skin-site authlib flow |
| `http.c` | 274 | minimal HTTPS client over WinHTTP (16 MB response cap) |
| `skinsite.c` | 363 | third-party skin sites (Blessing Skin / LittleSkin) |

### 4.6 Assets layer

| File | Lines | Responsibility |
| --- | --- | --- |
| `texture.c` | 630 | build block/item `GL_TEXTURE_2D_ARRAY`s from the jar |
| `itemdb.c` | 211 | item icon index generated from the jar |
| `gameassets.c` | 1244 | asset gate: copyright acknowledgement, jar discovery, unpack validation |

### 4.7 Generated files (do **not** edit by hand)

| File | Generator | Content |
| --- | --- | --- |
| `blocktable.c/.h` | `tools/gen_blocktable26.py` | 1284 block kinds / 35723 states, hardness, texture names |
| `entitytable.c/.h` | `tools/gen_entitytable.py` | entity type table |
| `entityvisual.c` | `tools/gen_entityvisual.py` | entity → model layer + texture |
| `tools/inflate_vectors.h` | `tools/gen_inflate_vectors.py` | DEFLATE test vectors |

Change the generator and re-run it, otherwise your edits get overwritten.

---

## 5. Peripherals and miscellany

### 5.1 Tests under `tools/` (headless, CI-friendly)

| File | Verifies |
| --- | --- |
| `json_test.c` | JSON key reads |
| `cred_test.c` | DPAPI round-trip, corrupted input |
| `crypto_test.c` | SHA-1 / AES-CFB8 / RSA / server-hash |
| `inflate_test.c` | the in-tree DEFLATE decoder (pre-generated vectors) |
| `mcproto_test.c` | VarInt, framing, compressed and uncompressed paths |
| `net_test.c` | status ping against a loopback server |
| `join_test.c` + `fake_server.c` | full join + chunk parsing against a fake server |
| `stream_test.c` | chunk-window sliding/eviction |
| `blocktable_test.c` + `assets_test.c` | generated block table, real jar extraction |
| `entity_test.c` | `.mcm` model parsing |
| `mask_test.c` | token/UUID/XUID masking and log redaction |
| `skin_test.c` | skin-site URLs and authlib parsing |
| `msa_test.c` | whole login chain over an injected fake transport |
| `zip_test.c` | `mczip` against a real jar (jar must exist) |
| `svgicon_test.c` | renders HUD icons to a png for eyeballing |
| `ui_stub.c` | lets 3D code link into headless tools |

### 5.2 Scripts and data under `tools/`

- generators: `gen_blocktable26.py`, `gen_entitytable.py`, `gen_entityvisual.py`, `gen_inflate_vectors.py`;
- helpers: `pyclient.py`, `proto_diff.py`, `check_strings.py`, `png_sample.py`, `trace_timeline2.py`;
- `*.json` / `*.txt` (26.3 and 1.21.8 protocol / block / entity reference data, `servers.txt`, `settings.txt`);
- `tools/ref/`: JS reference data. `node_modules` was removed to save space; `npm install` restores it.

### 5.3 Inside `build/`

- `MC-26.2-Assets/`: jar + extracted assets, **required at runtime**;
- `saves/`: single-player saves; `save-test/`, `*dump/`, `ref/`: disposable test/debug output;
- `logo/`: app icon sources (`icon.svg`, `icon.ico`, multiple png sizes);
- `*_test.exe`: unit-test binaries, rebuilt by `build.bat test`.

---

## 6. Useful command-line flags

```
--screenshot <png> [--frames N] [--width W --height H] [--full]   headless screenshot
--selftest / --world-test / --save-test / --inv-test / --inv-ui-test   self-checks
--join <host[:port]>      join directly     --host-lan / --host-ip <ip>   host on LAN
--username/--uuid/--userType/--accessToken <v>   launcher-style sign-in
--login / --login-mode <m>   sign-in page    --saves / --servers / --settings   jump to a screen
--chatdemo / --sinv-demo / --entity-gallery / --inventory-demo        demo screens
--trace <file>            dump developer trace
```

The authoritative list is the `arg_is(a, "--...")` block in `src/platform.c`.

---

## 7. Data flow of one join

```
app.c frame loop
  └─ screen_servers.c pick a server
      └─ join.c  join_start()
          ├─ net.c        TCP connect
          ├─ mcproto.c    framing / compression / encryption
          ├─ msa.c | launcher.c | credentials.c   obtain a session token
          ├─ join.c       handshake → login → configuration (registries / resource pack)
          ├─ texture.c    build texture arrays from the jar
          ├─ mczip / zlib read and inflate jar entries
          └─ join.c       chunk stream → world.c meshing → game.c playable
```

Frame: `platform.c` pumps messages → `app.c` updates clock/input → the active screen draws (`ui.c` + `widgets.c`) or `game.c`/`world.c` renders 3D → `platform.c` swaps buffers.

---

## 8. Common tasks when forking

| Goal | Where | Notes |
| --- | --- | --- |
| add a screen | new `screen_xxx.c/.h`, hook it into `app.c`'s screen enum and dispatch | use `ui.c`/`widgets.c`, never raw GL |
| retheme | `theme.c` + `m3.h` | tokens are shared, one edit propagates |
| add a setting | `settings.c/.h` + struct + persistence | must tolerate missing keys in old config files |
| change block data | `tools/gen_blocktable26.py`, then regenerate | never edit `blocktable.c` directly |
| add entities | generators + `.mcm` model + `entitymodel.c` | see `docs/ENTITY_MODEL_FORMAT.md` |
| support a new protocol | `mcproto.c` (framing) + `join.c` (packet ids/fields) + `tools/proto_diff.py` | run `join_test` and `stream_test` first |
| add an HTTP call | wrap with `http.c`, read fields with `json.c` | 16 MB body cap; fill `out->error` on failure |
| parse server text | `chatfmt.c` | test both JSON and NBT paths, depth limit is 16 |
| bump the version | only `src/version.h` (`MC_VERSION`), then tag | never hardcode the version elsewhere |

---

## 9. Conventions

1. **C11, no third-party libraries.** Think twice before adding a dependency; 200 lines of your own code usually beats one.
2. **One module = one `.c`/`.h` pair**, flat in `src/`; headers expose only what is needed, everything else is `static` (unified in V1.0).
3. **Zero warnings** under `-Wall -Wextra`.
4. **Treat every external input as hostile**: packets, jars, JSON, NBT all need bounds checks and size caps (see the eight V1.0 fixes in `docs/OPTIMIZATION_V1.0.md`).
5. **All UI goes through `ui.c`** with `m3.h` tokens; no direct OpenGL calls from screen files.
6. **Chinese comments and Chinese UI strings** are the established style, including logs and error messages.
7. **Crypto/protocol changes require tests**: run `build.bat test` after touching `crypto.c`, `mcproto.c` or `join.c`.
8. **Never hand-edit generated files** (see 4.7).

---

## 10. Build, test, versioning

- `build.bat`: default build+run; also `test`, `shot`, `invshot`, `gallery`.
- `build.ps1`: `-Run`, `-Console`, `-Screenshot`, `-Test`, `-Clean`.
- Output: `build/MinecraftC.exe`; object files in `build/obj/`.
- Git: branch `main`, single current tag `v1.0`.
  - inspect a release: `git checkout v1.0`
  - hard rollback: `git reset --hard v1.0`
  - single file: `git checkout v1.0 -- src/xxx.c`
  - new release: bump `version.h` → build + test → `git commit` → `git tag -a v1.1 -m "..."`

---

## 11. Licence and fork policy (important)

**In one sentence: read it, change it, use it — but nobody may sell it, and nobody may sell a modified build.**

### Permitted

- reading, studying, compiling and modifying the code, for yourself;
- **free** redistribution of the original or of your modified version, provided you:
  1. keep the original author's credit and a link back to the project;
  2. keep this notice (README or an about screen is fine);
  3. state what you changed and never present a fork as your own original work.

### Prohibited

- **any paid distribution**: selling the client or a modified build, paid modpacks, paid downloads or paid mirrors, paid listings on app stores / resource sites, bundling it as a "private client" for a paid server, members-only download walls, etc.;
- removing, hiding or altering the credit and this notice;
- registering copyright, trademarks, or any ownership claim over this code.

### Also

- This is the author's custom "non-commercial, no paid distribution" licence. It is **not** an OSI-approved open-source licence; contact the author for commercial licensing.
- Game assets (textures, sounds, the jar, block/entity data) belong to Mojang / Microsoft. This project bundles **none** of them; it only reads the player's own client jar at runtime — make sure you own that client.
- Provided "as is", without warranty. Account security, server rules and data loss are your own responsibility.

---

## 12. Known limits

- Windows only (Win32 + WinHTTP + DPAPI);
- targets recent Java protocols (26.3 / 1.21.8 reference data); older servers may fail the handshake;
- `json.c` is a "find this key" reader rather than a strict JSON parser — be careful with complex nested payloads;
- single-player covers movement, break/place, inventory, 2×2 crafting, saves and LAN hosting; no mob AI, redstone or villages.
