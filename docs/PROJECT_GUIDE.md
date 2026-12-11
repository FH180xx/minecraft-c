# Minecraft C 项目指南（V1.0）

**中文（主）** | [English version](PROJECT_GUIDE.en.md)

> 本文档面向要接手或二次开发这个项目的人：先看第 1–3 节了解全貌，再看第 4–7 节查文件职责，第 8–10 节是改代码时的规矩，第 11 节是**使用许可（禁止拿二改去收费）**。

---

## 1. 这是什么

**Minecraft C** 是一个用纯 C11 + Win32 + OpenGL 3.3 写的 Minecraft Java 版客户端，零第三方依赖（不用 GLFW/SDL/curl/OpenSSL，TLS 走系统 WinHTTP，加密自己实现）。

它不附带任何游戏资源：启动后读取**你自己**的客户端 `.jar`（例如 `build/MC-26.2-Assets/26.3-Fabric 0.19.5.jar`），在运行时解析方块表、贴图、音效、实体模型，然后：

- MD3（Material Design 3 Expressive）风格的菜单 / 登录 / 设置 / 服务器列表界面，全部是自绘 UI；
- 微软账号（OAuth 2.0 设备码）登录，也可用启动器参数免登录，凭证用 DPAPI 加密存盘；
- 连接 Java 版服务器：Handshake → Login → Configuration → Play，解压缩、解密、区块流式接收；
- 单人生存：体素地形、方块碰撞、第一人称移动、背包与 2×2 合成、五个存档槽、局域网开服。

规模：`src/` 下 52 个 `.c` 编译单元、34482 行 C（含头文件共 37535 行），`-Wall -Wextra` 零警告。

---

## 2. 快速开始

```powershell
# 1) 把你自己客户端的 jar 放到 build\MC-26.2-Assets\ 下（文件名随意，程序会自动找 .jar）

# 2) 构建（任选其一）
.\build.bat                 # 构建并运行
.\build.bat test            # 构建 + 跑单元测试
powershell -File .\build.ps1             # 只构建
powershell -File .\build.ps1 -Screenshot # 无交互截图，用于验证渲染

# 3) 成品
build\MinecraftC.exe
```

编译器要求：MinGW-w64 gcc（脚本里依次尝试 `C:\mingw64\mingw64\bin\gcc.exe`、`C:\mingw64\bin\gcc.exe`、`C:\msys64\mingw64\bin\gcc.exe`，或 PATH 里的 `gcc`）。

---

## 3. 目录总览

| 路径 | 说明 |
| --- | --- |
| `src/` | 全部 C 源码与头文件，扁平结构，一个模块一对 `.c/.h` |
| `tools/` | 无窗口单元测试、假服务器、代码生成器、参考脚本与协议数据 |
| `docs/` | 本指南、实体模型格式、V1.0 优化记录 |
| `build/` | 构建输出（**已 gitignore**）：exe、`obj/`、资源目录、存档、调试产物 |
| `build/MC-26.2-Assets/` | 你的客户端 jar + 解包出来的资源（程序运行必需，**不要删**） |
| `logs/` | 运行日志（滚动 gzip，`latest.log` 为当前） |
| `build.bat` / `build.ps1` | 两个等价的构建入口（bat 多了 run/shot/test 模式） |
| `README.md` | 面向使用者的完整说明（功能、界面、操作、限制） |
| `CODE_WIKI.md` | 深度架构笔记（协议细节、渲染管线、踩过的坑） |
| `LoginDump.java` | 从官方启动器导出登录参数的小工具，README 第 9 节与它一致 |

---

## 4. 核心文件（按层）

### 4.1 程序骨架

| 文件 | 行数 | 职责 | 改动风险 |
| --- | --- | --- | --- |
| `app.c/.h` | 2754 | 总装：窗口、时钟、DPI 缩放、帧循环、界面切换、聊天推送、CLI 参数消费 | 高（一切的入口） |
| `platform.c/.h` | 963 | 唯一和 Win32/OpenGL 直接打交道的文件：建窗、GL 3.3 core 上下文、输入、剪贴板、截图、宽字符转换 | 高 |
| `gl_loader.h/.c` | 99 | 手写 GL 函数指针加载 + `mc_gl_compile` / `mc_gl_program` 着色器编译 | 中 |
| `m3.h` | — | MD3 设计令牌：字号、色板、缓动曲线、圆角、阴影层，全项目共用 | 低（改样式先看这里） |
| `theme.c` | 224 | 深色基线配色 + 主题令牌的具体取值 | 低 |
| `version.h` | — | 唯一版本号 `MC_VERSION`（V1.0），日志/标题/页脚/客户端标识都用它 | 极低 |

### 4.2 UI 层（自绘，无第三方控件）

| 文件 | 行数 | 职责 |
| --- | --- | --- |
| `ui.c/.h` | 867 | immediate-mode 渲染器：圆角矩形、文字、裁剪、滚动、弹性动画 |
| `widgets.c/.h` | 462 | 复用控件：按钮、开关、滑杆、下拉、对话框 |
| `textfield.c` | 155 | 文本输入控件（单独成文件，构建时正常编译） |
| `text.c/.h` | 499 | 字形图集文字渲染（含中文） |
| `svgpath.c` + `svgicon_paths.c` | 438 + 35 | 极简 SVG path 填充器 + HUD 图标的 SVG 路径数据 |
| `chat.c/.h` | 292 | 聊天记录缓冲、淡出、输入行（网络线程与 UI 共享） |
| `menu.c` | 1063 | 主菜单 + 登录提示对话框 |
| `login.c` | 864 | 登录页：微软设备码 / 启动器参数 / 皮肤站三条路径 |
| `settings.c` | 628 | 设置页：视距、边界雾等 |
| `screen_servers.c` | 513 | 多人服务器列表与 ping 显示 |
| `screen_loading.c` | 298 | 连接中覆盖层与失败页 |
| `screen_assets.c` | 272 | 首次运行的资源检查/引导 |
| `screen_inventory.c` | 2282 | 背包 / 合成界面（体量最大的界面） |
| `screen_serverinv.c` | 244 | 服务器下发的背包镜像 |
| `screen_saves.c` | 154 | 五个存档槽 |
| `game_pause.c` | 197 | 暂停覆盖层 |

### 4.3 游戏层

| 文件 | 行数 | 职责 |
| --- | --- | --- |
| `world.c/.h` | 1913 | 体素世界：方块表、地形、区块网格化、光照、天空/雾 |
| `game.c/.h` | 1502 | 玩法：第一人称相机、碰撞与行走、破坏/放置、HUD |
| `inventory.c/.h` | 1309 | 真实持久化背包 + 2×2 合成规则 |
| `entitymodel.c` | 721 | 自制 `.mcm` 实体模型格式的加载与绘制（格式见 `docs/ENTITY_MODEL_FORMAT.md`） |
| `worldsave.c` | 345 | 单人存档 MCSV 槽位读写 |
| `lanserver.c` | 475 | 把单人世界以 LAN 形式开放 |
| `gfx3d.c/.h` | 140 | 向量/矩阵/投影：渲染器需要的全部 3D 数学 |

### 4.4 网络 / 协议层

| 文件 | 行数 | 职责 |
| --- | --- | --- |
| `join.c/.h` | 2953 | 进服主流程：握手、登录、配置、注册表、区块窗口流式接收、玩家状态 |
| `net.c/.h` | 640 | TCP 封装 + 服务器列表 ping（状态 JSON） |
| `mcproto.c/.h` | 464 | 帧格式、VarInt、压缩包、包读写工具 |
| `mczip.c` | 316 | 只读读取玩家 jar（ZIP 中央目录 → 条目），带边界校验 |
| `zlib_inflate.c` | 332 | 自写 zlib/DEFLATE 解压（不依赖 zlib） |
| `json.c` | 137 | "取某个 key"式轻量 JSON 读取（非严格语法解析） |
| `chatfmt.c` | 856 | 把 JSON/NBT 文本组件压平成传统 `§` 颜色码 |
| `servers.c` | 278 | 服务器列表持久化 |
| `trace.c` | 150 | 开发者用"全量输出"环形缓冲 |

### 4.5 账号 / 加密层

| 文件 | 行数 | 职责 |
| --- | --- | --- |
| `msa.c` | 707 | 微软 OAuth 2.0 设备码流程 → XBL → XSTS → Minecraft 链 |
| `launcher.c` | 241 | 解析官方启动器传进来的登录参数 |
| `credentials.c` | 235 | 凭证加密落盘（`CryptProtectData` + 程序专属 entropy） |
| `crypto.c` | 415 | SHA-1、AES-CFB8、RSA 公钥填充、Minecraft 登录 server-hash |
| `md5.c` | 174 | 皮肤站 authlib 需要的 MD5 |
| `http.c` | 274 | WinHTTP 上的极简 HTTPS 客户端（含 16MB 响应上限） |
| `skinsite.c` | 363 | 第三方皮肤站（Blessing Skin / LittleSkin）账号与皮肤 |

### 4.6 资源层

| 文件 | 行数 | 职责 |
| --- | --- | --- |
| `texture.c` | 630 | 从 jar 构建方块/物品的 `GL_TEXTURE_2D_ARRAY` |
| `itemdb.c` | 211 | 从 jar 生成物品图标索引 |
| `gameassets.c` | 1244 | 资源门：版权确认、jar 定位与解包校验、资源清单 |
| `app.c` 中的 `app_assets_*` | — | 资源门与主循环的衔接 |

### 4.7 生成文件（**不要手改**）

| 文件 | 生成器 | 内容 |
| --- | --- | --- |
| `blocktable.c/.h` | `tools/gen_blocktable26.py` | 1284 种方块 / 35723 个状态、硬度、贴图名 |
| `entitytable.c/.h` | `tools/gen_entitytable.py` | 实体类型表 |
| `entityvisual.c` | `tools/gen_entityvisual.py` | 实体 → 模型层 + 贴图 |
| `tools/inflate_vectors.h` | `tools/gen_inflate_vectors.py` | DEFLATE 测试向量 |

改这些请改生成脚本后重跑，否则下次生成会被覆盖。

---

## 5. 外围与"杂七杂八"

### 5.1 `tools/` 下的测试（全部无窗口，可进 CI）

| 文件 | 验证什么 |
| --- | --- |
| `json_test.c` | JSON key 读取 |
| `cred_test.c` | DPAPI 加解密往返、损坏输入 |
| `crypto_test.c` | SHA-1 / AES-CFB8 / RSA / server-hash |
| `inflate_test.c` | 自写 DEFLATE 解码器（含预生成向量） |
| `mcproto_test.c` | VarInt、帧、压缩/非压缩两条路径 |
| `net_test.c` | 对回环服务器做状态 ping |
| `join_test.c` + `fake_server.c` | 假服务器上跑完整进服 + 区块解析 |
| `stream_test.c` | 区块窗口滑动/淘汰 |
| `blocktable_test.c` + `assets_test.c` | 生成的方块表、真实 jar 解包结果 |
| `entity_test.c` | `.mcm` 模型解析 |
| `mask_test.c` | token/UUID/XUID 掩码与日志脱敏 |
| `skin_test.c` | 皮肤站 URL 与 authlib 解析 |
| `msa_test.c` | 用注入的假传输跑完整登录链 |
| `zip_test.c` | `mczip` 对真实 jar（需 jar 存在） |
| `svgicon_test.c` | 把 HUD 图标渲染成 png 目视检查 |
| `ui_stub.c` | 让 3D 代码能链进无窗口测试 |

### 5.2 `tools/` 下的脚本与数据

- `gen_blocktable26.py` / `gen_entitytable.py` / `gen_entityvisual.py` / `gen_inflate_vectors.py`：代码生成器；
- `pyclient.py`、`proto_diff.py`、`check_strings.py`、`png_sample.py`、`trace_timeline2.py`：协议对照、字符串检查、贴图抽样、trace 可视化等辅助脚本；
- `*.json` / `*.txt`（26.3、1.21.8 协议与方块/实体参考数据、`servers.txt`、`settings.txt`）：参考数据与本地配置样例；
- `tools/ref/`：JS 参考数据目录，`node_modules` 已删除，需要时 `npm install` 恢复。

### 5.3 `build/` 里值得知道的

- `MC-26.2-Assets/`：jar + 解包资源，**运行必需**；
- `saves/`：单人存档；`save-test/`、`*dump/`、`ref/`：测试与调试产物，可随时删；
- `logo/`：App 图标源文件（`icon.svg` / `icon.ico` / 多尺寸 png）；
- `*_test.exe`：单测可执行文件，`build.bat test` 重建。

---

## 6. 常用启动参数（调试入口）

```
--screenshot <png> [--frames N] [--width W --height H] [--full]   无交互截图
--selftest / --world-test / --save-test / --inv-test / --inv-ui-test   自检
--join <host[:port]>      直接进服        --host-lan / --host-ip <ip>   局域网开服
--username/--uuid/--userType/--accessToken <v>   启动器式免登录
--login / --login-mode <m>   登录页       --saves / --servers / --settings   直达界面
--chatdemo / --sinv-demo / --entity-gallery / --inventory-demo        演示页
--trace <file>            开发者 trace 落盘
```

完整列表见 `src/platform.c` 的参数解析段（`arg_is(a, "--...")`）。

---

## 7. 一次进服的数据流

```
app.c 帧循环
  └─ screen_servers.c 选服
      └─ join.c  join_start()
          ├─ net.c        TCP 连接
          ├─ mcproto.c    帧编码 / 压缩 / 加密
          ├─ msa.c|launcher.c|credentials.c  拿会话（accessToken）
          ├─ join.c       握手 → 登录 → 配置（注册表/资源包）
          ├─ texture.c    用 jar 里的贴图建纹理数组
          ├─ mczip/zlib    读 jar、解包
          └─ join.c       区块流 → world.c 建网格 → game.c 可玩
```

渲染一帧：`platform.c` 泵消息 → `app.c` 更新时钟/输入 → 屏幕绘制（`ui.c` + `widgets.c`）或 `game.c`/`world.c`（3D 管线）→ `platform.c` 交换缓冲。

---

## 8. 二次开发常见任务

| 想做什么 | 改哪里 | 注意 |
| --- | --- | --- |
| 加一个新界面 | 新建 `screen_xxx.c/.h`，在 `app.c` 的屏幕枚举与分发处挂上 | 用 `ui.c`/`widgets.c`，不要自己调 GL |
| 改配色/圆角/动画 | `theme.c` + `m3.h` | 全项目共用令牌，改一处全局生效 |
| 加设置项 | `settings.c/.h` + 结构体 + 持久化 | 旧配置文件要能缺省读取 |
| 改方块外观/硬度 | `tools/gen_blocktable26.py` 重跑生成器 | 不要直接编辑 `blocktable.c` |
| 加实体 | `tools/gen_entitytable.py` / `.mcm` 模型 + `entitymodel.c` | 看 `docs/ENTITY_MODEL_FORMAT.md` |
| 支持新协议版本 | `mcproto.c`（帧）+ `join.c`（包号/字段）+ `tools/proto_diff.py` 对照 | 先跑 `join_test` + `stream_test` |
| 加新网络请求 | `http.c` 封装 + `json.c` 取字段 | 响应体上限 16MB；错误要写进 `out->error` |
| 解析服务端文本 | `chatfmt.c` | JSON 与 NBT 两条路径都要测，深度上限 16 |
| 升级版本号 | 只改 `version.h` 的 `MC_VERSION`，然后打新 tag | 别在别处写字面量 |

---

## 9. 代码约定

1. **C11，无第三方库**。新增依赖前先想清楚：能自己写 200 行解决的，就不要引入。
2. **模块 = `.c` + `.h` 一对**，扁平放 `src/`；头文件只暴露必要接口，内部函数一律 `static`（V1.0 已统一）。
3. **零警告**：`-Wall -Wextra` 必须干净。
4. **所有外部输入都当不可信**：网络包、jar、JSON、NBT 都要边界校验 + 长度上限（参考 V1.0 的 8 处修复，见 `docs/OPTIMIZATION_V1.0.md`）。
5. **一切 UI 走 `ui.c`**，坐标用 `m3.h` 的设计令牌；禁止在界面文件里直接调用 OpenGL。
6. **中文注释与中文界面**是既定风格，日志/错误信息也用中文。
7. **加密/协议改动必须有测试**：改 `crypto.c`、`mcproto.c`、`join.c` 后跑 `build.bat test`。
8. **生成文件不手改**（见 4.7）。

---

## 10. 构建、测试与版本管理

- `build.bat`：`（默认）构建并运行` / `test` 构建并跑单测 / `shot` 截图 / `invshot` 背包截图 / `gallery` 实体图库。
- `build.ps1`：`-Run` `-Console` `-Screenshot` `-Test` `-Clean`。
- 产物：`build/MinecraftC.exe`，目标文件在 `build/obj/`。
- Git：主分支 `main`，当前版本唯一标签 `v1.0`。
  - 看看某版：`git checkout v1.0`
  - 整体回滚：`git reset --hard v1.0`
  - 单文件回滚：`git checkout v1.0 -- src/xxx.c`
  - 发新版：改 `version.h` → 构建+测试 → `git commit` → `git tag -a v1.1 -m "..."`

---

## 11. 使用许可与二改声明（重要）

**一句话：代码随便看、随便改、自己用；但不许拿它（或二改版）去收费。**

### 允许

- 阅读、学习、研究、自行编译、自行修改、自己玩；
- **免费**分享原版或你改过的版本，前提是：
  1. 保留原作者署名与项目来源链接；
  2. 保留本声明（可附在 README 或关于页）；
  3. 说明你改了什么，不把二改版本冒充成原创。

### 禁止

- 以任何形式**收费分发**：售卖客户端或二改版本、付费整合包、付费下载/代下载、收费资源站或应用商店上架、作为付费服务器"专属客户端"、会员制提供下载等；
- 移除、隐藏或篡改署名与本声明；
- 用本项目代码申请软著、商标或进行任何主张所有权的登记。

### 其他

- 这是作者自定义的"非商业 + 禁止收费分发"许可，**不是** OSI 认可的开源许可；需要商业授权请直接联系作者。
- 游戏资源（贴图、音效、jar、方块/实体数据）版权归 Mojang / Microsoft，本项目**不附带**任何资源，只在运行时读取玩家自己的客户端 jar，请自行确保拥有该客户端。
- 软件按"现状"提供，不附带任何担保；账号安全、服务器规则、数据丢失等风险自负。

---

## 12. 已知限制

- 仅 Windows（Win32 + WinHTTP + DPAPI）；
- 面向较新的 Java 版协议（26.3 / 1.21.8 参考数据），老版本服务器可能握手失败；
- `json.c` 是"找 key"式解析，不是严格 JSON 语法解析，接复杂嵌套数据时注意；
- 单人玩法只覆盖移动、破坏/放置、背包、2×2 合成、存档、局域网开服，没有生物 AI、红石、村庄等完整原版内容。
