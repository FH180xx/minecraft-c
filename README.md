# Minecraft C

**用纯 C11 写一个 Minecraft Java 版客户端** —— Win32 + OpenGL 3.3，零第三方依赖（不用 GLFW / SDL / curl / OpenSSL，TLS 走系统 WinHTTP，加密自己实现）。

`V1.0` · Windows · 52 个 C 文件 / 34500 行 · `-Wall -Wextra` 零警告

[中文项目指南](docs/PROJECT_GUIDE.md) · [English Guide](docs/PROJECT_GUIDE.en.md) · [V1.0 优化记录](docs/OPTIMIZATION_V1.0.md) · [使用手册](docs/USER_MANUAL.md) · [架构笔记](CODE_WIKI.md)

---

## 这是什么

它不附带任何游戏资源。启动后读取**你自己**的客户端 `.jar`，在运行时解析方块表、贴图、音效和实体模型，然后：

- **MD3 自绘界面**：主菜单、登录、设置、服务器列表、背包、存档，全部 immediate-mode 手绘，动画带弹性
- **微软账号登录**：OAuth 2.0 设备码流程 → XBL → XSTS → Minecraft，凭证 DPAPI 加密落盘；也支持启动器参数免登录、第三方皮肤站
- **连 Java 服务器**：Handshake → Login → Configuration → Play，压缩帧、AES-CFB8 解密、区块流式接收
- **单人生存**：体素地形、方块碰撞、第一人称移动、破坏/放置、背包与 2×2 合成、五个存档槽、局域网开服

## 快速开始

```powershell
# 1) 把你自己客户端的 jar 放进 build\MC-26.2-Assets\（文件名随意）
# 2) 构建（MinGW-w64 gcc）
.\build.bat
# 3) 运行
build\MinecraftC.exe
```

`.\build.bat test` 跑 12 项无窗口单测，`powershell -File .\build.ps1 -Screenshot` 生成无交互截图。

## 文档

| 文档 | 内容 |
| --- | --- |
| [项目指南（中文，主）](docs/PROJECT_GUIDE.md) | 分层文件地图、每个文件职责与行数、数据流、二次开发指引、代码约定 |
| [Project Guide (English)](docs/PROJECT_GUIDE.en.md) | 英文对照版 |
| [V1.0 优化记录](docs/OPTIMIZATION_V1.0.md) | 接口收敛、8 处内存安全修复、体积精简 764MB→65MB |
| [使用手册](docs/USER_MANUAL.md) | 完整功能、界面、操作、启动器参数说明 |
| [架构笔记](CODE_WIKI.md) | 协议细节、渲染管线、踩过的坑 |
| [实体模型格式](docs/ENTITY_MODEL_FORMAT.md) | 自制 `.mcm` 模型格式 |

## 使用许可（重要）

**代码随便看、随便改、自己用；但不许拿它或二改版去收费。**

- 允许：阅读、学习、自编译、自行修改；**免费**分享原版或二改版（须保留署名、项目来源和本声明，并说明改了什么）
- 禁止：任何形式的收费分发——售卖客户端或二改版、付费整合包、付费下载/代下载、收费资源站上架、付费服务器"专属客户端"、会员制下载等；禁止抹掉署名或把二改冒充原创
- 这是自定义的"非商业 + 禁止收费分发"许可，**不是** OSI 开源许可；商业授权请联系作者
- 游戏资源版权归 Mojang / Microsoft，本项目不附带任何资源，只读取玩家自己的客户端 jar

完整条款见 [项目指南 §11](docs/PROJECT_GUIDE.md#11-使用许可与二改声明重要)。

---

## English

A Minecraft Java Edition client written in pure C11 (Win32 + OpenGL 3.3), with zero third-party dependencies. No assets are bundled: it reads your own client jar at runtime and rebuilds block tables, textures, sounds and entity models, then gives you an MD3 menu, Microsoft device-code sign-in, a full server join pipeline and a small single-player survival mode.

Build with `.\build.bat` (MinGW-w64) and run `build\MinecraftC.exe`. Read the [English project guide](docs/PROJECT_GUIDE.en.md) for the file map and how to fork it.

**Licence:** free to read, modify and share — **selling the original or any modified build is not allowed.**
