# MCM 生物模型格式（Minecraft C Model）

> 这是 Minecraft C 自己的实体/生物模型格式。C 运行时一个字节的 Mojang 模型都不带：
> `tools/entitydump/EntityDump.java` 读取**玩家自己的**客户端 jar，调用
> `EntityModelSet.vanilla()` 把每个 `ModelPart` 烘焙出来，写成 `.mcm`。
> `.mcm` 只存在于 `<资源目录>\实体模型\`，和 `textures.pack` 一样属于本机缓存。

---

## 1. 为什么是这个形状

原版实体模型不是 JSON，而是 Java 类里的 `PartDefinition` / `CubeListBuilder` 树。
运行时逐类反射编译太重，逐条解析字节码又太脆；最稳的拆法是让原版自己把
`ModelPart` 树建出来，然后在 JVM 里把它拍平成“零件数组 + 四边形数组”。

MCM 只保留渲染真正需要的东西：

* 零件名（`head`、`right_arm`、`left_front_leg`……），动画按名字分类；
* 父子关系（矩阵沿树累乘）；
* 每个零件的枢轴、静止旋转、缩放；
* 四边形：4 个顶点 `(x,y,z,u,v)` + 一个面法线。

它不包含动画代码、纹理、实体类型、碰撞箱——这些分别属于渲染器/贴图/实体表。

---

## 2. 文件布局（小端）

```
MCM1
u32  version          // 1
u32  tex_w            // 原版 LayerDefinition 的材质宽（仅参考）
u32  tex_h
u32  part_count
u32  quad_count
u32  name_len
char name[name_len]   // "minecraft:cow#main"
```

### 2.1 零件表（part_count 个）

```
u16  name_len
char name[name_len]
u16  parent           // 0xFFFF = 根；否则是前面零件的下标
u32  quad_start
u32  quad_count
u32  visible          // 0/1
u32  skip_draw        // 0/1
f32  pivot_x, pivot_y, pivot_z
f32  rot_x, rot_y, rot_z
f32  scale_x, scale_y, scale_z
```

### 2.2 四边形表（quad_count 个）

```
4 × (f32 x, f32 y, f32 z, f32 u, f32 v)
f32 normal_x, normal_y, normal_z
```

四边形按原版 `ModelPart.Polygon` 的顶点顺序原样保存；C 端展开成两个三角形：

```
0-1-2, 0-2-3
```

---

## 3. 坐标与变换

### 3.1 原版模型空间

* 1 个单位 = 1/16 方块；
* `+Y` 指向**下**；脚底通常在 `y = 24`，头顶在 `y = 0` 附近；
* 模型面朝 `-Z`（原版渲染器再按实体朝向旋转）。

MCM 直接保留这些坐标，不做预翻转，方便和 Java 端对照。

### 3.2 C 端到世界

`entitymodel.c` 对每个实体做一次基础矩阵：

```
world = T(feet) * Ry(yaw + 180°) * T(0, foot_y*scale/16, 0)
        * S(scale/16, -scale/16, scale/16)
```

* `foot_y` 在加载时从所有顶点里取最大 `y`（模型空间的“最低点”），所以鱼、鱿鱼、蝙蝠
  不会按人形脚底硬对齐；
* `S` 的 `-Y` 把模型空间翻成世界空间（Y 向上）；
* `scale` 对巨人等特例生效（巨人 6 倍），其余为 1；
* 零件矩阵在模型空间里累乘：

```
part = parent * T(pivot) * Rz(rot_z + anim_z) * Ry(rot_y + anim_y)
       * Rx(rot_x + anim_x) * S(scale)
```

### 3.3 零件角色

加载时按名字分类（`ROLE_HEAD / BODY / ARM / LEG / WING / TAIL`），并记录
left/right、front/hind、数字后缀。动画只是往静止旋转上叠加小角度：

* 头：随玩家视线有限偏转；
* 手臂/腿：`sin(walk)` 交替摆动；
* 四足：前后腿按对角步态错相；
* 蜘蛛：按 `leg0..leg7` 的奇偶错相；
* 翅膀：按时间扇动；尾巴：左右轻摆。

原版每个生物自己的 `setupAnim()` 没有搬过来——这是有意的取舍：MCM 是几何格式，
动画是 C 渲染器的一套通用规则。需要精确原版动作时，再给特定实体加专用动画器。

---

## 4. 模型层与文件名

原版一个实体可能有多层：`minecraft:cow#main`、`minecraft:cow_baby#main`、
`minecraft:sheep#wool`、`minecraft:creeper#armor`……
导出器把 `EntityModelSet.vanilla()` 返回的全部层都写出来（26.3 是 361 层）。

文件名由层名转义而来：

```
minecraft:cow#main        -> minecraft_cow_main.mcm
minecraft:cow_baby#main   -> minecraft_cow_baby_main.mcm
minecraft:chest_boat/oak#main -> minecraft_chest_boat_oak_main.mcm
```

`index.txt` 记录：

```
layer|file|texw|texh|parts|quads
```

`src/entityvisual.c` 是“实体注册名 → 主层/贴图/可选叠加层”的表，由
`tools/gen_entityvisual.py` 生成。C 端不猜文件名，只按层名查找。

---

## 5. 生成

前提：本机有 Minecraft Java 版客户端 jar（26.2/26.3），以及一个 JDK 25（26.3 的 class 版本是 69；Minecraft 自己也需要它）。

```bat
:: 1. 把客户端 jar 放进 build\MC-26.2-Assets\
:: 2. 生成/刷新全部实体模型
build.bat entity
```

`build.bat entity` 会：

1. 从 `build\MC-26.2-Assets\*.jar` 里找客户端 jar；
2. `javac` 编译 `tools\entitydump\EntityDump.java`；
3. 用 `%APPDATA%\.minecraft\libraries` 作为额外 classpath（`EntityModelSet.vanilla()`
   需要 Guava / FastUtil / JOML 等库）；
4. 写出 `build\MC-26.2-Assets\实体模型\*.mcm` + `index.txt`。

如果客户端 jar 不在默认位置，JDK 不在 PATH，或者库目录不同，直接改 `build.bat entity`
里的 `MCJAR` / `--libs` 两行即可。

> 这个步骤只在开发/更新资源时需要。C 游戏运行时不需要 Java，也不会联网。

---

## 6. 加载与纹理

1. `app.c` 在纹理包应用成功后调用 `entity_models_load(<资源目录>)`；
2. `entitymodel.c` 扫 `实体模型\*.mcm`，解析到 CPU 数组，不急着建 VBO；
3. 第一次绘制某个层时上传 VAO/VBO/IBO；
4. 纹理按 `entityvisual.c` 里的路径（如 `entity/cow/cow_temperate.png`）从
   `textures.pack` 取像素，上传成独立的 `GL_TEXTURE_2D`（实体贴图尺寸不固定，
   所以不能塞进方块用的 2D array）；
5. 贴图缺失/资源没就绪时，`entity_model_draw()` 返回 false，`game.c` 回退到原来的
   方块人，保证世界不会因为模型缺失而空白。

---

## 7. 当前边界

* 只绘制 `#main`；`#armor`、`#wool`、`#saddle` 等叠加层目前只支持表里显式列出的
  一个 `overlay_layer`（羊 wool 已接上），其余留给后续；
* 使用 `entityvisual.c` 里的默认变体贴图（牛 temperate、猫 tabby、狼 pale 等），
  不根据服务器下发的 variant 切换；
* 不绘制 baby（表里有 `baby_layer`，渲染器还没接年龄/体型）；
* 通用动画，不是每个生物的 `setupAnim()` 复刻。

这些都不影响格式本身：新增叠加层/变体只需要往 `entityvisual.c` 加字段或行，
不需要改 `.mcm`。
