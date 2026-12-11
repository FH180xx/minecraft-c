# Minecraft C

**用 C 语言写的我的世界（Minecraft）Java 版客户端** —— Win32 + OpenGL 3.3，**零第三方依赖**。

`V1.0` · Windows · 52 个 C 文件 / 34500 行 · `-Wall -Wextra` 零警告

[中文项目指南](docs/PROJECT_GUIDE.md) · [English Guide](docs/PROJECT_GUIDE.en.md) · [V1.0 优化记录](docs/OPTIMIZATION_V1.0.md) · [使用手册](docs/USER_MANUAL.md) · [架构笔记](CODE_WIKI.md)

---

## 关于 AI：先说清楚

这个项目的**绝大部分代码是 AI 写的**，手写的量很少（作者本人只会一点点 C++，C 语言基本是边做边学的）。

所以如果你对 AI 参与开发比较介意，现在关掉页面完全没问题，这里提前说一声，免得你看到一半才发现、觉得被"骗"了——真的不会有人觉得你不礼貌。

反过来说，如果你不介意，甚至有点好奇 AI 能把 C 写成什么样，欢迎继续往下看。

## 这是什么

它不自带任何游戏资源。运行后读取**你自己**的客户端 `.jar`，实时解析方块表、贴图、音效和实体模型，然后给你：

- **MD3 自绘界面**：主菜单、登录、设置、服务器列表、背包、存档，全是 immediate-mode 手绘，动画带弹性
- **微软账号登录**：OAuth 2.0 设备码 → XBL → XSTS → Minecraft，凭证 DPAPI 加密落盘；也支持启动器参数免登录、第三方皮肤站
- **连 Java 服务器**：Handshake → Login → Configuration → Play，压缩帧、AES-CFB8 解密、区块流式接收
- **单人生存**：体素地形、方块碰撞、第一人称移动、破坏/放置、背包与 2×2 合成、五个存档槽、局域网开服

## 语言构成

GitHub 语言栏里你会看到 **C + Python**。C 是本体；Python 只是 `tools/` 里的协议探针、代码生成器和参考脚本，**不参与打包**，最终产物只有一个 exe。

## 零依赖

不用 GLFW、不用 SDL、不用 curl、不用 OpenSSL：窗口直接调 Win32，TLS 交给系统 WinHTTP，登录需要的 SHA-1 / AES-CFB8 / RSA 都是自己实现的。

理念很简单：**轻量，不要依赖地狱。**

## 怎么跑起来

### 只是想玩（玩家）

1. 下载本仓库 zip，解压到任意目录（Windows 资源管理器上方就有"解压"按钮），记住路径就行；
2. 进解压后的目录，打开 `build/`，运行里面的 **`MinecraftC.exe`** —— 在原地跑或者拖到桌面单独跑都可以；
3. 你需要一个 **MC 26.2 / 26.3** 的客户端：打开那个版本的文件夹，找到根目录里的 `.jar`，拖进程序首次启动时的导入区（也可以复制文件名再点"导入"）；
4. 等它解包、建表，然后就可以开始玩了。

### 想改代码（开发者）

根目录双击那个 `.bat` 脚本（只有一个，很好认），会用 MinGW-w64 编译并运行；`build.bat test` 跑 12 项无窗口单测。

详细步骤、文件地图、二次开发指引都在 [项目指南](docs/PROJECT_GUIDE.md)。

## 已知问题（丑话说在前面）

这是个"能跑起来、但不成熟"的项目，请降低预期。目前确定存在的问题：

| 问题 | 现状 |
| --- | --- |
| 光照 | 有明显缺陷，光影效果只做了个开头 |
| 方块模型 | 部分模型不正确，个别方块贴图/解析错乱 |
| 视角 | 玩家会莫名其妙自己旋转，转起来有点像恐怖游戏 |
| 多人联机 | 区块获取不稳定、玩家位置显示不对、部分方块解析错乱、无法进入其他维度等，问题不少 |
| 实体模型 | 大部分只做了基础版，后续再补 |
| 杂物 | 可能还残留 AI 干活时顺手生成的调试截图、临时光影，没清干净 |
| 稳定性 | 这个项目崩过好几次，基本都被 AI 救回来了 |

上面这些大多是"懒得修"的小 bug，等后续版本慢慢补，不着急。

## 文档

| 文档 | 内容 |
| --- | --- |
| [项目指南（中文，主）](docs/PROJECT_GUIDE.md) | 分层文件地图、每个文件职责与行数、数据流、二次开发指引、代码约定 |
| [Project Guide (English)](docs/PROJECT_GUIDE.en.md) | 英文对照版 |
| [V1.0 优化记录](docs/OPTIMIZATION_V1.0.md) | 接口收敛、8 处内存安全修复、体积精简 764MB→65MB |
| [使用手册](docs/USER_MANUAL.md) | 完整功能、界面、操作、启动器参数说明 |
| [架构笔记](CODE_WIKI.md) | 协议细节、渲染管线、踩过的坑 |
| [实体模型格式](docs/ENTITY_MODEL_FORMAT.md) | 自制 `.mcm` 模型格式 |

## 使用许可

**允许**：阅读、学习、自己编译、随便改、自己玩；也欢迎**免费**分享原版或你改过的版本（保留署名和项目来源、说明你改了什么就好）。

**禁止**：拿它或二改版本去**收费**——卖客户端、付费整合包、付费下载/代下载、收费资源站上架、付费服务器"专属客户端"、会员制下载等等。

虽然技术上你确实可以把二改版本拿去收费，但还是**强烈不建议**这么做：本项目许可已经明确禁止收费分发，这样做既违反许可，也会让愿意免费维护的人寒心。需要商业授权可以直接联系作者。

游戏资源（贴图、音效、jar）版权归 Mojang / Microsoft，本项目不附带任何资源，只读取玩家自己的客户端 jar。完整条款见 [项目指南 §11](docs/PROJECT_GUIDE.md#11-使用许可与二改声明重要)。

## 致谢

- **？？** —— 项目所有者 / 负责人 / 美术
- **DeepSeek-V4.1 Flash** —— 核心代码开发（大肥鱼）

## 免责

本项目不包含任何 Minecraft 相关资源；除 Mojang 的贴图与音效（运行时从你自己的客户端读取）外，其余资源均为原创。使用本程序产生的一切风险由用户自行承担。

---

## English

A Minecraft Java Edition client written in pure C (Win32 + OpenGL 3.3), with zero third-party dependencies.

**Heads-up about AI:** the vast majority of this codebase was written by AI; only a small part is hand-written (the author is not a C programmer). If that bothers you, feel free to close this page — no hard feelings, we'd rather say it upfront. If you're curious how far AI can push plain C, read on.

It bundles no assets: it reads your own client jar at runtime, then offers an MD3 menu, Microsoft device-code sign-in, a full join pipeline and a small single-player survival mode. Known issues are listed above (lighting, some block models, camera spin, multiplayer chunk/position problems, no other dimensions yet).

Build with `.\build.bat` (MinGW-w64) and run `build\MinecraftC.exe`. See the [English project guide](docs/PROJECT_GUIDE.en.md) for the file map.

**Licence:** free to read, modify and share — **selling the original or any modified build is not allowed.**
