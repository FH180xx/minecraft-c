@echo off
rem build.bat - build Minecraft C (phase 1) with MinGW-w64 gcc.
rem
rem   build.bat            build build\MinecraftC.exe
rem   build.bat run        build and launch
rem   build.bat shot       build, render a menu screenshot to build\menu.png
rem   build.bat test       build and run the scripted UI self-test
rem   build.bat console    console subsystem (keeps stderr visible)
rem   build.bat clean      delete build\ first
rem   build.bat entity     generate entity .mcm from build\MC-26.2-Assets\*.jar
setlocal EnableDelayedExpansion
cd /d "%~dp0"

set "GCC=C:\mingw64\mingw64\bin\gcc.exe"
if not exist "%GCC%" set "GCC=C:\mingw64\bin\gcc.exe"
if not exist "%GCC%" set "GCC=C:\msys64\mingw64\bin\gcc.exe"
if not exist "%GCC%" (
  where gcc >nul 2>nul && set "GCC=gcc"
)
if not exist "%GCC%" (
  echo gcc not found. Install MinGW-w64 x86_64 or edit GCC in build.bat.
  exit /b 1
)

set "SUBSYS=-mwindows"
rem No Mojang assets are compiled into the exe. The player supplies their own
rem client jar; the asset gate extracts what the renderer needs at runtime.
set "MODE=%~1"
if /i "%MODE%"=="clean" (
  if exist build rmdir /s /q build
)

if /i "%MODE%"=="console" set "SUBSYS=-mconsole"

if /i "%MODE%"=="entity" (

if not exist build mkdir build
  set "JAVAC=javac"
  set "JAVA=java"
  if defined JAVA_HOME (
    if exist "%JAVA_HOME%\bin\javac.exe" set "JAVAC=%JAVA_HOME%\bin\javac.exe"
    if exist "%JAVA_HOME%\bin\java.exe" set "JAVA=%JAVA_HOME%\bin\java.exe"
  )

  set "MCJAR="
  for %%F in ("build\MC-26.2-Assets\*.jar") do set "MCJAR=%%~fF"
  if not defined MCJAR (
    echo No client jar in build\MC-26.2-Assets. Put your own 26.3.jar there first.
    exit /b 1
  )
  if not exist build\entitydump mkdir build\entitydump
  echo entitydump : !MCJAR!
  "!JAVAC!" -d build\entitydump tools\entitydump\EntityDump.java
  if errorlevel 1 exit /b 1
  "!JAVA!" -cp build\entitydump EntityDump --jar "!MCJAR!" --libs "%APPDATA%\.minecraft\libraries" --out "build\MC-26.2-Assets\实体模型"
  if errorlevel 1 exit /b 1
  echo entity models written to build\MC-26.2-Assets\实体模型
  exit /b 0
)

if /i "%MODE%"=="icons" (
  if not exist build mkdir build
  "%GCC%" -std=c11 -O2 -Isrc tools\svgicon_test.c src\svgpath.c src\svgicon_paths.c src\pngsave.c -o build\svgicon_test.exe
  if errorlevel 1 exit /b 1
  build\svgicon_test.exe
  exit /b 0
)

if not exist build mkdir build

setlocal DisableDelayedExpansion
set "CFLAGS=-std=c11 -O2 -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type -D_WIN32_WINNT=0x0A00 -Isrc -finput-charset=UTF-8 -fexec-charset=UTF-8"
set "LDFLAGS=-lopengl32 -lgdi32 -luser32 -lshell32 -lwinhttp -lwindowscodecs -lole32 -lws2_32 -lbcrypt -lcrypt32"

echo gcc : %GCC%
"%GCC%" %CFLAGS% src\gl_loader.c src\log.c src\theme.c src\text.c src\textfield.c src\trace.c src\md5.c src\ui.c src\widgets.c src\json.c src\http.c src\msa.c src\skinsite.c src\net.c src\servers.c src\screen_servers.c src\screen_loading.c src\mcproto.c src\zlib_inflate.c src\crypto.c src\blocktable.c src\entitytable.c src\entityvisual.c src\entitymodel.c src\worldsave.c src\screen_saves.c src\chat.c src\chatfmt.c src\credentials.c src\inventory.c src\screen_inventory.c src\join.c src\lanserver.c src\launcher.c src\menu.c src\login.c src\settings.c src\gfx3d.c src\texture.c src\mczip.c src\gameassets.c src\itemdb.c src\screen_assets.c src\screen_serverinv.c src\world.c src\svgpath.c src\svgicon_paths.c src\svgicon.c src\game.c src\game_pause.c src\app.c src\platform.c src\pngsave.c -o build\MinecraftC.exe %SUBSYS% %LDFLAGS%
if errorlevel 1 (
  echo build FAILED
  exit /b 1
)
echo build ok -^> build\MinecraftC.exe

if /i "%MODE%"=="shot" (
  if exist build\menu.png del /q build\menu.png
  start "" /wait build\MinecraftC.exe --screenshot build\menu.png --frames 100 --username Steve --uuid 0123456789abcdef0123456789abcdef --userType msa --accessToken eyJhbGciOiJIUzI1NiJ9.example.token.0123456789ABCDEF
  if exist build\menu.png (echo screenshot -^> build\menu.png) else (echo screenshot FAILED, see build\mc.log)
)

if /i "%MODE%"=="invshot" (
  if exist build\inventory.png del /q build\inventory.png
  start "" /wait build\MinecraftC.exe --inventory-demo --screenshot build\inventory.png --frames 160 --fake-account Steve
  if exist build\inventory.png (echo inventory screenshot -^> build\inventory.png) else (echo inventory screenshot FAILED, see build\mc.log)
)

if /i "%MODE%"=="gallery" (
  if exist build\gallery.png del /q build\gallery.png
  start "" /wait build\MinecraftC.exe --entity-gallery --screenshot build\gallery.png --frames 260
  if exist build\gallery.png (echo gallery -^> build\gallery.png) else (echo gallery FAILED, see build\mc.log)
)

if /i "%MODE%"=="test" (
  if exist build\mc.log del /q build\mc.log
  start "" /wait build\MinecraftC.exe --selftest --username Steve --userType msa --accessToken token1234567890
  type build\mc.log | findstr /c:"selftest"
  echo.
  echo [world_test] headless 3D world: walk, collide, raycast, edit
  start "" /wait build\MinecraftC.exe --world-test
  findstr /c:"worldtest: PASS" build\mc.log >nul && echo world_test PASS || echo world_test FAIL
  echo.
  echo [save_test] save slot round-trip: write / scan / load / delete
  start "" /wait build\MinecraftC.exe --save-test
  findstr /c:"savetest: PASS" build\mc.log >nul && echo save_test PASS || echo save_test FAIL
  echo.
  echo [inv_test] inventory model, recipes and persistence
  start "" /wait build\MinecraftC.exe --inv-test
  findstr /c:"invtest: PASS" build\mc.log >nul && echo inv_test PASS || echo inv_test FAIL
  echo.
  echo [inv_ui_test] real inventory screen clicks
  start "" /wait build\MinecraftC.exe --inv-ui-test
  findstr /c:"invuitest: PASS" build\mc.log >nul && echo inv_ui_test PASS || echo inv_ui_test FAIL
  echo.
  echo [json_test] JSON reader vs real endpoint payloads
  "%GCC%" -std=c11 -Isrc tools\json_test.c src\json.c -o build\json_test.exe
  build\json_test.exe
  echo.
  echo [msa_test] whole login chain with a fake transport ^(no network^)
  "%GCC%" -std=c11 -Isrc tools\msa_test.c src\msa.c src\json.c src\http.c src\trace.c src\log.c -o build\msa_test.exe -lwinhttp
  build\msa_test.exe
  echo.
  echo [cred_test] DPAPI-encrypted credential store
  "%GCC%" -std=c11 -Isrc tools\cred_test.c src\credentials.c src\log.c src\trace.c -o build\cred_test.exe -lcrypt32
  build\cred_test.exe
  echo.
  echo [crypto_test] sha1 / aes-cfb8 / rsa / server hash
  "%GCC%" -std=c11 -Isrc tools\crypto_test.c src\crypto.c -o build\crypto_test.exe -lbcrypt
  build\crypto_test.exe
  echo.
  echo [inflate_test] hand-written DEFLATE/zlib decoder
  "%GCC%" -std=c11 -Isrc -Itools tools\inflate_test.c src\zlib_inflate.c -o build\inflate_test.exe
  build\inflate_test.exe
  echo.
  echo [mcproto_test] packet framing incl. the compressed path
  "%GCC%" -std=c11 -Isrc -Itools tools\mcproto_test.c src\mcproto.c src\zlib_inflate.c src\crypto.c src\log.c src\trace.c -o build\mcproto_test.exe -lws2_32 -lbcrypt
  build\mcproto_test.exe
  echo.
  echo [join_test] join a fake server and decode its chunks
  "%GCC%" -std=c11 -Isrc tools\join_test.c src\join.c src\mcproto.c src\zlib_inflate.c src\net.c src\world.c src\texture.c src\gfx3d.c src\gl_loader.c src\json.c src\log.c src\trace.c src\http.c src\crypto.c src\entitytable.c src\blocktable.c -o build\join_test.exe -lws2_32 -lopengl32 -lgdi32 -lwindowscodecs -lole32 -lwinhttp -lbcrypt -lcrypt32
  build\join_test.exe
  echo.
  echo [stream_test] chunk window slide: no wipe, no stale terrain
  "%GCC%" -std=c11 -Isrc tools\stream_test.c src\join.c src\mcproto.c src\zlib_inflate.c src\net.c src\world.c src\texture.c src\gfx3d.c src\gl_loader.c src\json.c src\log.c src\trace.c src\http.c src\crypto.c src\entitytable.c src\blocktable.c -o build\stream_test.exe -lws2_32 -lopengl32 -lgdi32 -lwindowscodecs -lole32 -lwinhttp -lbcrypt -lcrypt32
  build\stream_test.exe
  echo.
  echo [net_test] packet framing + server-list ping against a loopback server
  "%GCC%" -std=c11 -Isrc tools\net_test.c src\net.c src\json.c src\log.c src\trace.c -o build\net_test.exe -lws2_32
  build\net_test.exe
  echo.
  echo [mask_test] token / UUID / XUID are always masked
  "%GCC%" -std=c11 -Isrc tools\mask_test.c src\launcher.c -o build\mask_test.exe
  build\mask_test.exe
  echo.
  echo [skin_test] skin-site URL + authlib response parsing ^(no network^)
  "%GCC%" -std=c11 -Isrc tools\skin_test.c src\skinsite.c src\json.c src\http.c src\md5.c src\trace.c src\log.c -o build\skin_test.exe -lwinhttp
  build\skin_test.exe
  echo.
  echo [entity_test] MCM entity models parsed from the player's jar
  "%GCC%" -std=c11 -Isrc tools\entity_test.c tools\ui_stub.c src\entitymodel.c src\entityvisual.c src\texture.c src\gfx3d.c src\gl_loader.c src\log.c -o build\entity_test.exe -lwindowscodecs -lole32 -lopengl32 -lgdi32
  build\entity_test.exe "build\MC-26.2-Assets"
)

if /i "%MODE%"=="run" start "" build\MinecraftC.exe
endlocal
endlocal