# Minecraft C — V1.0 优化记录

> 版本：**V1.0**（唯一当前版本，Git 标签 `v1.0`）
> 分支：`main`
> 构建：MinGW-w64 gcc 14.2.0，`-std=c11 -O2 -Wall -Wextra`，**0 warning**
> 规模：52 个 `src/*.c` 编译单元，100 个 `.c/.h`

---

## 1. 本次做了什么

| 类别 | 内容 |
| --- | --- |
| 接口优化 | 内部实现下沉为 `static`、删除 3 个无人调用的导出接口、版本号收敛为单一来源 |
| 漏洞修复 | 8 处内存安全 / 拒绝服务问题（zip 解包、协议解帧、聊天 NBT、HTTP 响应） |
| 体积精简 | 工程目录 **764 MB → 65 MB**（释放 699 MB），仓库不受影响（`build/` 本就忽略） |
| 版本管理 | `master` 改名 `main`，当前状态打标签 `v1.0`，可随时一键回滚 |
| 构建修复 | `build.ps1` 链接参数错误导致链接失败，已修好并全量重建通过 |

---

## 2. 接口优化

### 2.1 模块对外接口收敛

- 上一轮已完成：删除 31 个未被引用的导出函数及其声明；三份重复的着色器编译实现合并为 `gl_loader` 的 `mc_gl_compile` / `mc_gl_program`。
- 本轮继续：把只在本文件使用的函数全部改成 `static`，不再污染头文件命名空间：

  `chat_now`、`chat_push`、`world_sky_get`、`world_mesh_begin`、`assets_reset`、`trace_clear`、`join_free_chunks` 等，共涉及 26 个文件。

- 删除三个"声明了但没有任何调用者"的接口：

  | 接口 | 位置 | 处理 |
  | --- | --- | --- |
  | `join_block_from_state()` | `join.h` | 只有声明、从未实现 |
  | `os_make_screenshot_dir()` | `os.h` | 只有声明、从未实现 |
  | `mat4_camera_rot()` | `gfx3d.c/.h` | 有实现但零调用，且与现有相机矩阵计算重复 |

- 清理 `join.h` 末尾两行指向已删函数的孤立注释。

### 2.2 版本号单一来源

原来 6 个文件各写一份 `0.3.1` 字面量（日志、聊天提示、客户端标识、窗口标题、菜单页脚），升级必漏改。现在统一到新文件 `src/version.h`：

```c
#define MC_VERSION "1.0"
```

`app.c` / `join.c` / `menu.c` / `platform.c` 全部改为引用该宏，改版本只需动一处。

### 2.3 构建脚本修复

`build.ps1` 的链接参数把 `-lbcrypt` 和 `-lcrypt32` 写在同一个数组元素里，gcc 会把它当成一个不存在的库名 `"bcrypt -lcrypt32"` 而链接失败。已拆成两个参数（与 `build.bat` 一致）。

---

## 3. 漏洞与缺陷修复

### 3.1 ZIP 解包（`mczip.c`）— 堆溢出

1. **stored（method = 0）条目**：直接 `memcpy(dst, comp, comp_size)`，而 `dst` 只按压缩包里声明的 `uncompressed_size` 分配。伪造/损坏的 jar 只要让 `compressed > uncompressed` 即可越界写。
   → 现在要求 `stored <= want`，否则拒绝该条目。

2. **deflate 条目输出上界**：解码器在输出**恰好等于** `want + 1` 时不会报错，会把 `out_len` 返回成 `want + 1`。调用方随后 `buf[len] = 0` 会多写 1 字节，且 `out_len` 与声明值不符。
   → 现在 `got > want` 一律视为损坏条目。

### 3.2 协议解帧（`mcproto.c`）— 拒绝服务 + 未定义行为

3. **解压后长度无上限**：`VarInt(uncompressed_length)` 完全由服务端控制，最大约 2 GB，会直接触发一次同等大小的 `malloc`（恶意服务器可反复触发）。
   → 限制在 8 MB（与帧长度上限一致），越界直接断开并回报"解压长度异常"。

4. **VarInt 累加用有符号 `int` 左移**：第 5 字节 `0x7F << 28` 会溢出 `int`，属于 C 未定义行为，行为随编译器优化变化。
   → 改为无符号累加后再转换，帧长度与解压长度两处都改了。

### 3.3 聊天组件 NBT（`chatfmt.c`）— 栈溢出 + 越界读 + 内存泄漏

5. **递归无深度限制**：`nbt_payload()` 遇到 TAG_List/TAG_Compound 自身递归，深层嵌套的伪造 NBT 可撑爆调用栈（服务器可主动下发）。
   → 深度上限 16 层，超限标记为坏数据并停止解析。

6. **TAG_List 头部未校验**：元素类型字节在 `b->p == b->end` 时仍被读取（越界读 1 字节）；`count` 也不校验，可让解析器空转上亿次。
   → 三处（根、compound 内、payload 内）统一加边界检查，并要求 `0 <= count <= 剩余字节数`。

7. **`Style.color` 使用 `_strdup` 且从不释放**：每条带颜色的聊天消息都会泄漏几份字符串。
   → 改为定长 `char color[32]`，随结构体按值拷贝，无堆分配。

### 3.4 HTTPS 响应（`http.c`）— 内存耗尽

8. **响应体无上限**：`realloc` 按 2 倍增长直到失败，异常或恶意的服务端可以让客户端吃满内存。
   → 上限 16 MB，超限中断并给出"响应体过大"错误。

> 其余检查结论：`deflate_inflate` 输出受 `dst_cap` 约束不会越界；`credentials.c` 走 DPAPI（`CryptProtectData`）加密，密文带程序专属 entropy，明文用 `SecureZeroMemory` 擦除；`mc_read_frame` 帧长度本身已有 8 MB 上限；全项目仅 2 处 `strcpy/strcat`，均在长度校验之后。

---

## 4. 体积精简

| 项目 | 处理 | 释放 |
| --- | --- | --- |
| `build/**.png`（52 张调试截图，含 `ref/` 下 6 MB 大图） | 删除 | 265 MB |
| `tools/ref/node_modules`（minecraft-data 等 JS 参考数据，`npm install` 可恢复） | 删除 | 434 MB |
| `build/` 下临时调试脚本与日志（`dbg.py`、`dead.py`、`statics.py`、`test.log` 等 14 个） | 删除 | < 1 MB |
| `tools/__pycache__`、`build/__pycache__` | 删除 | < 1 MB |

**工程目录 764 MB → 65 MB。**

明确保留（不属于"无关文件"）：

- `build/MC-26.2-Assets/`：本机从你自己的客户端 jar 解出的资源，含 `26.3-Fabric 0.19.5.jar` 本体，删了就得重新放 jar；
- `build/saves/`：游戏存档；
- `build/logo/`：App 图标源文件（`icon.svg` / `icon.ico` / 多尺寸 png），代码未引用但删了无法再生成 exe 图标；
- `build/*_test.exe`：单元测试可执行文件，`build.bat test` 会重建。

> `.gitignore` 已覆盖 `build/`、`*.exe`、`*.png`、`*.log`、`node_modules/`、`__pycache__/`，以上内容本来就不会进仓库，删除只影响本地磁盘。

---

## 5. 验证结果

- 全量重建：`sources: 52 files` → `build ok`，无 warning。
- 单元测试 12 项全部 PASS：

  `json_test`、`cred_test`、`crypto_test`、`inflate_test`、`mcproto_test`、`net_test`、`join_test`、`stream_test`、`mask_test`、`skin_test`、`msa_test`、`zip_test`（用 `build/MC-26.2-Assets/26.3-Fabric 0.19.5.jar`：34227 条目、`stone.png` 解压正确、40 张方块贴图抽样通过）。

- 图形自检：`--screenshot` 渲染 60 帧成功，菜单布局正常，页脚版本号显示为 **MINECRAFT C · V1.0**。
- 可执行文件时间戳与构建时间差 < 3 分钟，构建有效。

---

## 6. Git 版本管理与回滚

### 6.1 当前状态

- 分支：`main`（由 `master` 重命名，`master` 不再存在）
- 标签：`v1.0`（annotated tag，指向本次提交）
- 历史：保留 V1.0 之前的 4 次提交，便于对比

### 6.2 常用操作

```powershell
# 查看当前版本
git describe --tags

# 列出所有版本
git tag -n

# 只是看看 v1.0 的代码
git checkout v1.0

# 出大问题，把工作区整体退回 v1.0（会丢未提交修改）
git reset --hard v1.0

# 只回滚某个文件
git checkout v1.0 -- src/mczip.c
```

### 6.3 后续版本怎么打标签

1. 改 `src/version.h` 的 `MC_VERSION`；
2. 构建 + 跑测试；
3. `git commit -am "feat: ..."`；
4. `git tag -a v1.1 -m "v1.1: <一句话说明>"`。

### 6.4 远端仓库

仓库链接与通行证收到后执行（会**覆盖**远端 `main`，即"删除主分支重建"）：

```powershell
git remote add origin <你的仓库地址>
git push --force origin main
git push origin v1.0
```

---

## 7. 待办

- [ ] 拿到仓库链接与通行证后 force push `main` 与 `v1.0`
- [ ] 下一个版本继续处理：`json.c` 为"找 key"式解析（非严格 JSON 语法），若后续要接更复杂的服务端数据建议换成递归下降 + 深度限制
