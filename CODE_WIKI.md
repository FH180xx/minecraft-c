# Minecraft C — Code Wiki

> 用 C11 从零实现的《我的世界》Windows 客户端。零第三方库：Win32 窗口、OpenGL 3.3（手写入口点加载）、GDI 字体图集、WinHTTP 网络、手写 PNG/zlib/SHA-1/AES。UI 遵循 Material Design 3 Expressive，**全部图形只用一个图元：圆角矩形**。

- 语言/标准：C11（MinGW-w64 gcc），仅 Windows
- 代码规模：`src/` 约 2 万行（50 个 .c + 48 个 .h），`tools/` 约 18 个测试/工具
- 构建产物：`build/MinecraftC.exe`（单文件，无安装依赖）
- 当前进度：阶段一（主菜单）、二（微软登录）、三（3D 世界）已完成；阶段四（多人联机）进行中——服务器列表 Ping 与离线模式进服拉区块已通

---

## 1. 整体架构

### 1.1 分层视图

```
┌─────────────────────────────────────────────────────────────┐
│ 屏幕层    menu  login  settings  screen_servers  screen_loading │
│           game(含 game_pause) ── 由 app.c 统一调度（AppScreen） │
├─────────────────────────────────────────────────────────────┤
│ 业务层    launcher(启动参数)  msa(设备码登录)  skinsite(皮肤站)   │
│           credentials(DPAPI 凭证)  servers(列表模型)            │
│           join(联机状态机)  trace(开发者总输出)                  │
├─────────────────────────────────────────────────────────────┤
│ 协议层    net(TCP+Ping)  mcproto(VarInt 帧)  zlib_inflate      │
│           crypto(SHA1/AES/RSA)  http(WinHTTP)  json  md5       │
├─────────────────────────────────────────────────────────────┤
│ 渲染层    ui(圆角矩形 SDF 批渲染)  text(GDI 字形图集)  widgets   │
│           textfield  theme/m3(设计令牌)                          │
│           world(区块网格)  gfx3d(数学)  texture(WIC 贴图)        │
│           blocktable(生成的方块表)                              │
├─────────────────────────────────────────────────────────────┤
│ 平台层    platform(Win32/GL 上下文/输入/主循环)  gl_loader       │
│           pngsave(PNG 截图)  log(mc.log)  os.h(平台杂项)        │
└─────────────────────────────────────────────────────────────┘
```

### 1.2 核心运行时结构

- **单线程 UI + 三条工作线程**：主线程跑 `platform.c` 的消息循环与 `app_frame()` 渲染帧；微软登录（`MsaSession`）、联机会话（`JoinSession`）、服务器探测（`servers.c`）各自跑在工作线程，UI 通过快照（`msa_snapshot` / `join_snapshot` / 临界区拷贝）读取状态，不共享可变指针。
- **应用外壳 `App`（app.h）**：聚合所有屏幕状态（`Menu` / `Login` / `Settings` / `Game` / `Servers` / `JoinSession` / `LoadScreen`），持有 `AppScreen` 枚举做屏幕调度，`return_screen` 记录设置页的返回目标。
- **立即模式 UI**：每帧 `ui_begin → 各屏幕 update/draw → ui_end`，全部图元进同一个批，片元着色器算圆角矩形 SDF（`fwidth` 抗锯齿）。
- **凭证硬规则**：界面永远不显示完整令牌/UUID/XUID（`launcher.c` 掩码，只留首尾各 1 字符）；完整值只在开发者验证模式开启时进 `mc.log`。

---

## 2. 目录结构

```
minecraft-c/
├── build.bat / build.ps1     构建入口（等价）
├── LoginDump.java            参考文件：原版启动器参数格式（未改动）
├── docs/ENTITY_MODEL_FORMAT.md  MCM 生物模型格式说明
├── src/                      全部源码（见 §3；含 screen_saves/worldsave）；仓库内没有任何 Mojang 贴图/模型
├── tools/                    测试、生成器与协议排查工具
│   ├── *_test.c              17 个独立测试程序（见 §7）
│   ├── gen_blocktable.py     由 protocol_1_21_8.json 生成 blocktable.c
│   ├── blockdump/BlockDump.java  反射 26.3 客户端 jar，导出方块 state→block
│   ├── gen_entityvisual.py   由实体列表 + 模型层索引生成 entityvisual.c
│   ├── entitydump/EntityDump.java  反射导出原版全部模型层为 .mcm
│   ├── entity_test.c         无窗口校验全部 .mcm 与覆盖层引用
│   ├── blocks_1_21_8.json / blocks_26.3.txt / protocol_26.1.json  生成数据源
│   ├── fake_server.c         回环假服务器（登录 + 发区块）
│   ├── join_test.c           登录→配置→Play→区块 + 注册表/窗口/点击
│   ├── zip_test.c / assets_test.c   jar 读取与四目录解压
│   ├── pyclient.py           最小协议客户端（A/B 排查）
│   ├── dump_playerdata.py    读服务端 playerdata NBT
│   └── png_sample.py / gen_inflate_vectors.py
└── build/                    构建产物、mc.log、servers.txt、credentials.bin、截图
    └── MC-26.2-Assets/       首次启动创建：玩家自己的 jar → textures.pack + 四个模型目录
```

> 资源和代码的边界：`MC-26.2-Assets\` 里的 `textures.pack`、`方块模型\`、`物品模型\`
> 都是从玩家自己的 jar 解出来的本机缓存，不随程序分发；删除整个文件夹后会重新要求放 jar。

---

## 3. 模块职责与关键函数

### 3.1 平台层

| 文件 | 职责 | 关键函数 |
|---|---|---|
| `platform.c` | 程序入口 `main()`；Win32 窗口类/窗口创建、WGL OpenGL 3.3 core 上下文、DPI 感知与缩放、消息循环（键盘/鼠标/滚轮/字符输入）、剪贴板、`F2` PNG 截图、定时器驱动的帧循环 | `main`、`wnd_proc`、`create_gl_context`、`set_dpi_aware` |
| `gl_loader.h/.c` | 手写 GL 3.3 入口点加载（`wglGetProcAddress`），无 GLAD/GLEW | `gl_load_all`（含 `glp_wglSwapIntervalEXT` 垂直同步） |
| `pngsave.h/.c` | 零依赖 PNG 写出（stored deflate + CRC），供 F2/离线截图 | `png_save` |
| `log.h/.c` | `mc.log` 追加日志（`-mwindows` 无控制台的唯一输出通道） | `mc_logf` |
| `os.h` | 平台杂项内联（UTF-8↔UTF-16、浏览器拉起等） | — |

### 3.2 渲染层（2D）

| 文件 | 职责 | 关键函数/类型 |
|---|---|---|
| `m3.h` | M3 基础类型与设计令牌：`Rect`/`Corners`/`Color`、15 档字阶 `TypeStyle`、26 色 `Palette`、弹簧参数、圆角/状态层常量 | `color_layer`（状态层合成）、`spring_make/step`（弹簧积分器） |
| `theme.c` | 深色配色表（草地绿 primary / 泥土棕 secondary / 天空蓝 tertiary）、背包界面的 Purple 备用表 `g_inv_pal`、15+15 字阶表 | `theme_init`、`theme_init_inventory`、`type_style` |
| `ui.h/.c` | **唯一图元渲染器**：圆角矩形 SDF 批处理，支持四角独立半径/旋转/竖向渐变/描边/柔和阴影/圆角裁剪（`ui_clip_round_push`）；`ui_tex` 在同一个圆角 SDF 里采样贴图数组做真实方块图标；文本排版（左中右对齐、省略、换行） | `ui_fill/ui_fill_grad/ui_stroke/ui_shadow/ui_soft/ui_tex`、`ui_text*`、`ui_begin/end/flush` |
| `text.h/.c` | GDI 现造字形图集（R8 纹理）：UTF-8 解码、CJK 字体回退、按需光栅化缓存、字重度量；不打包任何字体文件 | `text_font`、`text_width/text_draw` |
| `widgets.h/.c` | 共享控件：M3 按钮（状态层/按下形变/焦点环）、胶囊开关、纯圆角矩形拼出的图标集、进度条 | `Btn`、`btn_draw/btn_hit`、图标绘制系列 |
| `textfield.c` | 单行输入框：光标、选区、遮罩（密码）、Ctrl+V 粘贴 | `tf_*` |

### 3.3 渲染层（3D）与方块数据

| 文件 | 职责 | 关键函数/类型 |
|---|---|---|
| `gfx3d.h/.c` | 手写 3D 数学：`Vec3`/`Mat4`、透视投影、look-at、矩阵乘法，无第三方数学库 | `mat4_perspective`、`mat4_look_at`、`mat4_mul` |
| `texture.h/.c` | 从 `textures.pack`（玩家 jar 的贴图缓存）建 `GL_TEXTURE_2D_ARRAY`：方块 16×16 一层一张，另有一套 item 图标数组；灰度贴图按生物群系色染色；缺失用洋红棋盘格占位 | `tex_pack_load_file`、`tex_array_build`、`tex_array_build_names`、`TexLayer` |
| `entitymodel.h/.c` | 自有 MCM1 生物模型：扫描 `实体模型\*.mcm`（零件树+四边形）、懒上传 VBO/IBO、实体贴图独立 `GL_TEXTURE_2D`、按零件名做通用动画（头/四肢/翅膀/尾巴）、羊 wool 叠加层 | `entity_models_load`、`entity_model_find`、`entity_model_draw`、`McEntityModel` |
| `entityvisual.h/.c` | **生成代码**（`gen_entityvisual.py` 产出）：实体注册名 → `minecraft:cow#main` 模型层 + 默认贴图 + 可选 baby/overlay 层 | `MC_ENTITY_VISUALS[]`、`mc_entity_visual` |
| `worldsave.h/.c` | 单人 5 槽位 MCSV 存档：种子/尺寸/玩家变换/模式/完整方块数组；写临时文件后原子替换；读档时 `game_shutdown` → 按种子 `game_init` → 覆盖方块/玩家 | `saves_scan/write/delete/load_game` |
| `screen_saves.h/.c` | 单人存档页：5 行槽位、新建/进入/删除、返回；显示种子与保存时间 | `SaveScreen`、`save_screen_*` |
| `mczip.h/.c` | 只读 ZIP：中央目录 + 哈希表查找、stored/deflate 解压（复用 `zlib_inflate`），不落临时文件 | `mczip_open/find/read` |
| `gameassets.h/.c` | 版权门禁：创建 `MC-26.2-Assets`、扫描 jar、校验 `version.json`（26.2/26.3）、解出 `textures.pack`、`方块模型/物品模型/实体模型/音效` 四目录、缓存清单 | `assets_init/start/poll/apply` |
| `itemdb.h/.c` | 读 `物品模型\贴图索引.txt` 与 `名称索引.txt`，按物品 id 查贴图层与英文/中文显示名；建 item 图标数组 | `itemdb_init/layer/name` |
| `blocktable.h/.c` | **生成代码**（`gen_blocktable.py` + `BlockDump.java` 产出，勿手改）：599 种方块 kind、682 张贴图层、35723 个 26.3 state→kind 映射；标志位 SOLID/OPAQUE/WATER/TINT/PLANT/NOCULL | `MC_KINDS[]`、`MC_KIND_OF_STATE[]`、`mc_tex_layer`、`blk_solid` 等内联 |
| `world.h/.c` | 体素世界：128×96×128（可 `world_realloc_height` 扩到 384）方块数组；4 八度值噪声+山脊噪声地形（海平面 y=34、雪线 y=62、矿脉、橡树）；16×16 分区块网格，只生成可见面，水单独网格最后混合渲染；顶点为区块局部坐标 + `u_chunk` uniform，8×8 区块窗口可按整区块滑动而不重传未离开视野的网格；单个 3D 着色器（贴图数组+面明暗+原版 SkyLight 0–15 + 昼夜 factor + 雾；天空天顶→地平线渐变 + 原版 sun.png） | `world_init/generate/build_meshes`、`world_get/set/solid`、`world_touch`（局部重建）、`world_raycast`（步长 0.02 选块）、`world_draw/outline` |

### 3.4 游戏层

| 文件 | 职责 | 关键函数/类型 |
|---|---|---|
| `game.h/.c` | 第一人称/第三人称玩法（含按住 Tab 的联机玩家列表）（20 Hz 物理 tick 之间的相机位置插值；F5 第三人称并绘制本地 MCM 玩家模型；其他玩家优先画 MCM 实体模型，缺失时回退方块人）：0.6×1.8 AABB 轴分离碰撞、单格自动上台阶、重力 28/跳跃 8.6/走 4.4/冲刺 5.9（Ctrl 或双击 W，FOV 72→79）/潜行 1.5 高（Shift，眼高 1.27）/空中惯性 0.91 + 疾跑跳起 0.2 前向加成（原版）、游泳与飞行（F）；快捷栏（1-9/滚轮）、准星、无底板扁平胶囊生存栏（浅紫轨道 + 中性描边 + 珊瑚红/奶油黄/薄荷绿纯色填充、内嵌深色等级数字）、破坏/放置（放置前检查不自卡、消耗真实堆叠、掉落进背包）、F3 调试 HUD、状态提示 | `game_init/update/draw`、`game_set_mode`, `game_set_players`、`Game`（含 `World`、`Inventory`、速度/角度/目标块） |
| `inventory.h/.c` | 持久化背包模型：方块 id + 合成物品 id、物品信息、6 个分类、2×2 配方匹配/自动填格/合成、增删/排序/快速移动、`inventory.dat` 二进制读写与校验 | `inventory_init/add/remove/sort`、`inventory_recipe_match/fill_recipe/craft`、`inventory_selftest` |
| `game_pause.c` | Esc 暂停覆盖层：世界冻结 + 62% 遮罩；主面板（继续/杂七杂八/设置/回到出生点）与「杂七杂八」子面板（飞行/调试开关、重新生成世界、回主菜单） | `game_pause_open/update/draw`，动作用 `PAUSE_*` 枚举回传外壳 |

### 3.5 屏幕层

| 文件 | 职责 | 要点 |
|---|---|---|
| `app.h/.c` | 应用外壳：时钟/`dt`/FPS、DPI 与等比适配系数（0.70–1.45）、`AppScreen` 调度、自检脚本（35 项断言）、命令行选项解析后的初始化、联机会话与世界填充的桥接（`join_pending/join_fill_world`） | `app_init/app_frame/app_shutdown/app_apply_size` |
| `menu.h/.c` | 主菜单：品牌栏、标题区、四档按钮（单人世界/多人游戏/设置/退出）、账号卡（登录状态/正版标/详情弹窗/退出登录）、世界预览插画、Snackbar、入场错峰动画 | `menu_update/draw` |
| `login.h/.c` | 登录页：M3 分段按钮切换 微软/离线/皮肤站 三种方式；设备码悬浮窗口（验证码大框、复制、进度条、自动开浏览器）；总输出窗口入口 | `login_update/draw` |
| `settings.h/.c` | 设置页：区块渲染距离 / 雾开始 / 雾结束滑块（鼠标拖动，保存到 `build/settings.txt`）；开发者验证模式胶囊开关 + 红色破坏性确认面板；LAN 端口/开关 | `settings_update/draw`、`settings_load/save` |
| `screen_inventory.c` | 背包/合成界面：88×80 分类栏、336×592 可搜索目录、628×600 真实 MCM 玩家模型（3D 直绘进面板）/护甲/2×2 合成/3×9+9 背包；弹簧入场、涟漪、Tooltip、配方书、右键、Shift 快速移动、保存状态 | `inventory_screen_enter/update/draw`、`InventoryScreen` |
| `screen_assets.c` | 首次启动的资源门禁页：文件夹路径、打开文件夹、jar 名输入框、扫描结果、读取进度、版本错误提示 | `assets_screen_*`、`AssetScreen` |
| `screen_serverinv.c` | 服务器物品栏覆盖层（`I`）：5×9 窗口 0 网格、真实图标/数量、Tooltip、左/右键与 Q 丢弃、光标物品 | `serverinv_*`、`ServerInvScreen` |
| `screen_servers.h/.c` | 多人游戏界面：三段式（全宽服务器列表 / 右下角调试日志面板 Ctrl+C 复制 / 底部 1/3 圆角操作抽屉：连接·编辑·添加·直连·删除·刷新）；双击行直连 | `srv_screen_*` |
| `screen_loading.h/.c` | 连接中覆盖层（进度/失败态） | `load_*` |

### 3.6 账号与认证

| 文件 | 职责 | 关键函数/类型 |
|---|---|---|
| `launcher.h/.c` | 解析原版启动器命令行（与 `LoginDump.java` 同规则）：`--username/--uuid/--accessToken/--userType/--xuid/--clientId`；判定 `msa/mojang/legacy/离线/访客`；**掩码**与剪贴板报告 | `launcher_parse/kind/tag`、`secret_mask`、`launcher_report` |
| `msa.h/.c` | 微软设备码登录状态机（工作线程）：申请设备码 → 轮询授权（遵守 interval、slow_down 退避、expired_token）→ Xbox Live（票据形态自动 4 次尝试）→ XSTS(RETAIL) → Minecraft `login_with_xbox` → 玩家档案；令牌只存内存；HTTP 传输层可替换（`MsaHttpOps`）供测试 | `msa_begin/cancel/snapshot`、`MsaPhase`、`msa_open_url` |
| `skinsite.h/.c` | 第三方皮肤站登录（authlib-injector/Yggdrasil）：站点地址归一化（强制 https）、authenticate 请求、selectedProfile 解析 | `skin_*` |
| `md5.h/.c` | MD5 + Java 离线 UUID（`nameUUIDFromBytes("OfflinePlayer:"+昵称)`，MD5 v3 + IETF variant）、UUID 补连字符 | `md5`、`java_offline_uuid` |
| `credentials.h/.c` | 登录凭证本地保存：DPAPI（`CryptProtectData`，当前用户作用域）+ 自定义 entropy 标签，写 exe 同目录 `credentials.bin`；篡改即解密失败；退出登录删除 | `cred_save/load/delete` |
| `http.h/.c` | WinHTTP 封装：表单/JSON 的 GET/POST、响应头捕获、错误码翻译 | `http_post/http_get`、`HttpResult` |
| `json.h/.c` | 只够用的 JSON 取值器（字符串/数字，含转义） | `json_get_string/number` |
| `trace.h/.c` | 开发者总输出：环形缓冲区、线程安全追加、`>` 请求 / `<` 响应格式、密码字段入缓冲前替换为 `***`、整份复制 | `trace_add/trace_snapshot` |

### 3.7 网络与协议

| 文件 | 职责 | 关键函数/类型 |
|---|---|---|
| `net.h/.c` | TCP（Winsock）+ 服务器列表 Ping：VarInt 读写、帧封装、握手(0x00)→请求→响应(JSON)→Ping/Pong 测延迟；MOTD/版本/人数 JSON 扁平化（颜色码剥离）、文本组件 flatten（用于断线原因） | `net_connect/ping`、`net_varint_*`、`net_frame`、`net_motd_from_json`；协议号 772（1.21.8） |
| `servers.h/.c` | 服务器列表模型：`build/servers.txt`（`名称|地址|端口`）读写、后台探测线程、延迟/状态缓存 | `servers_load/save/refresh` |
| `mcproto.h/.c` | 协议帧编解码：`MrBuf`（VarInt/String/Position/UUID 读）、`MwBuf`（写）、`McCipher`（AES-CFB8 双向状态）；`mc_read_frame/mc_send_frame` 处理压缩层（`VarInt(未压缩长度)+zlib`）与加密 | `mr_*`/`mw_*`、`mc_cipher_begin` |
| `zlib_inflate.h/.c` | 手写 DEFLATE/zlib 解压：stored / 固定 Huffman / 动态 Huffman + LZ77 回引（工具链无 zlib） | `mc_inflate` |
| `crypto.h/.c` | 加密握手三件套：SHA-1（有符号十六进制 server hash）、AES-128 单块 + CFB8（key=IV=共享密钥）、RSA/PKCS#1 v1.5（借 Windows CNG `BCryptEncrypt`，公钥取 DER） | `mc_sha1`、`mc_aes_cfb8`、`mc_rsa_encrypt`、`mc_server_hash`、`mc_random` |
| `join.h/.c` | **联机状态机（工作线程）**：握手(next=2)→登录→[加密握手+`session/minecraft/join`]→[Set Compression]→登录成功→配置阶段（Client Information/Known Packs/Finish）→Play；区块包按**结构**识别（chunkX/Z+NBT 高度图+长度前缀，不依赖版本包 id）；调色板容器小端位流解包（单值/间接/直接三形态），兼容 1.20.x 与 1.21.5+ 两种高度图布局；26.3 分段头含 fluidCount、配置 Known Packs 在 0x0F、Play 包 id 整体后移一位，均已按协议 777 处理；teleport_confirm/player_loaded/chunk_batch_received/tick_end/keep_alive 回应，`health≤0` 自动重生；其他玩家实体表与自身位置上发；`Player Info Update` 全动作解析并提供 Tab 名字列表 | `join_start/cancel/snapshot/fill_world/stream_world`、`join_block_from_state`, `join_inventory`, `join_inventory_click`（state→本地 kind 映射）、`JoinChunk/JoinEntity` |

---

## 4. 关键数据结构

| 结构 | 定义处 | 说明 |
|---|---|---|
| `App` | [app.h](src/app.h) | 全局外壳：窗口/GL 句柄、尺寸与缩放、时钟、所有屏幕实例、`JoinSession`、凭证路径、调度标志 |
| `AppOptions` | [app.h](src/app.h) | 全部命令行开关解析结果（截图/自检/假账号/直连/世界自检等，见 §6.3） |
| `Palette` / `TextStyle` / `Spring` | [m3.h](src/m3.h) | M3 颜色角色、字阶、弹簧积分器 |
| `World` / `Mesh` | [world.h](src/world.h) | 方块数组 + 64 个区块网格 + 水网格；`BlkId = uint16`（kind 索引，0=空气） |
| `Game` / `Pause` | [game.h](src/game.h) | 玩家状态（位置/速度/视角/碰撞标志）、快捷栏、目标块、暂停覆盖层 |
| `LoginInfo` | [launcher.h](src/launcher.h) | 启动器传入的账号信息 + 掩码标志 |
| `MsaSession` / `MsaSnapshot` | [msa.h](src/msa.h) | 登录会话（线程私有）与 UI 读取用快照 |
| `JoinSession` / `JoinSnapshot` | [join.h](src/join.h) | 联机会话：协议阶段、区块缓存（512 槽，按离玩家远近淘汰）、实体表、加密标志、世界↔服务器坐标映射 |
| `MrBuf` / `MwBuf` / `McCipher` | [mcproto.h](src/mcproto.h) | 协议读写游标与 AES-CFB8 流状态 |
| `NetPing` | [net.h](src/net.h) | 服务器探测结果（MOTD/人数/版本/延迟/错误） |
| `McKindDef` | [blocktable.h](src/blocktable.h) | 方块定义：top/side/bottom 贴图层 + 标志位 + 名称 + 染色 |

---

## 5. 核心执行流程

### 5.1 启动流程

```
main (platform.c)
  → mc_logf / set_dpi_aware / CommandLineToArgvW + parse_args
  → RegisterClassExW + CreateWindowExW("MinecraftCWindow", 1280×800 dp 起步, 最小 900×600)
  → create_gl_context (WGL 3.3 core) + gl_load_all + 垂直同步
  → app_apply_size (DPI 缩放) → app_init(opts)
        theme_init → ui_init → text 字体 → world_render_init → 各屏幕 init
        → assets_init：创建 MC-26.2-Assets → 扫描 jar → 命中缓存则直接 OK，
          否则 assets_start 起工作线程解压（贴图 pack + 四个模型目录）
        → 没有资源时屏幕切到 APP_SCREEN_ASSETS（版权门禁）；测试开关可绕过
        → assets_apply：加载 textures.pack → itemdb_init（物品图标数组）
        → 按 AppOptions 直跳：--world/--servers/--login/--settings/--join …
  → 消息循环：PeekMessage → app_frame（update+draw）→ SwapBuffers
```

### 5.2 帧流程（app_frame）

```
计算 dt / fps → assets_poll + （就绪未应用时）assets_apply
按 AppScreen 分发 update：
  ASSETS → jar 名输入、扫描、读取进度；OK 后自动进 MENU
  MENU / LOGIN / SETTINGS / SERVERS → 各自处理 Input、动画弹簧、按钮动作
  GAME → join 快照轮询（必要时 join_fill_world 铺区块）→ game_update（物理/交互）
         或 game_pause_update（冻结）
         或 inventory_screen_update / serverinv_update（背包 / 服务器物品栏）
→ ui_begin → 屏幕 draw → 覆盖层（Snackbar/弹窗/加载层）→ ui_end → SwapBuffers
```

### 5.3 微软登录链路（msa.c 工作线程）

```
POST login.live.com/oauth20_connect.srf        设备码（client_id 00000000402b5328）
  → 悬浮窗显示 user_code + 自动复制 + ShellExecuteExW 打开浏览器
  → 按 interval 轮询 oauth20_token.srf（authorization_pending/slow_down/expired_token）
  → POST user.auth.xboxlive.com/user/authenticate（RpsTicket=d=<token>，4 种形态重试）
  → POST xsts.auth.xboxlive.com/xsts/authorize（RETAIL）
  → POST api.minecraftservices.com/authentication/login_with_xbox（XBL3.0 x=<uhs>;<xsts>）
  → GET  api.minecraftservices.com/minecraft/profile → 昵称 + UUID
  → app 账号卡更新 + credentials.bin（DPAPI）落盘
```

### 5.4 联机进服链路（join.c 工作线程）

```
net_connect → 握手(next=2) → Login Start
  → [在线模式] Encryption Request → SHA1 server hash → sessionserver join → RSA 回包 → AES-CFB8
  → [Set Compression] → Login Success → Login Acknowledged
  → 配置：Client Information → Known Packs(空表；26.3 id=0x0F) → Add Resource Pack(DECLINED) → Finish Configuration
  → Play：position(回 teleport_confirm，26.3 需回显坐标/朝向) → player_loaded → 区块包(结构识别+调色板解码)
         → chunk_batch_finished(回 batch ack) → tick_end/keep_alive 周期回应
         → update_health≤0 → client_command(respawn)
  → join_fill_world：区块按相对坐标铺进 128×384×128 世界 → 重建网格 → 出生点置最高方块上
```

---

## 6. 依赖关系

### 6.1 模块依赖（头文件包含，→ 表示"依赖于"）

| 模块 | 依赖 |
|---|---|
| platform | app, gl_loader, log, os, pngsave |
| app | game, credentials, join, screen_loading, screen_servers, servers, launcher, login, menu, settings, m3, msa, skinsite, gl_loader, log, md5, os, trace, text, ui |
| menu / login / settings / screen_servers | ui, widgets, text, m3, log, os, trace（各取所需） |
| game | world, gfx3d, gl_loader, widgets, ui, texture, log, m3 |
| world | blocktable, gl_loader, gfx3d, texture, log |
| join | net, mcproto, zlib_inflate, crypto, http, world, blocktable, log, trace |
| mcproto | crypto, zlib_inflate, log, trace |
| msa / skinsite | http, json, trace, log（skinsite 另有 md5） |
| credentials | log, trace（+ 系统 crypt32） |
| net / servers | json, log, trace |
| ui | gl_loader, text, log, m3 |
| texture | gl_loader, log（+ 系统 windowscodecs/ole32） |
| blocktable | texture（仅 `TexLayer` 类型） |
| theme / m3 | 无（叶子） |
| json / md5 / zlib_inflate / crypto / pngsave / log / gl_loader | 无项目内依赖（叶子） |

依赖方向严格自上而下（平台→渲染→协议→业务→屏幕→app），无循环包含；`app.c` 是唯一知晓全部模块的聚合点。

### 6.2 外部依赖（仅系统库）

| 库 | 用途 |
|---|---|
| opengl32 | GL 上下文与 3.3 入口点 |
| gdi32 / user32 / shell32 | 字形光栅化 / 窗口与输入 / 打开浏览器 |
| winhttp | 微软登录与皮肤站 HTTPS |
| windowscodecs / ole32 | WIC 解码 PNG 贴图 |
| ws2_32 | TCP（服务器 Ping 与联机） |
| bcrypt | CNG RSA 加密（加密握手） |
| crypt32 | DPAPI 凭证保护 |

工具链：MinGW-w64 gcc（`build.bat` 自动探测 `C:\mingw64` 等常见路径）。Python 仅用于 tools/ 的生成器与测试向量，不是构建必需。

---

## 7. 构建、运行与测试

### 7.1 构建

```bat
build.bat            :: 构建 build\MinecraftC.exe
build.bat run        :: 构建并启动
build.bat shot       :: 构建 + 离线渲染 100 帧存 build\menu.png
build.bat test       :: 构建 + 全部测试（见 7.3）
build.bat console    :: 控制台子系统构建（stderr 可见）
build.bat clean      :: 删除 build\
```

PowerShell 等价：`.\build.ps1 [-Run] [-Screenshot] [-Test] [-Console] [-Clean]`。
链接报 `Permission denied` = exe 还在运行，先关窗口。

### 7.2 运行方式

- 直接双击 `build\MinecraftC.exe`（访客身份），或由支持原生可执行文件的启动器传参；
- 原版启动器参数（`--username/--uuid/--accessToken/--userType/--xuid/--clientId`）完全兼容 `LoginDump.java` 规则；
- 首次运行生成 `build/servers.txt`（两个示例服务器）；登录成功写 `credentials.bin`（DPAPI 加密）。

### 7.3 常用调试开关

| 开关 | 作用 |
|---|---|
| `--world` / `--world-test` | 直接进世界 / 无窗口跑世界物理自检 |
| `--mobs` / `--entity-gallery` | 4 个演示实体 / 天空平台 8 只生物模型检查 |
| `--third-person` / `--saves` / `--save-test` | 第三人称启动 / 打开存档页 / 存档往返自检 |
| `--servers` / `--join host[:port]` | 直接进服务器列表 / 启动即连服拉区块 |
| `--login` `--login-mode 0|1|2` `--fake-code ABCD-1234` | 登录页相关截图/调试 |
| `--fake-account Name` / `--fake-error msg` | 假装已登录 / 假装登录失败 |
| `--settings` / `--dev-warning` / `--dev-mode` / `--trace` | 设置页、红色警告面板、开发者模式、总输出 |
| `--screenshot a.png --frames n` | 无窗口离屏渲染截图 |
| `--selftest` | 35 项脚本化 UI 自检（写 mc.log） |
| `--msa-probe` | 真联网跑一次设备码申请+14 秒轮询 |

### 7.4 测试体系（`build.bat test` 依次执行）

| 测试 | 验证对象 |
|---|---|
| `--selftest` | 全界面脚本化点击，35 项断言 |
| `cred_test` | DPAPI 往返、无明文落盘、篡改拒绝、退出删除 |
| `crypto_test` | SHA-1（FIPS 180 向量）、AES-128（FIPS-197）、CFB8 往返、server hash 对拍 Python、RSA 与 CNG 互验 |
| `inflate_test` | 手写解压器 vs Python zlib 的 stored/固定/动态 Huffman 流 |
| `mcproto_test` | VarInt/字符串/帧封装与压缩帧 |
| `join_test` | 回环假服务器跑 登录→配置→Play→2 区块，断言解码与世界填充 |
| `net_test` | VarInt/帧 + 回环假服务器完整 Ping/Pong |
| `--world-test` | 走路 5 格、落地、射线命中、破坏/放置+区块重建 |
| `json_test` / `msa_test` / `mask_test` / `skin_test` | 真实返回格式取值 / 假传输全链路断言 / 掩码不泄露 / 皮肤站地址归一化与响应解析 |
| `entity_test` | 加载全部 `.mcm`，校验 `entityvisual.c` 的主层/婴儿层/羊毛叠加层，检查关键模型零件/四边形数 |
| `--save-test` | MCSV 写→扫描→读→删往返，断言方块/位置/朝向/飞行状态 |

离线联机验证：`build\fake_server.exe 25601` + `build\MinecraftC.exe --join 127.0.0.1:25601`。

---

## 8. 重要设计约定

1. **单图元渲染**：一切图形（圆、图标、进度条、插画）都是圆角矩形的组合；唯一例外是文字字形。
2. **凭证安全**：界面只显示掩码值（首尾各 1 字符）；剪贴板报告同样掩码；完整值仅开发者验证模式下进 `mc.log`；`credentials.bin` 用 DPAPI 加密，换用户/换机器解不开。
3. **版本无关协议**：区块包按结构识别而非包 id；高度图两种布局都试，以"分段数据正好吃完"为判据。
4. **dp 坐标系**：UI 全部以 dp 布局，`ui_scale = dpi × 窗口适配系数(0.70–1.45)`，渲染时才转像素。
5. **线程模型**：网络一律在工作线程，UI 只读快照；`trace` 环形缓冲线程安全。
6. **生成代码不手改**：`blocktable.c`（方块表，26.3 state 表由 `BlockDump.java` 从玩家自己的 jar 反射导出）、`entityvisual.c`（实体视觉映射）与 `inflate_vectors.h`（测试向量）由脚本/工具生成；`.mcm` 由 `EntityDump.java` 生成。
7. **已知边界**：在线模式服务器还需 `hasJoined` 校验配合真实令牌；state→方块只映射常见前 32 个，完整映射待读配置阶段注册表；世界存档、视锥剔除在第四阶段排期中。
