# Minecraft C

用 C11 从零写的《我的世界》，UI 走 Material Design 3 Expressive 风格，**所有图形只用一个图元：圆角矩形**。
零第三方库：窗口用 Win32，渲染用 OpenGL 3.3（自己加载入口点），字体用 GDI 现造字形图集，
网络用 WinHTTP，PNG 截图自己写。

* **第一阶段（已完成）**：主菜单。
* **第二阶段（已完成）**：微软账号登录 —— 登录页 + 设备码悬浮窗口 + 打开浏览器，拿到真正的 Minecraft 档案；
  设置页里的「开发者验证模式」（红色警告面板保护）。
* **第三阶段（已完成）**：3D 世界 —— 方块地形、贴图、第一人称行走、破坏/放置。
* **资源自备 + 玩法模式（已完成）**：不内置任何 Mojang 贴图/模型；首次启动创建资源文件夹，
  读取玩家自己的 26.2（兼容 26.3）客户端 jar，生成「方块模型 / 物品模型 / 实体模型 / 音效」
  四个目录；生存/创造模式切换；服务器物品栏同步与点击。
* **背包与合成（已完成）**：6 个分类页、613 项物品目录、搜索、2×2 合成 + 配方页、
  护甲槽、玩家模型、Tooltip、整理、落盘持久化。
* 第四阶段（进行中）：多人联机 —— 服务器列表、握手、进服拉区块、服务器物品栏已通；
  完整注册表映射与容器窗口在下一步。

![主菜单](build/shot-menu.png)
![3D 世界](build/shot-world.png)
![资源门禁](build/shot-gate.png)
![实体模型](build/gallery.png)

---

## 1. 现在能做什么

| 模块 | 状态 |
|---|---|
| Win32 窗口 + OpenGL 3.3 core 上下文（手写入口点加载，无 GLAD/GLEW） | ✅ |
| 圆角矩形渲染器：四角独立半径、旋转、竖向渐变、描边、柔和阴影、**圆角裁剪** | ✅ |
| 字体：GDI 字形图集（R8 纹理），真中文、真字重，**不打包任何字体文件** | ✅ |
| M3 设计令牌：颜色角色、15 档字阶、10 档圆角、弹簧参数、状态层 | ✅ |
| 主菜单：品牌栏、标题区、四档按钮、账号卡、世界预览 | ✅ |
| 交互：悬停 / 按下 / 焦点环 / 键盘导航 / 悬停手型光标 / Snackbar | ✅ |
| 启动器参数（对齐 `LoginDump.java`）：账号卡 + 详情弹窗 | ✅ |
| **微软设备码登录**：登录页 → 申请验证码 → 打开浏览器 → 悬浮窗口显示/复制验证码 → 轮询授权 | ✅ |
| **后续链路**：MSA 令牌 → Xbox Live → XSTS → Minecraft 服务 → 玩家档案（用户名/UUID） | ✅ |
| 登录后主菜单显示真实账号（名称、正版标、账户信息弹窗、退出登录） | ✅ |
| **设置页 + 开发者验证模式**：左侧胶囊开关，开启前弹红色渐变警告面板 | ✅ |
| **开发者专属第二项「登录总输出」**：登录时浮出总输出窗口，记录全部请求/响应，可一键复制 | ✅ |
| **离线账号**：昵称 → Java 离线 UUID（MD5 v3），无需密码 | ✅ |
| **第三方皮肤站**：authlib-injector / Yggdrasil 登录（Blessing Skin、LittleSkin…） | ✅ |
| 离线测试：JSON 解析、整条登录链路、脚本化 UI 自检、离线截图 | ✅ |
| **3D 世界**：128×96×128 方块地形（噪声生成、沙滩/雪线/矿脉/树），分区块网格 | ✅ |
| **资源自备**：启动创建文件夹 → 读取玩家自己的 26.2/26.3 客户端 jar → 贴图缓存 + 模型目录 | ✅ |
| **贴图**：从 jar 解出的方块/物品贴图走 WIC 解码 + `GL_TEXTURE_2D_ARRAY`，exe 内零 Mojang 资源 | ✅ |
| **实体模型**：从客户端 jar 导出全部 361 个模型层（生物/护甲/船等）为自有 `.mcm`，C 端加载、贴图、通用行走/头部动画 | ✅ |
| **第一人称玩家**：AABB 碰撞、重力/跳跃/游泳/飞行、鼠标视角、准星、快捷栏 | ✅ |
| **生存 / 创造**：暂停页切换；生存消耗方块、破坏掉落、不能飞，创造无限放置、可飞行 | ✅ |
| **破坏 / 放置方块**：射线选块 + 选中框 + 局部重建区块网格 | ✅ |
| **服务器物品栏**：解析注册表 + Window Items / Set Slot，显示真实物品与中文名，点击/丢弃发 Window Click | ✅ |
| **暂停界面**：继续 / 杂七杂八 / 设置，世界在遮罩后冻结，不回到主菜单 | ✅ |
| **背包 / 合成界面**：分类页、613 项可搜索目录、2×2 合成 + 配方页、护甲、玩家模型、Tooltip、整理、`inventory.dat` 持久化 | ✅ |
| 多人联机 | ⬜ 第四阶段 |

---

## 1.5 首次启动：放入你自己的客户端 jar（版权合规）

程序**不内置任何 Mojang 贴图或模型**（`assets/`、`models/`、嵌入资源都已删除）。
第一次启动会先出现「游戏资源」页：

1. 程序在 exe 所在目录创建 `MC-26.2-Assets\`（exe 在桌面就是桌面上的文件夹）。
2. 把你的《我的世界》Java 版 **26.2**（兼容 **26.3**）客户端 jar 放进这个文件夹。
   如果文件名不是常规的 `26.2.jar`，直接在输入框里手动填写也行。
3. 点「读取资源」，程序读取 jar 里的 `version.json` 校验版本，然后解出：
   * `textures.pack`：方块/物品/实体贴图缓存（只在本机，删除后会重新读取）
   * `方块模型\`：`models/block` 的全部 JSON + `贴图索引.txt`
   * `物品模型\`：`items/` 与 `models/item` 的全部 JSON + `贴图索引.txt` + `名称索引.txt`
   * `实体模型\`：运行 `build.bat entity` 后由 `tools/entitydump` 把你客户端里的
     361 个模型层（`minecraft:cow#main` 这类）转成自有 `.mcm`，C 端直接加载；
   * `音效\`：占位，暂未实现
4. 完成后自动进主菜单；之后启动会命中缓存，不再重复解压。

配套代码：`mczip.c`（ZIP 中央目录 + raw DEFLATE）、`gameassets.c`（校验/解压/缓存/四目录）、
`screen_assets.c`（门禁页）、`itemdb.c`（物品图标与语言名）。

---

## 2. 构建与运行

只依赖 MinGW-w64 的 gcc 和系统库（`opengl32/gdi32/user32/shell32/winhttp`）。

```bat
build.bat            :: 构建 build\MinecraftC.exe
build.bat run        :: 构建并启动
build.bat shot       :: 构建 + 离线渲染 100 帧，存 build\menu.png
build.bat invshot    :: 构建 + 渲染背包演示截图 build\inventory.png
build.bat test       :: 构建 + UI 自检 + JSON 解析测试 + 登录链路测试 + 背包测试
build.bat console    :: 控制台子系统构建，stderr 直接可见
build.bat entity     :: 从 build\MC-26.2-Assets\*.jar 生成实体模型 .mcm（需要 JDK）
build.bat icons      :: 把心形/鸡腿 SVG 光栅化到 build\icons.png（看形状用，不启动游戏）
build.bat gallery    :: 实体画廊截图 build\gallery.png（天空平台 8 只生物）
```

生存 HUD 的演示截图：`set MC_HUD_DEMO=1` 后运行 `build.bat gallery` 之类的世界截图，
或直接 `build\MinecraftC.exe --world --screenshot build\hud.png --frames 120`；
`MC_HUD_DEMO` 会把面板设成 13.5 血 / 7 饱食 / 17 级、62% 经验。

PowerShell 版：`.\build.ps1`（`-Run -Screenshot -Test -Console -Clean`）。
被执行的策略拦下时用 `powershell -ExecutionPolicy Bypass -File build.ps1`。

> 如果 `build\MinecraftC.exe` 正在运行（哪怕被别的用户/管理员权限启动），链接会报
> `cannot open output file ...: Permission denied` —— 先关掉游戏窗口再构建。

窗口默认 1280×800 dp（客户区按 DPI 放大），最小 900×600，可缩放；布局在单栏 / 双栏之间自动切换。

---

## 3. 微软账号登录（第二阶段）

### 3.1 流程

```
[主菜单] 账号卡上的「登录」 或 右上角头像
        ↓
[登录页] 点「登录」
        ↓
POST https://login.live.com/oauth20_connect.srf     （设备码）
        ↓ 拿到 user_code / verification_uri / interval / expires_in
自动打开默认浏览器 + 弹出悬浮窗口（验证码已自动复制到剪贴板）
        ↓
每秒轮询 POST https://login.live.com/oauth20_token.srf
        ↓ 用户授权后拿到 MSA access_token
POST https://user.auth.xboxlive.com/user/authenticate      （Xbox Live）
        ↓
POST https://xsts.auth.xboxlive.com/xsts/authorize         （XSTS，RETAIL）
        ↓
POST https://api.minecraftservices.com/authentication/login_with_xbox
        ↓
GET  https://api.minecraftservices.com/minecraft/profile    （用户名 + UUID）
        ↓
[主菜单] 账号卡变成「昵称 / 微软账户 · 已登录 / 正版」
```

* client id 用的是公开的 Xbox 应用 `00000000402b5328`（公共客户端，本来就没有密钥）。
* 设备码接口是 v1 的 `login.live.com`，作用域 `service::user.auth.xboxlive.com::MBI_SSL`，
  所以 `RpsTicket` 用 `d=<token>` 形式；XSTS/Minecraft 的请求体与官方文档一致
  （`XBL3.0 x=<uhs>;<xsts token>`）。
* 轮询遵守 `interval`，遇到 `authorization_pending` 继续等、`slow_down` 自动加间隔、
  `expired_token` 报「验证码已过期」；总超时取服务端给的 `expires_in`。
* 令牌**只存在内存里**，退出程序即失效；不写注册表、不写文件。
* 失败原因会直接显示在弹窗里（HTTP 状态 + 服务端原文，或 WinHTTP 的网络错误码），
  同时写进 `build\mc.log`，例如：

```
msa: xbl failed http=400 {"Identity":"0","Message":"..."}
```

### 3.2 Xbox Live 返回 401 空响应怎么办

user/auth.xboxlive.com/user/authenticate 如果回 401 且**响应体为空**，说明请求没走通服务
本身的逻辑（真正的 XBL 拒绝一定带 {XErr:...} 的 JSON）。常见来源：代理 / 安全软件
（火绒之类）拦截了 *.xboxlive.com，或票据形态不被接受。

为此做了两件事：

* **响应头也进总输出**：失败时会多一行 响应头: …，能看到 Server:、WWW-Authenticate:
  等，一眼区分「真·XBL 401」和「中间设备 401」；
* **票据形态自动尝试 4 次**（每次失败会记一行 [msa] Xbox Live 认证尝试 n/4）：
  d= + x-xbl-contract-version → d= 不带契约头 → 无前缀 → 	=。
  哪一次成功，后面就直接用那一种。

失败时弹窗现在会写：Xbox Live 拒绝了令牌（HTTP 401，空响应）… 详见总输出。

### 3.3 关于「浏览器打不开 / 要管理员」

默认浏览器由 `ShellExecuteExW` 拉起：显式传入程序所在目录作为工作目录（从失效的快捷方式
启动时，工作目录非法会让 ShellExecute 报「拒绝访问」，看起来就像需要管理员权限），
失败再退回 `cmd /c start "" <url>`。

如果系统里装着 HIPS/杀毒（火绒之类）拦住了「未签名程序拉起浏览器」，仍然可能失败。
这时弹窗会提示，并且：

* 验证码那块的右上角一直显示要访问的地址 `https://www.microsoft.com/link`；
* 「复制验证码」按钮会把它放进剪贴板，手动打开浏览器粘贴即可；
* 失败信息写在 `build\mc.log`（`msa: browser launch refused ...`）。

登录只要浏览器这边授权完成，游戏会自动继续，不需要回到游戏点任何东西。

### 3.4 登录相关的调试开关

| 选项 | 说明 |
|---|---|
| `--login` | 启动直接进登录页（截图/调试用） |
| `--fake-code ABCD-1234` | 用假验证码打开悬浮窗口，不联网、不开浏览器（截图用） |
| `--fake-account TestSteve` | 假装已登录，看登录后的主菜单与账户弹窗 |
| `--msa-probe` | 真联网跑一次设备码申请 + 轮询 14 秒，结果写 `mc.log` |

---

## 4. 账号信息的掩码规则

界面上**永远不会出现完整的凭证**，这是硬规则，没有开关：

| 项 | 显示成 | 说明 |
|---|---|---|
| 访问令牌 | `E…J` | 只保留首尾各 1 个字符 |
| UUID | `0…5` | 同样只保留首尾各 1 个字符（它一样能定位账号） |
| XUID | `2…0` | 同上 |
| 用户名 / 登录方式 / 站点 | 完整 | 这些本身不是凭证 |

* 「复制全部」得到的文本走同一套掩码，粘出去也不会泄露；`mask_test` 会断言
  「报告里不含完整令牌 / UUID / XUID」；
* 两字符以内的值显示 `••`，空值显示「（未提供）」；
* 旧的 `--full` 参数保留但**不再有任何显示效果**——完整值只出现在「开发者验证模式」的
  `mc.log` 里（那条红色警告面板就是为它准备的）。

![登录消息（掩码后）](build/menu-launcher.png)

## 5. 设置页与开发者验证模式

![设置页](build/shot-settings.png)

主菜单的「设置」进入设置页。目前只有一项 —— 「开发者选项 → 开发者验证模式」，其余设置排在第三阶段。

* **开关**：M3 胶囊开关，位于行内**左侧**（轨道 52×32dp，手柄 16dp → 24dp，选中用 primary）。
  整行都可点击；`Tab` 聚焦后 `Enter`/`Space` 切换。
* **开启前必须确认**：点开关先弹警告面板，点「我已了解，开启」后开关才真正点亮。
* **关闭不需要确认**：再点一次立即关闭。

红色的警告面板（按你的要求做的形态，在 M3 里属于「破坏性确认」）：

* 黑色 78% 遮罩铺满窗口；
* 面板本体是 `errorContainer → 近黑` 的竖向渐变、28dp 圆角、1dp 高光描边，四周一圈红色柔光；
* 左边是用圆角矩形拼出来的感叹号，右边标题 + 正文（原文照搬）：

> 警告：开启调试模式后，日志或其他部分输出可能会输出您的账号凭证。请勿开启 OBS 或其他录屏软件并发布到视频平台及其他平台上，这么做可能会导致您的账号凭证泄露。

* 动作区：`取消`（文字按钮，onErrorContainer）+ `我已了解，开启`（浅粉填充 + 深红文字）。

![警告面板](build/settings-warning.png)

开启之后确实会发生警告里说的事，不是装饰：

* `build\mc.log` 立刻多一行 `dev: account ...` / `dev: launcher ...`，里面是**完整**的 accessToken / Minecraft 令牌；
* 之后每次登录成功也会记一条 `dev:`；
* 只在本次运行有效 —— 不写注册表、不写配置文件，退出即恢复；关掉开关后不再输出。

关闭状态（同一页）：

![开发者模式已开启](build/settings-on.png)

设置页相关调试开关：`--settings`（直接进设置页）、`--dev-warning`（直接弹红色面板）、
`--dev-mode`（假装已开启，看开启后的页面）。

### 4.1 开发者专属的第二个选项：登录总输出

开发者验证模式打开后，设置页会多出第二行 —— 「登录总输出」。打开它以后，**登录阶段会浮出
一个总输出窗口**（登录页底部也有一个「总输出」按钮可以随时叫出来）：

![总输出窗口](build/login-trace.png)

* 记录的是**所有收到的信息**，不限于 JSON：每一行一条，`>` 是请求（方法/地址/请求体），
  `<` 是响应（HTTP 状态 + 完整响应体，超长会标注「被截断」），另有各阶段的状态迁移；
* 列表可用滚轮滚动（右侧有滚动条），长行省略显示，**「复制全部」**把整份输出按行放进剪贴板；
* 密码字段在进入缓冲区前就被替换成 `"password":"***"`，即使开着总输出也不会看到密码；
* 只有「开发者验证模式 + 登录总输出」都开着才会记录，关掉任意一个就不再产生数据，
  退出游戏也不会留下。

对应开关：`--trace`（启动即开启两项）、`--login-mode 0|1|2`（直接进某个登录方式）、
`--login --fake-code ABCD-1234 --trace` 可以离线看这个窗口的效果。

## 6. 三种登录方式

登录页顶部是 M3 连接式分段按钮：`微软账户` / `离线账号` / `皮肤站`。

### 6.1 离线账号

输入昵称即可，不需要密码、不联网。UUID 用 Java 的离线规则现算：
`UUID = nameUUIDFromBytes("OfflinePlayer:<昵称>")`（MD5 + version 3 + IETF variant），
和原版启动器/PCL 交给服务器的完全一致，所以服务器会认成同一个玩家。
账号信息里 `accessToken = UUID`（去掉连字符），这就是 LoginDump 里说的「离线登录」形态。

![离线账号](build/login-offline.png)

### 6.2 第三方皮肤站

站点地址、账号、密码 → 走 skin site 的 authlib-injector 接口：

```
POST https://<站点>/api/yggdrasil/authserver/authenticate
{"agent":{"name":"Minecraft","version":1},"username":"...","password":"...","requestUser":false}
→ accessToken + selectedProfile{id,name}
```

* 站点地址可以写 `littleskin.cn`，也可以写 `https://littleskin.cn` 或完整的
  `https://xxx/api/yggdrasil`；只接受 https，http 会被拒绝（密码不能明文上路）。
* 返回的 `id` 会补成带连字符的 UUID，`name` 作为账号名，令牌存内存。
* 失败时弹窗里直接显示站点返回的 `errorMessage`。

![皮肤站](build/login-skin.png)

> 说明：这里完成的是「拿到该站点的账号与令牌」。真正让游戏用这套皮肤/披风，
> 还需要启动时挂 authlib-injector（第三阶段接入时再处理）。

## 7. 3D 世界（第三阶段）

主菜单「单人世界」直接进世界。**全部内容都是方块**，贴图来自你自己放进
`MC-26.2-Assets\` 的客户端 jar（`gameassets.c` 解成 `textures.pack`，再由
`texture.c` 上传成纹理数组；找不到就用洋红棋盘格占位）。工程里没有一张 Mojang 贴图。

![3D 世界](build/shot-world.png)

### 7.1 做了什么

* **地形**：128×96×128 方块，4 个八度的值噪声叠山脊噪声；海平面 y=34，水面以上是草/沙，
  高过 y=62 变成雪；地下按深度放石头、砂砾、煤、铁，y=0 是基岩；海平面附近的草方块上长橡树。
* **网格**：按 16×16 区块切分，只生成可见面（相邻是不透明方块就不生成），
  每块一个 VBO+IBO，本次种子约 14 万三角形；水单独一个网格、最后一遍带混合渲染。
  顶点存的是**区块局部坐标**，绘制时用 `u_chunk` uniform 加偏移；滑窗/换区块时
  未离开视野的网格不用重传，也不再出现「旧区块的网格画在新坐标上」。
* **贴图**：`GL_TEXTURE_2D_ARRAY`，一层一张 16×16，`GL_NEAREST` + mipmap，完全没有图集接缝。
  灰度贴图（草方块顶面、树叶）加载时按生物群系颜色染色（#91bd59 / #48b518），
  已带颜色的贴图不会二次染色。物品图标来自同一个 jar 的 `textures/item`。
* **玩家**：0.6×1.8 的 AABB，轴分离碰撞 + 单格自动上台阶；相机在 20 Hz 物理 tick 之间做位置插值（不再一顿一顿）；重力 28、跳跃初速 8.6、
  走路 4.4（Ctrl 或双击 `W` 冲刺 5.9，疾跑时 FOV 72→79）、水里减速并可上浮、空中惯性按原版 0.91（跳跃后水平速度自然衰减，不额外加阻尼）、**疾跑跳起时按原版额外获得 0.2 格/刻的前向速度**、`F5` 切换第三人称、`F` 切换飞行（仅创造模式）。
* **交互**：视线射线（步长 0.02，射程 6）选块，画 12 条边的选中框；
  左键破坏、右键放置（放置前先检查不会把自己卡住），改完只重建受影响的区块。
* **光照（按原版逆向）**：每个方块列从天空往下算 0–15 的 **SkyLight**，不透明方块挡光，
  树叶/水每层衰减 1；太阳亮度由 `day_time` 的 celestial angle 驱动（默认正午 6000 tick，
  20 tick/秒走昼夜）。树冠、悬空方块下面的地面会变暗，空地才是亮的。
  着色器走原版 `terrain.*` / `lightmap.fsh` 那套流程重写过，细节见 7.9。
* **太阳**：贴图来自玩家自己 jar 的 `environment/celestial/sun.png`，黑底按亮度转透明；
  太阳沿原版东升西落角度移动，天空里能直接看到。
* **天空渐变**：按视角投影地平线，天顶深蓝 → 地平线浅蓝；太阳低时地平线会带暖橙色，
  雾色随昼夜同步。
* **HUD**：准星、9 格快捷栏（1-9/滚轮切换）、方块名、模式与飞行状态、`F3` 调试信息。
* **生存栏（参考稿重做，扁平胶囊）**：血条、饱食度、经验条直接浮在快捷栏上方，**没有底板**；
  三条都是全圆角胶囊，浅薰衣草色轨道（`#F0E9FF`）+ 1.5dp 中性描边（`#938F99`），
  填充分别为珊瑚红（`#F58686`）、奶油黄（`#FFDB94`）、薄荷绿（`#95FF8E`），
  纯色、无渐变、无高光；填充与轨道左端齐平，右端是半圆帽。血条和饱食度并排，
  经验条在下方、左右各内缩 10dp。HUD 不再画心形/鸡腿图标，只靠颜色和位置区分
  （`svgicon` 模块保留，`build.bat icons` 仍可单独出图）。
  数据在联机时来自服务器的 `Update Health` / `Set Experience`；血量 ≤4 时只有填充闪烁，
  饱食度 ≤6 时整条轻微上下抖动，参考原版 `Gui.renderPlayerHealth / renderFood /
  renderExperienceBar`。等级数字直接画在经验条内部，用深墨色（`#40394D`），不加徽章。

![生存 HUD](build/hud.png)

### 7.1.1 26.3 全量方块表、破坏时长与破坏材质

* **方块表重建**：`tools/gen_blocktable26.py` 直接读 26.3 客户端 jar 里的
  1300 张方块贴图 + `BlockDump` 导出的状态表，**一个方块一个 kind**
  （1284 个 kind / 35723 个状态，之前是 599 个按贴图合并的 kind）。每个 kind
  保留注册名、真实贴图层和平均色，状态表按方块名精确映射，不再把新方块静默降级成石头。
* **硬度来自原版**：`BlockDump` 新增 `--blocks` 输出，反射
  `BlockBehaviour.Properties.destroyTime` 与 `requiresCorrectToolForDrops`，
  生成到 `McKindDef.hardness / requires_tool`。校验工具 `tools/blocktable_test.c`
  会检查贴图层范围、名字重复、硬度合法、35723 个状态全部落在 kind 范围内
  （当前输出：15 个不可破坏、183 个瞬间破坏、470 个需要正确工具，PASS）。
* **破坏时长按原版公式**：按住左键累计，逐刻使用
  `speed / hardness / (canHarvest ? 30 : 100)`（`BlockBehaviour#getDestroyProgress`），
  铁镐/斧/锹速度 6，空手 1，错误工具按空手；不需要工具的方块（泥土、树叶等）
  走 30 的分母，所以空手挖泥土是 0.75 秒而不是 2.5 秒。创造模式仍然点击即碎。
* **破坏材质**：jar 里的 `destroy_stage_0..9.png` 已加入贴图层；破坏时在目标方块外面
  画一层带混合的裂纹立方体（`world_draw_break`），进度 → 阶段 0..9，和原版一致。
* **卡顿修复**：原来每次改动方块都会把**全世界**的水网格重建一遍
  （`world_touch` 里 64 个区块全量循环），这是极端卡顿的主因；现在水也有
  每区块独立网格，改一个方块只重建 3×3 个区块。

![方块表与破坏裂纹](build/break.png)


![原版太阳](build/sun.png)

![天空光与太阳照地](build/sunlight.png)

![天空渐变](build/sky-gradient.png)

### 7.2 操作

| 键 | 作用 |
|---|---|
| `W A S D` | 移动 |
| 鼠标 | 转视角（进入世界后自动锁定并隐藏光标） |
| `空格` | 跳跃 / 飞行上升 / 水里上浮 |
| `Ctrl` / 双击 `W` | 疾跑（视野变宽） |
| `Shift` | 潜行（视角降低 1.62→1.27，碰撞箱高 1.8→1.5）/ 飞行下降 |
| `F5` | 第一人称 / 第三人称切换 |
| `F2` | 截图到 `screenshots/shot-<时间>.png`，聊天栏显示实际路径 |
| `F` | 切换飞行（仅创造模式） |
| `左键` / `右键` | 破坏 / 放置方块 |
| `1`-`9`、滚轮 | 选快捷栏 |
| `Tab`（按住） | 联机玩家列表（名字、在线人数） |
| `I` | 服务器物品栏（联机时） |
| `Q`（服务器物品栏里） | 丢弃鼠标所指的一格（Shift+Q 整堆） |
| `F3` | 调试信息 |
| `Esc` | 暂停（世界冻结，鼠标解锁）；再按一次继续 |

### 7.3 相关开关

* `--world`：启动直接进世界（截图/排查用）。
* `--world-test`：无窗口跑一遍世界自检 —— 生成、模拟两秒走路、验证落地、
  向下射线找地面、破坏 + 放置 + 区块重建，结果写 `mc.log`。

设置页新增「渲染与边界雾」：

![渲染与边界雾](build/settings-view.png)

* **区块渲染距离**：2–8 个区块（世界是 8×8 区块；8 = 全画）；
* **雾开始 / 雾结束**：8–180 / 32–240 格，默认 70 / 170，结束距离始终自动保持比开始至少远 16 格；
* 三项都可以鼠标拖动，松开即生效并写入 `build\settings.txt`，下次启动自动恢复；
* 3D 世界每帧按玩家所在区块裁剪，超出渲染距离的区块不再提交绘制；雾仍按开始/结束
  距离平滑过渡到天空色。

### 7.4 暂停界面

游戏里按 `Esc` **不再直接回主菜单**，而是把世界冻住、盖一层中性遮罩，弹出暂停面板：

![暂停](build/world-pause.png)

* 面板内容：`已暂停`、种子 / 坐标 / 三角形数、三个按钮 **继续 / 杂七杂八 / 设置**，
  以及底部一个 `回到出生点`。
* 背景只有一层 62% 的深色遮罩 —— 没有菜单那套绿/蓝渐变，也没有世界预览插画；
  3D 场景原地冻在后面，暂停期间物理、破坏、放置都不再推进。
* `继续` 回到游戏并重新锁定鼠标；`设置` 进设置页，`Esc` 从设置返回时**回到暂停状态**，
  而不是主菜单。

**杂七杂八**（第二个按钮）里放的是不该挤进主设置的东西：

![杂七杂八](build/world-misc.png)

| 项 | 作用 |
|---|---|
| 飞行模式 | 开关，等于游戏里按 `F` |
| 调试信息（F3） | 开关，等于按 `F3` |
| 重新生成世界 | 立刻换一个种子重建地形（约 0.3 秒） |
| 回到主菜单 | 真正离开世界（会释放鼠标） |
| 返回 | 回到暂停面板 |

> 顺手修了一个渲染层的真 bug：3D 通道会给自己的绘制关掉 `GL_BLEND`，而 2D UI 批量只在初始化时
> 设过一次混合状态 —— 于是游戏内的半透明色（遮罩、悬停状态层、禁用按钮）全被当成不透明画，
> 遮罩变成纯黑、悬停层直接盖住按钮文字。现在混合/深度状态改在每次批量刷新时设置。

### 7.5 背包与合成界面

游戏里按 `E` 打开。这是把网页版的背包/合成界面按同一套 M3 Expressive 语言搬进 C：
三个面板一行居中（88×80 分类栏、336×592 可搜索物品目录、628×600 角色 + 合成 + 背包），
所有颜色走颜色角色，所有形状仍是圆角矩形。

（背包截图需要你自己放 jar 后运行 `build.bat invshot` 生成，避免仓库里带 Mojang 贴图。
下面这张是真实运行截图：角色预览已经是原版 `player#main` 模型，不再是圆角矩形拼的人。）

![背包与合成](build/inventory.png)

**布局**

* 左栏 6 个 88×80 分类页（全部 / 建筑 / 自然 / 功能 / 装饰 / 材料），第 3 个刻意压住目录面板，
  绘制顺序在面板之后，所以它真的盖在上面；
* 中间 336×592：`搜索...` 描边输入框 + search 图标 + 分割线；下面是 68×68 物品网格
  （4 列，613 项：598 个方块 + 15 个合成物品/装备），滚轮或右侧滚动条浏览；
* 右侧 628×600：真实 MCM 玩家模型（3D 直绘进面板，默认 Steve 皮肤；头部跟随鼠标/玩家；护甲外观暂未叠加，护甲槽/点数照常显示）、4 个护甲槽、2×2 合成格 + 箭头 + 输出格、
  3×9 物品栏、9 格快捷栏；所有 9 格一行都是同一个横向容器；
* 所有物品格、分类页、按钮都有状态层、轻微缩放和点击涟漪；悬停 0.12 秒弹 Tooltip
  （名称 / 分类 / 数量 / 描述 / 操作提示）。

**能做什么**

| 操作 | 行为 |
|---|---|
| 目录左键 / 右键 | 取一组 / 取一个（真实写入背包；满了会提示） |
| 背包左键 | 拿起 / 放下 / 合并 / 交换 |
| 背包右键 | 拿一半 / 放一个 |
| `Shift` + 点击 | 主背包 ↔ 快捷栏，护甲/合成格 → 主背包 |
| 点击护甲槽 | 只能放对应部位；铁头盔/胸甲/护腿/靴子分别 +2/+6/+5/+2 护甲 |
| 点击输出格 | 合成一次；`Shift` 点击把所有能合成的次数一次做完 |
| `物品 / 配方` | 目录与配方书切换；点配方卡会自动从背包取 1 个材料放进 2×2 |
| `整理` | 主背包和快捷栏**分别**排序、合并同类堆叠，不会把快捷栏搬空 |
| `保存` / `Ctrl+S` | 立即落盘；平时 1.4 秒防抖自动保存，关闭界面和退出游戏也会保存 |
| `Esc` / `E` / 浏览器返回键 | 反向播放进入动画并关闭 |
| `Ctrl+F` 或 `/` | 聚焦搜索框；`1`-`9` 选快捷栏 |

**配方（2×2）**：4 个任意原木 → 工作台；1 个原木 → 4 木板；2 个木板竖排 → 4 木棍；
4 个木板 → 工作台；煤炭 + 木棍竖排 → 4 火把；4 圆石 → 石砖；4 沙子 → 砂岩；
4 铁锭 → 铁块；4 煤炭 → 煤炭块；4 钻石 → 钻石块。

**数据是真的**：首次启动只给 9 格基础方块（这是原来的开局物品）；之后挖方块会掉落进背包
（草→泥土、石头→圆石、煤矿→煤炭、铁矿→铁锭、钻石矿→钻石），放置方块会消耗快捷栏里的
对应堆叠。世界里的破坏/放置和界面里的背包是同一份数据。文件写在可执行文件旁边的
`inventory.dat`（二进制、带 magic/version/槽位校验；坏文件会被忽略并重建），
退出重进、换世界都保留。**创造模式**下放置不消耗、破坏不掉落，物品目录可以无限取物；
切到**生存模式**后物品目录禁用（提示自己采集），破坏会掉落、放置会消耗，并且不能飞行。

**配色**：这一屏用网页稿给出的 Purple 备用方案（`#D2BCFC` / `#CDC1E1` / `#201F23` …），
单独放在 `g_inv_pal`；其余界面继续用游戏的 Minecraft 种子配色。两套都只通过
`primary` / `surfaceContainer` / `outline` 等角色名取色，没有写死的界面颜色。

**技术点**：`ui_tex()` 把纹理数组作为采样源塞进圆角矩形 SDF 着色器，方块图标用 block
数组，物品图标用 itemdb 从 jar 的 `textures/item` 建的另一套数组；所以图标是真实贴图而
不是色块；灰度草/树叶在纹理加载时已经染色。
道具/装备图标仍由圆角矩形拼出来。

### 7.6 相关开关

* `--world`：启动直接进世界（截图/排查用）。
* `--inventory`：启动直接进世界并打开背包（截图用）。
* `--inventory-demo`：同上，并填入一份演示数据（截图用，退出时删除）。
* `--world-test`：无窗口跑一遍世界自检。
* `--inv-test`：无窗口跑背包模型/配方/持久化自检。
* `--inv-ui-test`：脚本化点击真实界面（搜索、取物、拿起/放下、右键、配方、合成、整理、关闭）。

### 7.7 实体/生物模型（自有格式）

主菜单进世界后，其他玩家和 `--mobs` 演示里的生物不再是方块人。模型来自**你自己的**
客户端 jar，但已经转成 Minecraft C 自己的 `.mcm`（MCM1）格式：

* `build.bat entity` 用 `tools/entitydump/EntityDump.java` 调原版
  `EntityModelSet.vanilla()`，把全部 **361 个模型层**烘焙出来（26.3），写到
  `MC-26.2-Assets\实体模型\`；
* 每个文件只存零件树和四边形（位置/UV/法线），不保存任何贴图字节；
* `entityvisual.c` 是“实体注册名 → 模型层 + 默认贴图”的生成表；贴图仍然从
  `textures.pack` 现取（实体贴图走独立 `GL_TEXTURE_2D`，不塞方块用的 2D array）；
* `entitymodel.c` 在第一次绘制时上传 VBO/IBO，按零件矩阵做通用动画：头随视线、
  腿/手臂交替摆、四足对角步态、翅膀扇动、尾巴轻摆；羊的 wool 叠加层也接上了；
* 模型/贴图缺失时自动回退到方块人，世界不会白屏。

格式细节、坐标约定、生成步骤见 [`docs/ENTITY_MODEL_FORMAT.md`](docs/ENTITY_MODEL_FORMAT.md)。

相关开关：

* `--entity-gallery`：在天空平台摆 8 只生物（玩家/牛/僵尸/骷髅/苦力怕/猪/羊/村民），
  用来检查模型、贴图、朝向和脚底对齐；
* `--mobs`：原来的 4 个演示实体，现在也用真实模型；
* `build.bat entity`：刷新 `实体模型\`；需要客户端 jar + JDK 25（Minecraft 自己也要 Java）。

![实体模型画廊](build/gallery.png)

---

### 7.8 单人存档管理

主菜单的「单人世界」不再直接生成一个一次性世界，而是先进入 5 槽位存档页：

* 空槽位点「新建」：用随机种子生成世界并立即写入 `saves\slotN.mcs`；
* 已有槽位点「进入」：读取种子、方块、玩家位置/朝向/模式/飞行状态；
* 「删除」直接删槽位；
* 进入世界后每 30 秒自动保存，离开世界（暂停 → 回到主菜单）和退出程序也会保存；
* 存档只在本机 `build\saves\`（exe 所在目录的 `saves`）里，不联网、不上传。

存档格式是 `MCSV`：版本、种子、世界尺寸、玩家变换/模式、完整方块数组。实体和背包
仍走原来的 `inventory.dat`；一个槽位只描述这一份世界。调试入口：

```bat
MinecraftC.exe --saves       :: 直接打开存档页（截图/调试）
MinecraftC.exe --save-test   :: 无窗口跑 写→扫描→读→删 往返自检
```

![单人存档](build/saves.png)

---

## 8. 多人游戏：服务器列表与 TCP 握手

主菜单「多人游戏」进服务器列表。界面按你要求的三段式：

![服务器列表](build/servers.png)

1. **最顶端**：服务器列表，占满整个宽度，**左右没有任何侧栏**（每行：延迟三柱、名称、
   地址，右侧人数 / 版本 / 延迟 / 状态）；
2. **调试模式下**：右下角浮出日志面板，实时打印协议收发（`[net]` / `[srv]` 前缀），
   标题写着「调试日志 · **Ctrl+C 复制**」，按 `Ctrl+C` 把全部日志放进剪贴板；
3. **屏幕最下方 1/3**：圆角操作抽屉 —— `连接` / `编辑` / `添加服务器` / `直接连接` /
   `删除` / `刷新`，左侧显示选中服务器的详情（地址、版本、协议号、人数、MOTD）。

`连接` 直接连选中的服务器（连上就拉区块进世界）；行上**双击**也是连接。

![调试模式下的日志](build/servers-debug.png)

### 8.1 真的连上了

走的是原版 [Server List Ping](https://minecraft.wiki/w/Java_Edition_protocol/Server_List_Ping)：

```
握手   0x00  protocol VarInt(772) + 地址 String + 端口 UShort(BE) + next=1
请求   0x00  无字段
响应   0x00  JSON String（含 favicon）
Ping   0x01  Long payload  →  Pong 0x01 原样回显
每帧   = VarInt(长度) + VarInt(包 id) + 字段
```

本机实测（日志里能查到）：

```
net: ping mc.hypixel.net:25565 ok=1 Requires MC 1.8 / 1.21 21749/200000 219ms
```

也就是真拿到了 Hypixel 的 MOTD、21749/200000 在线、版本串与 219 ms 往返。

`直接连接` 会一路走到登录、配置、Play 三个状态并**把服务器地形拉下来**（见 8.3），
在线模式（正版验证）需要的加密握手还没做。

### 8.2 服务器存在哪

`build\servers.txt`（和 exe 同目录，UTF-8，一行一个）：

```
名称|地址|端口
Hypixel|mc.hypixel.net|25565
```

首次运行会写入两个示例（Hypixel、`127.0.0.1:25565`），之后增删改立刻回写。

### 8.3 区块获取（真的把服务器地形拉下来）

`直接连接` 现在走完整登录链路，并把收到的区块解出来铺进 3D 世界：

![从服务器拿到的地形](build/join.png)

```
握手(next=2) → 登录开始 → [Set Compression] → 登录成功 → Login Acknowledged
   → 配置阶段（Client Information / Known Packs(空表) / Finish Configuration）
   → Play：position(回 teleport_confirm + player_loaded) · 区块数据 · 保活回应
```

* **压缩层**：开启压缩后每帧是 `VarInt(未压缩长度) + zlib(正文)`。这个工具链没有 zlib，
  所以 inflate 是自己写的（stored / 固定 Huffman / 动态 Huffman + LZ77 回引），
  `inflate_test` 用 Python 生成的真 zlib 流验证；
* **区块解码**：`区块X · 区块Z · 高度图 · VarInt(数据长度) · 分段数据`，
  26.3 每段是 `非空气方块数 + 流体数 + 调色板容器 + 生物群系调色板`；调色板按
  **小端**位流解包，支持单值 / 间接 / 直接状态 id 三种形态；
* **识别方式**：区块包按**结构**识别（chunkX/chunkZ + NBT 高度图 + 长度前缀数据），
  不依赖每个版本都会变的包 id；
* **两种区块布局都认**：1.20.x 的高度图是一个 NBT 复合标签；1.21.5+ 改成了
  `VarInt 数量 + (VarInt 类型, VarInt long 数, longs)` 的映射，生物群系调色板也从
  4096 条目缩成 **64 条目**（4×4×4）。解码器两种都试，哪个能把分段数据**正好吃完**就用哪个
  （分段解析要求 palette 合法且 `data_len` 被完整消费，所以不会误判）；
* **落地**：区块按**绝对区块坐标**映射进 8×8 区块窗口（`origin_cx/cz`）。窗口跟随玩家
  移动时，方块数据和网格一起平移；只有新暴露的一圈区块需要补网格。收到的区块按
  `rev` 增量覆盖，不再每跨一个区块就把 128×384×128 世界清空重铺。

对着真实服务器 `frp-web.com:57765`（DeerFolia 26.3 / **协议 777**，离线模式）实测：

```
join: 登录成功 ziaomong → 配置中 → 已进入游戏
join: position packet tid=1 pos=-1630.13 77.00 3284.30
join: teleport_confirm id=1 / player_loaded sent
join: 世界填充 2264519 方块（256 区块）
world: meshed 64 chunks, 1555574 triangles
app: entered joined world (96 chunks)
```

![服务器物品栏](build/shot-sinv.png)

（`--sinv-demo` 是截图用的演示数据；真实联机时由 `join.c` 从服务端注册表和窗口包填充。）

已知限制（不含糊）：

* **在线模式服务器还进不去**：需要 Encryption Request/Response（AES-CFB8 + RSA）
  和 Mojang 的 `hasJoined` 校验，下一轮做；离线 / 局域网 / `online-mode=false` 可直接连；
* 状态 id → 方块已换成 **26.3 的 35723 项状态表**（`BlockDump` 从客户端 jar 反射导出）；
  26.3 新增的 poplar / sulfur / cinnabar / copper 系列等少量方块仍回退到相近材质，
  不是完全缺失。

#### 8.3.1 多人联机可见性 / 模式 / 背包修复（真机回归）

对 `frp-web.com:57765`（DeerFolia 26.3，协议 777）连续实测后修掉的问题：

* **看不见其他玩家**
  * 实体槽位只增不减：表满 96 后新 spawn 直接丢弃，`ent_count` 又跨连接不复位，
    重连后整张表都是上一次会话的旧实体。Paper 大厅一分钟能发几百个 spawn，
    所以只要进服几分钟，玩家就再也进不了表。→ 槽位在实体销毁后回收、
    满表时优先淘汰「最久没动且不是玩家」的条目，容量 256，`join_start` 清空。
  * 26.3 的玩家实体类型 id 实测是 **159**，不是生成表里的 149；旧代码只按
    `type == 149` 认玩家。→ 用 **Player Info 的 UUID** 判定玩家（跨版本稳定），
    命中后统一标成 149，走玩家模型与名牌。
  * Shell 只把实体表前 32 个交给渲染，玩家被掉落物挤出去。→ `join_entities`
    先返回玩家，再返回其他实体。
* **别人看不见自己**：`join_start` 没有复位 `player_loaded`。同一进程第二次进服时
  客户端不再发 `player_loaded`（旧日志里第三次会话只有 `teleport_confirm`），
  服务器一直把我们当「正在加载地形」，不会把我们的实体同步给别人。
  → 每次连接复位 `player_loaded`、实体表、实体 id、血量、视角中心、游戏模式等全部会话状态。
* **实体坐标变成 0 / inf**：26.3 的 `Teleport Entity`（0x23）在实体 ID 后面多了
  **Position Path Type**（0 直线 / 1 分段步进），旧解析把它当成坐标第一个字节，
  后面整包错位。→ 按 path type 解析，步进路径取最后一步，并对所有坐标做范围校验。
* **模式不同步**：`Game Event`（0x27）和 `Player Info` 的 game mode 动作都被读到后丢弃，
  `game.mode` 一直是本地默认的创造模式。→ 两处都写入会话，渲染线程同步到 `game_set_mode`；
  联机时暂停菜单的模式开关会提示「模式由服务器决定」，避免再被本地改回去。
* **没有获取背包**：`Window Items`（0x12）一直有解析进 `js->inv_slots`，但界面用的是本地
  `game.inv`（`inventory.dat`）。→ 进服立刻清空本地背包，把 window 0 落到可玩背包
  （9..35 主背包、36..44 快捷栏、5..8 护甲、1..4 合成），服务端每次变更重新导入；
  **联机会话期间禁止写 `inventory.dat`**，退出后单机背包原样恢复。
  顺带修正 26.3 的 `Set Cursor Item`（0x62）与 `Set Player Inventory`（0x6E）包 id。
* `spawn_entity` 字段顺序改为 **velocity → pitch/yaw/headPitch → objectData**，
  玩家的头部朝向（yaw）不会再永远是 0。

仍未做：容器窗口（箱子/工作台）只有窗口 0；实体类型表还是 26.2 的注册表顺序，
26.3 新增实体之后的 id 会错（玩家已用 UUID 兜底）；联机时不能真正切换服务器模式
（需要 op 权限 + `Change Game Mode` 包）。

#### 8.3.2 区块窗口流式渲染（重置，修复闪回）

真机移动时出现过三个症状，根因都在「进服后的区块窗口」而不是解码器：

* **走远后还能看到出生点的地形**：`JOIN_CHUNK_MAX` 只有 256 个槽位，服务器把出生点
  周围填满后，新来的区块包被**静默丢弃**（`chunks_kept == MAX` 时直接不存）。之后不管
  走到哪个区块，窗口里都只剩旧数据。→ 缓存扩到 512，满了就淘汰**离玩家最远**的区块，
  新包永远会入库。
* **每跨一个区块边界就闪一下，地形从屏幕一侧逐行长出来**：旧逻辑把窗口中心直接设成
  玩家所在区块，一跨边界就 `memset` 整个方块世界、从缓存重铺，再把 64 个区块网格
  **每帧只重建 1 个**。旧网格在重建完成前还留在显存里，于是先显示「上一个地方」的
  网格，再逐行被新网格盖掉。→ 窗口只在玩家接近边缘时按整区块滑动：
  * 方块数组整体平移（按行 `memmove`）；
  * 网格顶点本来就是区块局部坐标，所以**网格跟着槽位一起搬**，不必重传；
  * 只有新暴露的一圈（以及边界相邻的区块）标脏，按**离玩家最近优先**每帧建 8 个；
  * 新进入视野的区块在没有数据时就是空洞，绝不会拿旧网格顶替。
* **传送到 B 点后短暂闪回 A 点**：服务器先发传送位置、区块后到；旧代码立刻把玩家
  放到 B，但世界还是 A 的方块和网格。→ 传送改为「等目标区块到了再搬窗口」；如果目标
  区块已在缓存里就立即搬，否则最多等 2.5 秒。搬窗口时要么整窗口平移，要么先清空再
  从缓存铺（清空时所有网格的 `indices` 立刻置 0，不会画出旧位置）。
* 普通走路**不再改玩家坐标**：旧逻辑每次重铺都把玩家「吸」到地面，视觉上就是相机
  跳一下。现在跨区块只在窗口滑动时平移本地坐标，绝对位置不变。
* **走到区块边缘窗口不跟随**：旧代码用 `snap.pos` 当窗口中心，但服务器只在传送时
  下发位置包，正常走路不会回传，所以走出出生点 4 个区块后窗口永远停在原地，边缘
  就是虚空，过一会儿还可能被服务器断开。→ 窗口中心改为用**本地玩家坐标换算**
  （`join_fill_center + 本地区块 - 4`），服务器位置只用于初始出生和传送。
* **`player_loaded` 发得太早**：传送后立刻发，此时目标区块还没到，部分服务器会
  一直把玩家当“加载地形”，约 60 秒后超时断开。→ 世界真正可玩后再补发一次
  `ServerboundPlayerLoaded`（包 id 从本机 26.3 客户端 jar 反射核对，不是猜的）。

回归测试：

* `join_test` 让假服务器连发 **600 个区块**（超过旧 256 上限），断言全部入库；
* `stream_test` 只测 CPU 世界数据：窗口滑 3 个区块后同一绝对方块的坐标/方块 ID 不变、
  `rev` 不丢、更新只覆盖一个区块、传送太远时清空且没有旧数据残留。

### 8.4 Tab 玩家列表

联机时**按住 Tab** 显示服务器在线玩家列表（松开隐藏）：

![Tab 玩家列表](build/tab-list.png)

* 名字来自 `Player Info Update`（不是只来自视野里已经生成的实体），所以远处玩家也在表里；
* 解析 `add_player / initialize_chat / game_mode / listed / latency / display_name /
  list_order / hat` 全部动作，26.3 的 `action=0xff` 多动作包也能对齐；
* 列表按服务器下发顺序显示，右上角会补上自己的名字；
* 与 26.3 区块解码一起修复后，截图里的草、泥土、石头、木板、树叶、水等方块
  已按真实 26.3 状态 id 取贴图。

### 8.5 服务器物品栏（联机时按 `I`）

`join.c` 在配置阶段解析 `registry_data`，把数字物品 id 映射成 `minecraft:stone` 这类名字；
进入 Play 后再解析 `Window Items`（窗口 0，46 格）和 `Set Slot`。界面在 `screen_serverinv.c`：

* 5×9 网格，真实物品图标（来自你说的 jar），悬停显示名称与数量；
* 左键拾取/放下、右键单个、`Q` 丢弃（`Shift+Q` 整堆），点击发 `Window Click`
  （窗口 0 + 当前 state id，changed slots 留空，让服务端自己预测）；
* 服务端回的 `Set Slot` / `Window Items` 是唯一数据源，本地不做预测；
* 物品带组件（附魔、损坏、自定义名等）时组件数据无法在不知道完整组件表的情况下跳过，
  解析会在该格停止并在界面底部提示「部分物品带有组件」，前面的格子仍然可信；
* 26.x 与 1.21.8 的 Play 包 id 不同：`join.c` 按 `version.json` 里的协议号切一套 id 表
  （登录/配置阶段两边 id 相同）。

### 8.6 用本地假服务器验证

仓库里带了一个只做「登录 + 发区块」的假服务器，离线就能验证：

```bat
:: 终端 1
build\fake_server.exe 25601
:: 终端 2
build\MinecraftC.exe --join 127.0.0.1:25601
```

它发 5×5 个区块（调色板里是石头/泥土/草方块），游戏连上后自动进入世界，
`mc.log` 里能看到 `join: 收到 N 个区块` 和 `app: joined world …`。

### 8.7 加密握手（正版服务器的那一步）

在线模式服务器在 Login Start 之后会先发 Encryption Request，要求：

```
0x01  serverId String · 公钥 byte[]（DER SubjectPublicKeyInfo）· verifyToken byte[]
```

客户端要做的：

1. 随机 16 字节共享密钥；
2. `serverHash = signed_hex(SHA1(serverId | secret | 公钥DER))`；
3. 用 **Minecraft 访问令牌** 调 `POST https://sessionserver.mojang.com/session/minecraft/join`
   （`accessToken` / `selectedProfile` / `serverId`）——服务器随后会向 Mojang 验 `hasJoined`；
4. 用服务器公钥做 **RSA/PKCS#1 v1.5** 加密 secret 和 verifyToken，回 `0x02`；
5. 双方切到 **AES-128-CFB8**（key = IV = 共享密钥），之后每一帧都加密。

实现上这些都是自己写的（`src/crypto.c`），只借用 Windows CNG 做 RSA：

| 件 | 实现 | 验证 |
|---|---|---|
| SHA-1 | 手写 | FIPS 180 三组向量（`abc` / 空 / 56 字节） |
| AES-128 | 手写（`mc_aes128_block`） | FIPS-197 附录 B 与 C.1 向量 |
| AES-128-CFB8 | 手写（`mc_aes_cfb8`，双向） | 往返 + 首字节 == E(IV)[0] |
| server hash | 有符号十六进制的 SHA-1 | 与 Python `hashlib` 独立结果比对 |
| RSA | DER 解析 + CNG `BCryptEncrypt` | 测试里用 CNG 生成密钥、我们加密、CNG 解密还原 |

**实测**：对着 `mc.hypixel.net` 跑，服务器接受了我们的 RSA 响应并切到 AES：

```
join: 登录中
join: encryption on (server hash -4ec9b8d7f75865f9940bd4d90de39be031915aad)
join: failed: 连接已断开      ← 游客没有正版令牌，hasJoined 不通过，属于预期
```

也就是说握手本身通了，最后一步 `session/minecraft/join` 需要真实登录拿到的
Minecraft 令牌（`app->account.token` 已经接到了 `join_start`）。

**配置阶段已经打通**（1.20.5+）：客户端登录确认后立刻发 `Client Information`
（1.21.2+ 多一个 `particle status` 字段），收到 `Known Packs` 回一个空列表让服务器发完整
注册表（注册表内容本身不解析），收到 `Add Resource Pack` 回 `DECLINED`，
`Finish Configuration` 回确认 → 进 Play。断线原因按 1.20.5+ 的 **NBT 文本组件**解析后显示。

服务器还会替我们指出错在哪，比如漏了 `particle status` 时 DeerFolia 直接回：

```
Failed to decode packet 'serverbound/minecraft:client_information'
```

### 8.8 登录凭证：本地加密保存

登录成功（微软 / 离线 / 皮肤站）后，账号会写进 exe 同目录的 `credentials.bin`，
下次启动直接恢复，不用重新登录。**文件是加密的**：

* 用 Windows **DPAPI**（`CryptProtectData`，当前用户作用域）加密，
  再叠一层我们自己的 entropy 标签（`MinecraftC/credentials/v1`）；
* 换一个 Windows 用户、或者把文件拷到别的机器，都解不开；程序里没有任何密钥需要保管；
* 明文里只有 `username=…` / `token=…` 这些行，加密后连字段名都看不到
  （`cred_test` 会断言文件里搜不到令牌、用户名、魔数）；
* 任何字节被改动 → 解密直接失败，不会读进乱数据；
* 主菜单「退出登录」会把文件删掉；测试模式不写文件。

诚实的边界：DPAPI 挡的是**别的用户 / 别的机器 / 拷走文件**，挡不住以你自己身份运行的恶意软件
（任何令牌存储都是这个边界，官方启动器也一样）。

### 8.9 1.21.8 服务端要什么才肯发区块（实测排查记录）

对着本机 Fabric 1.21.8 服务端（`D:\fwq\26.2`，`online-mode=false`）排查了一遍，
最后定位到的**根因是「玩家处于死亡状态」**，不是协议字段错。完整清单如下：

| 阶段 | 客户端必须发 | 不发会怎样 |
|---|---|---|
| configuration | `settings`（0x00）、`select_known_packs`（0x07）空表、`finish_configuration`（0x03） | 卡在配置阶段 |
| play | `teleport_confirm`（0x00，回 `position` 里的 Teleport ID） | 玩家不「落地」，区块不下发 |
| play | `player_loaded`（0x2B，**无字段**） | 多发一个 byte 就被踢：`found 1 bytes extra whilst reading player_loaded` |
| play | `chunk_batch_received`（0x0A，f32）回应每个 `chunk_batch_finished`（0x0B） | 服务器发完一批就不发了 |
| play | `tick_end`（0x0C，无字段）每 50ms | 玩家 tick 不推进 |
| play | `keep_alive`（0x1B，回 `0x26` 的值） | 60 秒后被踢 |
| play | **`update_health`（0x61）≤ 0 时发 `client_command`（0x0B）动作 0（重生）** | **一个区块都不发**（服务器在等重生，原版客户端此时显示死亡界面） |

最后一条就是这次「连上了、服务端也显示 joined、但区块 0 个」的真正原因：那个离线账号
`ziaomong111` 的 `playerdata` 里 `Health = 0.0`，服务器每局都在等 `perform respawn`。
现在客户端收到 `update_health ≤ 0` 会自动重生，实测立刻恢复：

```
join: health=0.0 -> requested respawn
join: chunk batch finished #1 -> ack
join: 结束，收到 114 个区块 / 4484156 方块
join: 世界填充 428845 方块（114 区块）
world: meshed 64 chunks, 403056 triangles
```

排查用的两个工具（都在 `tools/`）：

* `pyclient.py`：**手写的最小协议客户端**（离线模式不需要加密），可选开关
  `player_loaded / settings / batch / tick_end`，用来做 A/B 对比。
  它就是靠「同名账号 0 区块、换名 329 区块」把范围从协议缩到存档的；
* `dump_playerdata.py`：读 `world/playerdata/<uuid>.dat`（gzip + NBT）里的
  `Dimension / Pos / Health`，一眼看出玩家是不是死在存档里。

另外：`D:\fwq\26.2\logs\latest.log` 一直是 0 字节（16:40 轮转后再没写入），
所以服务端侧的证据靠的是 `playerdata`、`usercache.json`、连接状态和我们自己的收包日志。

## 9. 启动器参数（与 LoginDump.java 一致）

`LoginDump.java` 说明的是启动器怎么把账号信息拼进命令行：
`--username/--uuid/--accessToken/--userType/--xuid/--clientId`。
这个 C 版本用完全相同的解析规则（以 `-` 开头且长度 > 1 的算新键，其后的值直到下一个键，
重复键取第一个值）：

```bat
MinecraftC.exe --username Steve --uuid 0123456789abcdef0123456789abcdef ^
  --userType msa --accessToken eyJhbGciOiJIUzI1NiJ9.example.token ^
  --xuid 2535400000000000 --clientId 00000000402b5328
```

判定规则也照抄 Java 版：`msa` → 微软账户；`mojang` → 旧版；`legacy` 或无 `userType` → 离线；
`accessToken == uuid` → 离线（启动器用 UUID 顶替令牌）；完全没有参数 → 访客（名字 `Player`）。

`accessToken` 默认掩码（前 5 + `*****` + 后 5，长度 ≤ 10 时原样），`--full` 显示完整值，
弹窗里的「复制全部」会生成一份和 LoginDump 控制台报告同结构的文本。

> 原版启动器只能把 Java 主类当入口，所以这个原生 exe 需要手动传参（或用支持原生可执行文件的启动器）。
> `--width/--height` 会被当成窗口客户区大小，和原版游戏一致。

### 本程序自己的选项

| 选项 | 说明 |
|---|---|
| `--width` / `--height` | 窗口客户区像素 |
| `--screenshot <a.png> --frames <n>` | 离线渲染 n 帧后截图退出 |
| `--full` | 已废弃：完整令牌不再有任何显示入口 |
| `--dialog` | 启动即打开账户/登录消息弹窗 |
| `--focus <0-4>` | 指定键盘焦点并显示焦点环 |
| `--pointer <x,y>` | 假鼠标位置（调试悬停态） |
| `--selftest` | 脚本化点一遍所有交互（含设置页与警告面板）并断言，结果写 `mc.log` |
| `--servers` | 启动直接进服务器列表 |
| `--join <host[:port]>` | 启动即连接服务器并拉取区块 |
| `--world` | 启动直接进 3D 世界 |
| `--world-test` | 无窗口跑世界/物理自检（PASS/FAIL 写 `mc.log`） |
| `--pause` / `--pause-misc` | 进世界后直接打开暂停面板 / 杂七杂八面板 |
| `--settings` | 启动直接进设置页 |
| `--trace` | 开发者模式 + 登录总输出都打开 |
| `--login-mode <0|1|2>` | 直接进登录页并选中 微软/离线/皮肤站 |
| `--dev-warning` | 启动直接弹出红色警告面板 |
| `--dev-mode` | 假装开发者模式已开启 |
| `--help` | 用法 |

---

## 10. 操作

| 输入 | 行为 |
|---|---|
| 鼠标移动 / 左键 / 右键 | 悬停态、按下态、点击（背包界面右键取半/放一个） |
| `Tab` / `↑↓←→` | 移动键盘焦点（显示焦点环） |
| `Enter` / `Space` | 激活焦点 |
| `E`（游戏内） | 打开背包与合成 |
| 背包内 `Esc` / `E` | 关闭背包（反向动画） |
| 背包内 `Ctrl+F` / `/` | 聚焦搜索 |
| 背包内 `1`-`9` | 选快捷栏 |
| 背包内 `Ctrl+S` | 立即保存 |
| `Esc` | 关闭弹窗 / 从登录页返回 / 暂停世界 |
| `F2` | 截图到 `screenshots/shot-<时间>.png`，聊天栏显示实际路径 |

「单人世界」进存档页（5 个槽位，新建/进入/删除），「多人游戏」进服务器列表，「设置」进设置页；背包在游戏内按 `E`。

---

## 11. 设计说明

### 只用圆角矩形

渲染器只有一个图元：`ui_fill / ui_fill_grad / ui_fill_rot / ui_stroke / ui_soft / ui_shadow`
（片元里算圆角矩形 SDF，抗锯齿用 `fwidth`），外加圆角裁剪 `ui_clip_round_push`。因此：

* 圆 = 半径等于半宽高的圆角矩形；进度条 = 轨道 + 一条滑动的圆角矩形；
* 图标（方块、两个人、滑杆、门、叉、箭头、复制、浏览器、对勾）= 圆角矩形拼出来；
* 登录页的步骤点、验证码框、世界预览里的草地/山丘/太阳/云/草方块，都是同一套图元。

唯一不是「圆角矩形」的是文字本身（字形图集贴图）和背包里的方块贴图图标：
`ui_tex()` 用同一个圆角矩形 SDF 去采样 `GL_TEXTURE_2D_ARRAY`，所以图标边界仍是圆角，
内部是真实 16×16 贴图。

### 字体

界面字形走 GDI 图集：拉丁字符优先 Roboto（系统装了就用，没装回落到 Segoe UI），
中文自动切到 Microsoft YaHei UI，不打包任何字体文件；字阶、字重、字距来自 M3 tokens。

### 颜色（From M3 / 我的设计决策）

M3 规定的是 26 个颜色角色和「成对使用」的规则；具体色相是我选的 Minecraft 种子色：
草地绿 `primary`、泥土棕 `secondary`、天空蓝 `tertiary`、暖灰中性表面。

| 角色 | 值 |
|---|---|
| primary / onPrimary | `#A8D48A` / `#173205` |
| primaryContainer / onPrimaryContainer | `#2E4B1E` / `#C6EBA8` |
| secondaryContainer / onSecondaryContainer | `#4B3823` / `#F4DFC4` |
| tertiary / tertiaryContainer | `#9FCBEB` / `#1E3B50` |
| surface / onSurface | `#12140D` / `#E4E2D4` |
| surfaceContainer 低→高 | `#181B12` / `#1D2016` / `#272B1E` / `#323627` |
| surfaceContainerLowest | `#0A0C07` |
| outline / outlineVariant | `#8E9280` / `#44483A` |
| errorContainer / onErrorContainer | `#93000A` / `#FFDAD6` |

背包界面用网页稿的 Purple 备用方案，单独放在 `g_inv_pal`：

| 角色 | 值 |
|---|---|
| primary / onPrimary / primaryContainer / onPrimaryContainer | `#D2BCFC` / `#32226F` / `#4C3889` / `#E9DDFF` |
| secondary / secondaryContainer / onSecondaryContainer | `#CDC1E1` / `#4B425D` / `#E9DDFD` |
| tertiaryContainer / onTertiaryContainer | `#6C3644` / `#FDDAE1` |
| surface / surfaceContainerLow / surfaceContainer / surfaceContainerHigh / surfaceContainerHighest | `#141317` / `#1C1B1F` / `#201F23` / `#2B292D` / `#363438` |
| onSurface / onSurfaceVariant / outline / outlineVariant | `#E4E1E7` / `#C9C4D1` / `#938F9B` / `#494550` |
| error / onError / errorContainer / onErrorContainer | `#F2B8B5` / `#601410` / `#8C1D18` / `#F9DEDC` |

两套配色都按角色引用，切换调色板即可换肤，界面代码里没有写死颜色。

### 从 M3 取的数值（不是估的）

* 圆角档位：4 / 8 / 12 / 16 / 20 / 28 / 32 / 48 / full；
* 字阶：15 档 baseline + 15 档 emphasized（字号、行高、字距、字重照抄 tokens）；
* 弹簧：expressive 方案 spatial 380/0.8（默认）、800/0.6（快）、200/0.8（慢）；effects 1600/1.0、3800/1.0；
* 状态层：hover 8% / focus 10% / pressed 10%；
* 按钮：高 56dp（M3 button 的 medium 尺寸）、leading 图标 20dp、容器形状 full、按下形变换成更方；
* 弹窗：容器 28dp 圆角、24dp 内边距、右下角动作区；
* 嵌套圆角：内圆角 = 外圆角 − padding（预览卡 32dp，内含场景 18dp）。

### 明确是「我的设计决策」（M3 没规定）

* 入场错峰 40ms、位移 20~26dp；悬停缩放 1.015、按下 0.965；焦点环 2dp、外扩 4dp；
* 设计画布 1180×760dp 的等比适配系数（0.70–1.45）；
* Snackbar 用 8dp 圆角（M3 原始是 4dp，配合整体圆润语言）；
* 卡片/弹窗上的一点点投影（M3 更偏色调分层，游戏壳需要一点体积感）；
* 登录页的 4 步说明条、验证码 96dp 大框、进度条 32% 滑动段。

---

## 12. 代码结构

```
src/
  m3.h          M3 令牌与基础类型（颜色/矩形/圆角/字阶/弹簧声明）
  theme.c       深色配色、15+15 字阶表、弹簧积分器
  gl_loader.h/.c  手写 GL 3.3 入口点加载
  ui.h/.c       渲染器：圆角矩形 SDF 批处理 + 圆角裁剪 + 排版 + 纹理采样
  widgets.h/.c  共享控件：按钮（状态层/形变/焦点环）、图标、进度条
  inventory.h/.c 背包模型：物品表、分类、配方、增删/排序/合成、inventory.dat 读写
  screen_inventory.c 背包/合成界面：布局、折叠、点击、Tooltip、玩家模型、物品图标
  text.h/.c     GDI 字形图集（R8）、UTF-8 解码、CJK 字体切换、度量
  launcher.h/.c 启动器参数解析（对齐 LoginDump.java）、掩码、报告
  menu.h/.c     主菜单 + 账户弹窗 + Snackbar
  gfx3d.h/.c    Vec3 / Mat4 / 透视 / look-at（手写，无第三方数学库）
  texture.h/.c  WIC 解码 PNG -> GL_TEXTURE_2D_ARRAY（含灰度染色）
  world.h/.c    方块表、噪声地形、区块网格、3D 着色器、射线选块
  entitymodel.h/.c  MCM 实体模型加载/网格/贴图/通用动画
  entityvisual.h/.c 实体注册名 → 模型层/贴图/叠加层的生成表
  game.h/.c     第一人称玩家、碰撞、破坏/放置、快捷栏与 HUD（放置消耗真实堆叠）
  svgpath.h/.c  SVG 路径 → RGBA 光栅器（曲线展平 + 非零环绕 + 8x 超采样）
  svgicon.h/.c  心形/鸡腿图标：SVG 源 → GL_TEXTURE_2D_ARRAY 两层（HUD 已不绘制，保留模块与 icons 构建目标）
  svgicon_paths.c 图标路径数据（24x24 设计框）
  game_pause.c  暂停覆盖层（继续 / 杂七杂八 / 设置）
  net.h/.c      TCP + VarInt 帧 + 服务器列表 Ping（握手 / 状态 / Ping-Pong）
  servers.h/.c  服务器列表模型、servers.txt、后台探测线程
  screen_servers.c 多人游戏界面（列表 / 底部操作抽屉 / 调试日志）
  mcproto.h/.c  VarInt/String/Position 读写 + 帧编解码（含压缩层）
  zlib_inflate.h/.c 手写 DEFLATE/zlib 解压（stored/固定/动态 Huffman）
  join.h/.c     登录 → 配置 → Play 状态机、加密握手、区块解码、写入世界
  crypto.h/.c   SHA-1 / AES-128(-CFB8) / RSA(CNG) / server hash
  credentials.h/.c DPAPI 加密的本地登录凭证（credentials.bin）
  login.h/.c    登录页（三种方式）+ 验证码悬浮窗口 + 总输出窗口
  textfield.c   单行文本输入框（光标、遮罩、Ctrl+V 粘贴）
  trace.h/.c    开发者总输出缓冲区（环形、线程安全、整份复制）
  md5.h/.c      MD5 + Java 离线 UUID / UUID 补连字符
  skinsite.h/.c 第三方皮肤站登录（authlib-injector）
  settings.h/.c 设置页 + 开发者验证模式开关 + 红色警告面板
  msa.h/.c      设备码登录状态机（工作线程）+ Xbox/XSTS/Minecraft 链路
  http.h/.c     WinHTTP 封装（表单/JSON GET/POST、错误翻译）
  json.h/.c     只够用的 JSON 取值器（字符串/数字，含转义）
  worldsave.h/.c 单人 5 槽位 MCSV 存档读写
  screen_saves.c 单人存档页（新建/进入/删除）
  app.h/.c      应用外壳：时钟、缩放、屏幕调度、自检脚本
  gameassets.h/.c 资源门禁：建文件夹、校验 jar、解贴图/模型、四目录
  mczip.h/.c    ZIP 中央目录 + raw DEFLATE（读客户端 jar）
  itemdb.h/.c   物品图标索引 + 名称索引 + item 纹理数组
  texture.h/.c  textures.pack → GL_TEXTURE_2D_ARRAY（方块 + 物品）
  screen_assets.c   首次启动的资源门禁页
  screen_serverinv.c 服务器物品栏覆盖层（I）
  platform.c    Win32 窗口、GL 上下文、输入、剪贴板、PNG 截图、主循环
  pngsave.h/.c  零依赖 PNG 写出（stored deflate）
  log.h/.c      mc.log 追加日志（-mwindows 下没有控制台）
tools/
  json_test.c   用各接口真实返回格式跑 JSON 取值器
  msa_test.c    用假 HTTP 层跑完整登录链路（不联网）
  zip_test.c    对真实客户端 jar 验中央目录 + 40 张方块 PNG 解压
  assets_test.c 跑完整资源门禁：版本校验、四目录、贴图/模型/索引数量
  entity_test.c 无窗口校验全部 .mcm 能加载、覆盖层表齐全
  entitydump/EntityDump.java  反编译原版模型层 → 自有 .mcm
  gen_entityvisual.py        生成 src/entityvisual.c
build.bat / build.ps1  构建脚本
LoginDump.java          参考用的 Java 文件（未改动）
```

---

## 13. 测试

```bat
build.bat test
```

会依次执行：

1. `--selftest`：脚本化点「单人世界」、账号卡、登录页往返、设置页、开关 → 警告 → 取消 /
   确认、第二项开关、总输出窗口、切换到离线账号并输入昵称登录、进 3D 世界、Esc 暂停 / 再按继续、
   杂七杂八面板开关、暂停进设置再返回暂停、回到主菜单、进入多人游戏再返回、退出，
   共 35 项断言（写 `build\mc.log`）；
2. `cred_test`：DPAPI 加密往返、文件里没有明文、篡改被拒绝、退出登录删除文件；
3. `crypto_test`：SHA-1、AES-128、CFB8、server hash、RSA（CNG 生成密钥→我们加密→CNG 解密）；
4. `inflate_test`：手写解压器 vs Python zlib 生成的 stored/固定/动态 Huffman 流；
5. `mcproto_test`：VarInt / 字符串 / 帧封装，以及压缩帧（用 Python 的 zlib 流按协议包一层）；
6. `join_test`：回环假服务器上跑完 登录 → 配置（含物品注册表）→ Play → **600 个区块**
   （故意超过旧 256 槽位上限），断言全部入库、区块解出、方块 id 正确、世界填充成功，
   并额外断言 Window Items 解出 36/5 格、注册表名字是 `minecraft:stone`、
   客户端发的 Window Click 槽位/按键/模式正确；
7. `stream_test`：无窗口测区块窗口 —— 绝对坐标映射、滑窗不丢方块/不丢 `rev`、
   单区块增量更新、远距离传送清空旧数据；
8. `net_test`：VarInt / 帧编码，并在**本机回环**起一个假服务器走完
   握手 → 状态请求 → 状态响应 → Ping/Pong（不需要外网就能验协议）；
9. `--world-test`：无窗口跑世界自检（走路 5 格、落地、射线命中、破坏/放置 + 区块重建）；
10. `json_test`：设备码 / 令牌 / 待授权 / XBL / XSTS XErr / Minecraft / 档案 的真实返回格式；
11. `msa_test`：假 HTTP 层跑完整链路，断言 XBL 带 `d=<msa token>`、XSTS 用 RETAIL 与
   `rp://api.minecraftservices.com/`、Minecraft 用 `XBL3.0 x=<uhs>;<token>`、最终拿到昵称与 UUID；
12. `mask_test`：令牌 / UUID / XUID 只保留首尾字符，且复制出的报告里不含完整值；
13. `skin_test`：皮肤站地址归一化（含拒绝 http）与 authlib 响应解析（成功 / 无 selectedProfile /
   账号密码错误）；
14. `--inv-test`：无窗口跑背包模型 —— 加物品、4 原木→工作台、1 原木→4 木板、64 堆叠匹配、
   保存/重载、持久化校验；
15. `--inv-ui-test`：脚本化点击真实背包界面 —— 搜索过滤/清空、目录取物、拿起/放下、
   右键放一个、配方页自动填格、合成、整理、`Esc` 关闭并保存；
16. `entity_test`：无窗口加载 `实体模型\` 里全部 `.mcm`，断言 `entityvisual.c` 引用的主层/
   婴儿层/羊毛叠加层都存在，并检查玩家/牛/僵尸/苦力怕/末影龙的零件与四边形数量。
   （没有生成 `.mcm` 时打印 SKIP，不误报失败。）
17. `--save-test`：在 `build\save-test` 里跑 写→扫描→读→删除 往返，断言方块、位置、朝向、
   飞行状态都恢复。

> 沙箱里子进程的 HTTPS 会被拦（WinHTTP 12185），所以上面第 3 项用假 transport；
> 真实联网请在自己终端跑 `MinecraftC.exe --msa-probe`，或直接点登录。

资源相关的手工测试（需要你自己的 jar）：

```bat
:: 读 jar / 解一张 PNG
gcc -std=c11 -Isrc tools\zip_test.c src\mczip.c src\zlib_inflate.c src\log.c -o build\zip_test.exe
build\zip_test.exe "build\MC-26.2-Assets\你的.jar"

:: 完整门禁：建目录、校验版本、贴图 pack、四目录与索引数量
gcc -std=c11 -Isrc tools\assets_test.c src\gameassets.c src\mczip.c src\texture.c src\itemdb.c ^
    src\blocktable.c src\json.c src\log.c src\zlib_inflate.c src\gl_loader.c ^
    -o build\assets_test.exe -lopengl32 -lgdi32 -lwindowscodecs -lole32 -lshell32
build\assets_test.exe "build\MC-26.2-Assets\你的.jar"
```

> 注意：`join_test` 里的窗口/点击断言走的是 772 协议下的 id；26.x 的 Play id 表在
> `join.c` 里按 `js->protocol >= 775` 切换，登录/配置阶段两边相同。

---

## 14. 第四阶段（下一步）

1. **多人联机**：服务器列表、握手、进服拉区块、服务器物品栏已完成；下一步是完整
   实体/方块注册表映射与服务器端容器窗口；
2. 世界存档：把方块数据 + 玩家位置写盘，进游戏时恢复；
3. 更多玩法：箱子、熔炉、生物、昼夜循环；
4. 性能：视锥剔除 + 区块懒加载，为更大的视距做准备。
