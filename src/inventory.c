#include "inventory.h"

#include "blocktable.h"
#include "log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ strings */

static char lower_ascii(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static bool has_ci(const char *s, const char *needle)
{
    size_t n;
    size_t len;
    size_t i;
    size_t k;

    if (s == NULL || needle == NULL) {
        return false;
    }
    n = strlen(needle);
    len = strlen(s);
    if (n == 0 || len < n) {
        return false;
    }
    for (i = 0; i + n <= len; ++i) {
        for (k = 0; k < n; ++k) {
            if (lower_ascii(s[i + k]) != lower_ascii(needle[k])) {
                break;
            }
        }
        if (k == n) {
            return true;
        }
    }
    return false;
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (cap == 0) {
        return;
    }
    if (src == NULL) {
        src = "";
    }
    _snprintf(dst, cap, "%s", src);
    dst[cap - 1] = 0;
}

/* ----------------------------------------------------------------- item table */

typedef struct {
    unsigned short id;
    const char *name;
    const char *desc;
    unsigned int color;
    unsigned short max_stack;
    unsigned char kind;
    unsigned char armor_slot;
    unsigned char armor_points;
    unsigned char category;
    unsigned char icon;
} SynthItem;

static const SynthItem kSynth[] = {
    {ITEM_STICK, "木棍", "合成材料 · 两根木板竖排可以合成", 0x9C7B4A, 64, ITEMK_MATERIAL, 0, 0,
     ITEMCAT_MISC, INV_ICON_STICK},
    {ITEM_COAL, "煤炭", "燃料 · 也可以合成火把和煤炭块", 0x232326, 64, ITEMK_MATERIAL, 0, 0,
     ITEMCAT_MISC, INV_ICON_COAL},
    {ITEM_IRON_INGOT, "铁锭", "精炼金属 · 合成铁块与铁质工具", 0xD6D6D6, 64, ITEMK_MATERIAL, 0, 0,
     ITEMCAT_MISC, INV_ICON_INGOT},
    {ITEM_GOLD_INGOT, "金锭", "贵金属 · 合成金块", 0xF2D249, 64, ITEMK_MATERIAL, 0, 0,
     ITEMCAT_MISC, INV_ICON_INGOT},
    {ITEM_DIAMOND, "钻石", "稀有材料 · 合成钻石块", 0x5BE0D7, 64, ITEMK_MATERIAL, 0, 0,
     ITEMCAT_MISC, INV_ICON_GEM},
    {ITEM_IRON_HELMET, "铁头盔", "护甲 +2 · 戴在头部", 0xC9C9C9, 1, ITEMK_ARMOR, 1, 2,
     ITEMCAT_MISC, INV_ICON_HELMET},
    {ITEM_IRON_CHESTPLATE, "铁胸甲", "护甲 +6 · 穿在胸部", 0xC9C9C9, 1, ITEMK_ARMOR, 2, 6,
     ITEMCAT_MISC, INV_ICON_CHESTPLATE},
    {ITEM_IRON_LEGGINGS, "铁护腿", "护甲 +5 · 穿在腿部", 0xC9C9C9, 1, ITEMK_ARMOR, 3, 5,
     ITEMCAT_MISC, INV_ICON_LEGGINGS},
    {ITEM_IRON_BOOTS, "铁靴子", "护甲 +2 · 穿在脚上", 0xC9C9C9, 1, ITEMK_ARMOR, 4, 2,
     ITEMCAT_MISC, INV_ICON_BOOTS},
    {ITEM_APPLE, "苹果", "食物 · 恢复体力", 0xD94B3F, 64, ITEMK_FOOD, 0, 0, ITEMCAT_MISC,
     INV_ICON_APPLE},
    {ITEM_BREAD, "面包", "食物 · 恢复体力", 0xC98A45, 64, ITEMK_FOOD, 0, 0, ITEMCAT_MISC,
     INV_ICON_BREAD},
    {ITEM_IRON_SWORD, "铁剑", "武器 · 近战", 0xC9C9C9, 1, ITEMK_TOOL, 0, 0, ITEMCAT_MISC,
     INV_ICON_SWORD},
    {ITEM_IRON_PICKAXE, "铁镐", "工具 · 挖掘方块", 0xC9C9C9, 1, ITEMK_TOOL, 0, 0, ITEMCAT_MISC,
     INV_ICON_PICKAXE},
    {ITEM_IRON_AXE, "铁斧", "工具 · 砍伐与战斗", 0xC9C9C9, 1, ITEMK_TOOL, 0, 0, ITEMCAT_MISC,
     INV_ICON_AXE},
    {ITEM_IRON_SHOVEL, "铁锹", "工具 · 挖掘泥土与沙子", 0xC9C9C9, 1, ITEMK_TOOL, 0, 0,
     ITEMCAT_MISC, INV_ICON_SHOVEL},
};

static const char *kCategoryName[ITEMCAT_COUNT] = {"全部", "建筑", "自然", "功能", "装饰",
                                                   "材料"};

static const char *kCategoryDesc[ITEMCAT_COUNT] = {
    "全部物品", "建筑方块 · 可以放置", "自然方块 · 可以放置", "功能方块 · 可以放置",
    "装饰方块 · 可以放置", "材料与杂项"};

const char *item_category_name(int category)
{
    if (category < 0 || category >= ITEMCAT_COUNT) {
        return kCategoryName[ITEMCAT_MISC];
    }
    return kCategoryName[category];
}

static bool valid_item_id(unsigned short id)
{
    if (id == 0) {
        return true;
    }
    if (id < MC_KIND_COUNT) {
        return true;
    }
    return id >= ITEM_SYNTH_BASE && id < ITEM_SYNTH_END;
}

static const SynthItem *synth_item(unsigned short id)
{
    size_t i;
    for (i = 0; i < sizeof(kSynth) / sizeof(kSynth[0]); ++i) {
        if (kSynth[i].id == id) {
            return &kSynth[i];
        }
    }
    return NULL;
}

static unsigned char block_category(unsigned short id)
{
    const char *n;

    if (id == 0 || id >= MC_KIND_COUNT) {
        return ITEMCAT_MISC;
    }
    n = MC_KINDS[id].name;

    /* Decor first: these words also show up in functional block names. */
    if (has_ci(n, "羊毛") || has_ci(n, "混凝土") || has_ci(n, "陶瓦") || has_ci(n, "玻璃") ||
        has_ci(n, "地毯") || has_ci(n, "旗帜") || has_ci(n, "床") || has_ci(n, "蜡烛") ||
        has_ci(n, "头颅") || has_ci(n, "画") || has_ci(n, "花盆") || has_ci(n, "wool") ||
        has_ci(n, "concrete") || has_ci(n, "terracotta") || has_ci(n, "glass") ||
        has_ci(n, "carpet") || has_ci(n, "banner") || has_ci(n, "candle") ||
        has_ci(n, "stained") || has_ci(n, "glazed")) {
        return ITEMCAT_DECOR;
    }

    /* Functional blocks: workstations, redstone, containers. */
    if (has_ci(n, "crafting_table") || has_ci(n, "熔炉") || has_ci(n, "箱子") || has_ci(n, "潜影盒") ||
        has_ci(n, "门") || has_ci(n, "按钮") || has_ci(n, "压力板") || has_ci(n, "活塞") ||
        has_ci(n, "红石") || has_ci(n, "铁轨") || has_ci(n, "漏斗") || has_ci(n, "发射器") ||
        has_ci(n, "投掷器") || has_ci(n, "侦测器") || has_ci(n, "灯") || has_ci(n, "钟") ||
        has_ci(n, "附魔台") || has_ci(n, "酿造") || has_ci(n, "锻造台") || has_ci(n, "制图台") ||
        has_ci(n, "织布机") || has_ci(n, "切石机") || has_ci(n, "砂轮") || has_ci(n, "讲台") ||
        has_ci(n, "营火") || has_ci(n, "信标") || has_ci(n, "命令") || has_ci(n, "结构") ||
        has_ci(n, "chest") || has_ci(n, "furnace") || has_ci(n, "crafting") ||
        has_ci(n, "door") || has_ci(n, "button") || has_ci(n, "pressure") ||
        has_ci(n, "piston") || has_ci(n, "redstone") || has_ci(n, "rail") || has_ci(n, "hopper") ||
        has_ci(n, "dispenser") || has_ci(n, "dropper") || has_ci(n, "observer") ||
        has_ci(n, "beacon") || has_ci(n, "command")) {
        return ITEMCAT_FUNCTION;
    }

    /* Natural terrain and plants. */
    if (has_ci(n, "草") || has_ci(n, "泥土") || has_ci(n, "沙子") || has_ci(n, "砂砾") ||
        has_ci(n, "原木") || has_ci(n, "树叶") || has_ci(n, "矿石") || has_ci(n, "水") ||
        has_ci(n, "岩浆") || has_ci(n, "雪") || has_ci(n, "冰") || has_ci(n, "树苗") ||
        has_ci(n, "花") || has_ci(n, "蘑菇") || has_ci(n, "珊瑚") || has_ci(n, "藤") ||
        has_ci(n, "竹") || has_ci(n, "南瓜") || has_ci(n, "西瓜") || has_ci(n, "仙人掌") ||
        has_ci(n, "海带") || has_ci(n, "海草") || has_ci(n, "睡莲") || has_ci(n, "苔") ||
        has_ci(n, "根") || has_ci(n, "菌") || has_ci(n, "黏土") || has_ci(n, "泥") ||
        has_ci(n, "grass") || has_ci(n, "dirt") || has_ci(n, "sand") || has_ci(n, "log") ||
        has_ci(n, "leaves") || has_ci(n, "ore") || has_ci(n, "water") || has_ci(n, "lava") ||
        has_ci(n, "snow") || has_ci(n, "ice") || has_ci(n, "sapling") || has_ci(n, "flower") ||
        has_ci(n, "mushroom") || has_ci(n, "coral") || has_ci(n, "vine") || has_ci(n, "bamboo") ||
        has_ci(n, "pumpkin") || has_ci(n, "melon") || has_ci(n, "cactus") || has_ci(n, "kelp") ||
        has_ci(n, "seagrass") || has_ci(n, "lily") || has_ci(n, "moss") || has_ci(n, "root") ||
        has_ci(n, "fungus") || has_ci(n, "clay") || has_ci(n, "mud")) {
        return ITEMCAT_NATURE;
    }

    /* Everything structural that is left. */
    if (has_ci(n, "木板") || has_ci(n, "石") || has_ci(n, "砖") || has_ci(n, "楼梯") ||
        has_ci(n, "台阶") || has_ci(n, "墙") || has_ci(n, "柱") || has_ci(n, "梁") ||
        has_ci(n, "sandstone") || has_ci(n, "石英") || has_ci(n, "铜") || has_ci(n, "瓦") ||
        has_ci(n, "planks") || has_ci(n, "brick") || has_ci(n, "stone") ||
        has_ci(n, "stairs") || has_ci(n, "slab") || has_ci(n, "wall") || has_ci(n, "pillar") ||
        has_ci(n, "sandstone") || has_ci(n, "quartz") || has_ci(n, "copper") || has_ci(n, "tile")) {
        return ITEMCAT_BUILD;
    }
    return ITEMCAT_MISC;
}

ItemInfo item_info(unsigned short id)
{
    ItemInfo info;
    memset(&info, 0, sizeof(info));
    info.id = id;
    info.max_stack = 64;
    info.icon = INV_ICON_BLOCK;

    if (id == 0) {
        info.name = "空";
        info.desc = "空的物品栏格子";
        info.color = 0x6B6B6B;
        info.max_stack = 0;
        return info;
    }
    if (id < MC_KIND_COUNT) {
        const McKindDef *k = &MC_KINDS[id];
        info.name = k->name;
        info.category = block_category(id);
        info.desc = kCategoryDesc[info.category];
        info.color = k->color;
        info.kind = ITEMK_BLOCK;
        info.block = id;
        info.tex = k->side;
        info.max_stack = 64;
        info.icon = INV_ICON_BLOCK;
        return info;
    }
    {
        const SynthItem *s = synth_item(id);
        if (s != NULL) {
            info.name = s->name;
            info.desc = s->desc;
            info.color = s->color;
            info.max_stack = s->max_stack;
            info.kind = s->kind;
            info.armor_slot = s->armor_slot;
            info.armor_points = s->armor_points;
            info.category = s->category;
            info.icon = s->icon;
            return info;
        }
    }
    info.name = "未知物品";
    info.desc = "这个物品没有定义";
    info.color = 0xFF00FF;
    info.max_stack = 1;
    return info;
}

const char *item_name(unsigned short id)
{
    return item_info(id).name;
}

/* Item ids in the jar's namespaces, for the icon lookup. Block items keep
 * using the block texture array; these are the synthetic tool/material ids. */
const char *item_texture_name(unsigned short id)
{
    switch (id) {
    case ITEM_STICK:
        return "stick";
    case ITEM_COAL:
        return "coal";
    case ITEM_IRON_INGOT:
        return "iron_ingot";
    case ITEM_GOLD_INGOT:
        return "gold_ingot";
    case ITEM_DIAMOND:
        return "diamond";
    case ITEM_IRON_HELMET:
        return "iron_helmet";
    case ITEM_IRON_CHESTPLATE:
        return "iron_chestplate";
    case ITEM_IRON_LEGGINGS:
        return "iron_leggings";
    case ITEM_IRON_BOOTS:
        return "iron_boots";
    case ITEM_APPLE:
        return "apple";
    case ITEM_BREAD:
        return "bread";
    case ITEM_IRON_SWORD:
        return "iron_sword";
    case ITEM_IRON_PICKAXE:
        return "iron_pickaxe";
    case ITEM_IRON_AXE:
        return "iron_axe";
    case ITEM_IRON_SHOVEL:
        return "iron_shovel";
    default:
        return NULL;
    }
}

unsigned int item_color(unsigned short id)
{
    return item_info(id).color;
}

unsigned short item_max_stack(unsigned short id)
{
    return item_info(id).max_stack;
}

bool item_is_block(unsigned short id)
{
    return id > 0 && id < MC_KIND_COUNT;
}

int item_armor_slot(unsigned short id)
{
    return item_info(id).armor_slot;
}

int item_armor_points(unsigned short id)
{
    return item_info(id).armor_points;
}

int item_total_armor(const Inventory *inv)
{
    int i;
    int total = 0;
    for (i = 0; i < INV_ARMOR; ++i) {
        total += item_armor_points(inv->slots[INV_MAIN + INV_HOTBAR + i].id);
    }
    return total;
}

bool item_matches_tag(unsigned short id, unsigned char tag)
{
    const char *n;
    if (id == 0 || id >= MC_KIND_COUNT) {
        return false;
    }
    n = MC_KINDS[id].name;
    if (tag == INV_TAG_LOG) {
        return has_ci(n, "原木") || has_ci(n, "木头") || has_ci(n, "log");
    }
    if (tag == INV_TAG_PLANKS) {
        return has_ci(n, "木板") || has_ci(n, "planks");
    }
    return false;
}

unsigned short inventory_find_block(const char *name)
{
    int i;
    if (name == NULL) {
        return 0;
    }
    for (i = 1; i < MC_KIND_COUNT; ++i) {
        if (strcmp(MC_KINDS[i].name, name) == 0) {
            return (unsigned short)i;
        }
    }
    return 0;
}

/* Vanilla registry names for the synthetic (non-block) items above. */
static const struct {
    const char *name;
    unsigned short id;
} kItemAlias[] = {
    {"stick", ITEM_STICK},
    {"coal", ITEM_COAL},
    {"charcoal", ITEM_COAL},
    {"iron_ingot", ITEM_IRON_INGOT},
    {"gold_ingot", ITEM_GOLD_INGOT},
    {"diamond", ITEM_DIAMOND},
    {"iron_helmet", ITEM_IRON_HELMET},
    {"iron_chestplate", ITEM_IRON_CHESTPLATE},
    {"iron_leggings", ITEM_IRON_LEGGINGS},
    {"iron_boots", ITEM_IRON_BOOTS},
    {"apple", ITEM_APPLE},
    {"bread", ITEM_BREAD},
    {"iron_sword", ITEM_IRON_SWORD},
    {"iron_pickaxe", ITEM_IRON_PICKAXE},
    {"iron_axe", ITEM_IRON_AXE},
    {"iron_shovel", ITEM_IRON_SHOVEL},
};

/* Maps a server registry name ("minecraft:iron_sword") to a local item id, or 0
 * when this client has no icon/behaviour for it. Used when the server's window 0
 * is imported into the playable backpack. */
unsigned short inventory_find_item(const char *name)
{
    const char *bare = name;
    int i;
    if (name == NULL || name[0] == 0) {
        return 0;
    }
    if (strncmp(bare, "minecraft:", 10) == 0) {
        bare += 10;
    }
    i = (int)inventory_find_block(bare);
    if (i != 0) {
        return (unsigned short)i;
    }
    for (i = 0; i < (int)(sizeof(kItemAlias) / sizeof(kItemAlias[0])); ++i) {
        if (strcmp(kItemAlias[i].name, bare) == 0) {
            return kItemAlias[i].id;
        }
    }
    return 0;
}

static unsigned short planks_for_log(unsigned short log)
{
    const char *name;
    char buf[96];
    const char *p;

    if (!item_matches_tag(log, INV_TAG_LOG)) {
        return BLK_PLANKS;
    }
    name = MC_KINDS[log].name;
    p = strstr(name, "原木");
    if (p != NULL) {
        size_t before = (size_t)(p - name);
        if (before + strlen("木板") + strlen(p + strlen("原木")) + 1 < sizeof(buf)) {
            memcpy(buf, name, before);
            memcpy(buf + before, "木板", strlen("木板"));
            copy_str(buf + before + strlen("木板"), sizeof(buf) - before - strlen("木板"),
                     p + strlen("原木"));
            {
                unsigned short id = inventory_find_block(buf);
                if (id != 0) {
                    return id;
                }
            }
        }
    }
    p = strstr(name, "_log");
    if (p != NULL) {
        size_t before = (size_t)(p - name);
        copy_str(buf, sizeof(buf), name);
        if (before + strlen("_planks") < sizeof(buf)) {
            copy_str(buf + before, sizeof(buf) - before, "_planks");
            {
                unsigned short id = inventory_find_block(buf);
                if (id != 0) {
                    return id;
                }
            }
        }
    }
    return BLK_PLANKS;
}

/* ---------------------------------------------------------------- inventory */

ItemStack *inv_slot(Inventory *inv, int zone, int index)
{
    if (zone == INV_ZONE_MAIN && index >= 0 && index < INV_MAIN) {
        return &inv->slots[index];
    }
    if (zone == INV_ZONE_HOTBAR && index >= 0 && index < INV_HOTBAR) {
        return &inv->slots[INV_MAIN + index];
    }
    if (zone == INV_ZONE_ARMOR && index >= 0 && index < INV_ARMOR) {
        return &inv->slots[INV_MAIN + INV_HOTBAR + index];
    }
    if (zone == INV_ZONE_CRAFT && index >= 0 && index < INV_CRAFT) {
        return &inv->craft[index];
    }
    if (zone == INV_ZONE_CURSOR) {
        return &inv->cursor;
    }
    return NULL;
}

const ItemStack *inv_slot_const(const Inventory *inv, int zone, int index)
{
    return inv_slot((Inventory *)inv, zone, index);
}

static int stack_room(const ItemStack *s, unsigned short id, int max)
{
    if (s->id == 0) {
        return max;
    }
    if (s->id == id && s->count < max) {
        return max - s->count;
    }
    return 0;
}

int inventory_count(const Inventory *inv, unsigned short id)
{
    int i;
    int n = 0;
    for (i = 0; i < INV_MAIN + INV_HOTBAR; ++i) {
        if (inv->slots[i].id == id) {
            n += inv->slots[i].count;
        }
    }
    return n;
}

static int space_in_zone(const Inventory *inv, int first, int last, unsigned short id, int max)
{
    int i;
    int room = 0;
    for (i = first; i < last; ++i) {
        room += stack_room(&inv->slots[i], id, max);
    }
    return room;
}

static int inventory_space_for(const Inventory *inv, unsigned short id, int max)
{
    /* The cursor is not a destination for crafted output, so it deliberately
     * does not count as room here. */
    return space_in_zone(inv, 0, INV_MAIN + INV_HOTBAR, id, max);
}

bool inventory_has_space(const Inventory *inv, unsigned short id, int count)
{
    return inventory_space_for(inv, id, item_max_stack(id)) >= count;
}

static int add_to_zone(Inventory *inv, int first, int last, unsigned short id, int count)
{
    int max = item_max_stack(id);
    int added = 0;
    int i;

    if (id == 0 || count <= 0 || max <= 0) {
        return 0;
    }
    /* merge first, so stacks stay tidy */
    for (i = first; i < last && added < count; ++i) {
        ItemStack *s = &inv->slots[i];
        if (s->id == id && s->count < max) {
            int n = max - s->count;
            if (n > count - added) {
                n = count - added;
            }
            s->count = (uint8_t)(s->count + n);
            added += n;
        }
    }
    /* then fill empty cells */
    for (i = first; i < last && added < count; ++i) {
        ItemStack *s = &inv->slots[i];
        if (s->id == 0) {
            int n = count - added;
            if (n > max) {
                n = max;
            }
            s->id = id;
            s->count = (uint8_t)n;
            added += n;
        }
    }
    if (added > 0) {
        inv->dirty = true;
    }
    return added;
}

int inventory_add(Inventory *inv, unsigned short id, int count)
{
    /* Merge across both zones first, then use empty cells from the backpack
     * towards the hotbar. This tops up a partly-used hotbar stack instead of
     * creating a second stack in the backpack. */
    int added = add_to_zone(inv, 0, INV_MAIN + INV_HOTBAR, id, count);
    if (added > 0) {
        inv->dirty = true;
    }
    return added;
}

int inventory_add_hotbar(Inventory *inv, unsigned short id, int count)
{
    int added = add_to_zone(inv, INV_MAIN, INV_MAIN + INV_HOTBAR, id, count);
    if (added < count) {
        added += add_to_zone(inv, 0, INV_MAIN, id, count - added);
    }
    if (added > 0) {
        inv->dirty = true;
    }
    return added;
}

int inventory_remove(Inventory *inv, unsigned short id, int count)
{
    int removed = 0;
    int i;
    if (count <= 0) {
        return 0;
    }
    for (i = 0; i < INV_MAIN + INV_HOTBAR && removed < count; ++i) {
        ItemStack *s = &inv->slots[i];
        if (s->id == id && s->count > 0) {
            int n = s->count;
            if (n > count - removed) {
                n = count - removed;
            }
            s->count = (uint8_t)(s->count - n);
            if (s->count == 0) {
                s->id = 0;
            }
            removed += n;
        }
    }
    if (removed > 0) {
        inv->dirty = true;
    }
    return removed;
}

static void sort_zone(Inventory *inv, int first, int last)
{
    ItemStack all[INV_MAIN];
    ItemStack packed[INV_MAIN];
    int n = 0;
    int m = 0;
    int i;
    int j;

    for (i = first; i < last && n < INV_MAIN; ++i) {
        if (inv->slots[i].id != 0 && inv->slots[i].count > 0) {
            all[n++] = inv->slots[i];
        }
        inv->slots[i].id = 0;
        inv->slots[i].count = 0;
    }
    /* insertion sort by item id (blocks first, synthetic materials last) */
    for (i = 1; i < n; ++i) {
        ItemStack key = all[i];
        j = i - 1;
        while (j >= 0 && all[j].id > key.id) {
            all[j + 1] = all[j];
            --j;
        }
        all[j + 1] = key;
    }
    /* merge equal neighbouring stacks, then compact */
    for (i = 0; i < n; ++i) {
        if (m > 0 && packed[m - 1].id == all[i].id) {
            int max = item_max_stack(all[i].id);
            int room = max - packed[m - 1].count;
            if (room > 0) {
                int take = all[i].count < room ? all[i].count : room;
                packed[m - 1].count = (uint8_t)(packed[m - 1].count + take);
                all[i].count = (uint8_t)(all[i].count - take);
            }
        }
        if (all[i].count > 0) {
            packed[m++] = all[i];
        }
    }
    for (i = 0; i < m; ++i) {
        inv->slots[first + i] = packed[i];
    }
}

void inventory_sort(Inventory *inv)
{
    /* Sort the two zones separately: sorting must never drag the player's
     * ready-to-place hotbar into the backpack. */
    sort_zone(inv, 0, INV_MAIN);
    sort_zone(inv, INV_MAIN, INV_MAIN + INV_HOTBAR);
    inv->dirty = true;
}

static int find_source(Inventory *inv, unsigned short id, unsigned char tag, int skip)
{
    int i;
    for (i = 0; i < INV_MAIN + INV_HOTBAR; ++i) {
        const ItemStack *s = &inv->slots[i];
        if (i == skip || s->id == 0 || s->count == 0) {
            continue;
        }
        if (tag != INV_TAG_NONE) {
            if (item_matches_tag(s->id, tag)) {
                return i;
            }
        } else if (s->id == id) {
            return i;
        }
    }
    return -1;
}

void inventory_quick_move(Inventory *inv, int zone, int index)
{
    ItemStack *src = inv_slot(inv, zone, index);
    int added = 0;
    if (src == NULL || src->id == 0 || src->count == 0) {
        return;
    }
    if (zone == INV_ZONE_MAIN) {
        added = add_to_zone(inv, INV_MAIN, INV_MAIN + INV_HOTBAR, src->id, src->count);
    } else if (zone == INV_ZONE_HOTBAR) {
        added = add_to_zone(inv, 0, INV_MAIN, src->id, src->count);
    } else if (zone == INV_ZONE_ARMOR || zone == INV_ZONE_CRAFT) {
        added = add_to_zone(inv, 0, INV_MAIN, src->id, src->count);
        if (added < src->count) {
            added += add_to_zone(inv, INV_MAIN, INV_MAIN + INV_HOTBAR, src->id,
                                 src->count - added);
        }
    }
    if (added > 0) {
        src->count = (uint8_t)(src->count - added);
        if (src->count == 0) {
            src->id = 0;
        }
        inv->dirty = true;
    }
}

void inventory_return_cursor(Inventory *inv)
{
    int added;
    if (inv->cursor.id == 0 || inv->cursor.count == 0) {
        return;
    }
    added = inventory_add(inv, inv->cursor.id, inv->cursor.count);
    if (added > 0) {
        inv->cursor.count = (uint8_t)(inv->cursor.count - added);
        if (inv->cursor.count == 0) {
            inv->cursor.id = 0;
        }
        inv->dirty = true;
    }
}

int inventory_empty_slots(const Inventory *inv, int zone)
{
    int first;
    int last;
    int i;
    int n = 0;
    if (zone == INV_ZONE_MAIN) {
        first = 0;
        last = INV_MAIN;
    } else if (zone == INV_ZONE_HOTBAR) {
        first = INV_MAIN;
        last = INV_MAIN + INV_HOTBAR;
    } else {
        return 0;
    }
    for (i = first; i < last; ++i) {
        if (inv->slots[i].id == 0 || inv->slots[i].count == 0) {
            ++n;
        }
    }
    return n;
}

unsigned short inventory_drop_for(unsigned short block)
{
    static unsigned short diamond_ore = 0xFFFF;
    if (block >= MC_KIND_COUNT) {
        return block;
    }
    if (block == 0 || block == BLK_WATER || block == BLK_BEDROCK) {
        return 0;
    }
    if (diamond_ore == 0xFFFF) {
        diamond_ore = inventory_find_block("diamond_ore");
    }
    switch (block) {
    case BLK_GRASS:
        return BLK_DIRT;
    case BLK_STONE:
        return BLK_COBBLE;
    case BLK_COAL:
        return ITEM_COAL;
    case BLK_IRON:
        return ITEM_IRON_INGOT;
    default:
        break;
    }
    if (block == diamond_ore) {
        return ITEM_DIAMOND;
    }
    return block;
}

/* ------------------------------------------------------------------ recipes */

static Recipe kRecipes[10];
static int kRecipeCount = 0;
static bool kRecipesReady = false;

static void recipe_init(void)
{
    unsigned short workbench = inventory_find_block("crafting_table");
    unsigned short bricks = inventory_find_block("stone_bricks");
    unsigned short sandstone = inventory_find_block("sandstone");
    unsigned short iron_block = inventory_find_block("iron_block");
    unsigned short coal_block = inventory_find_block("coal_block");
    unsigned short diamond_block = inventory_find_block("diamond_block");
    unsigned short torch = inventory_find_block("torch");
    int n = 0;
    Recipe r;

    if (workbench == 0) {
        workbench = 174;
    }
    if (bricks == 0) {
        bricks = 262;
    }
    if (sandstone == 0) {
        sandstone = 16;
    }
    if (iron_block == 0) {
        iron_block = 158;
    }
    if (coal_block == 0) {
        coal_block = 349;
    }
    if (diamond_block == 0) {
        diamond_block = 173;
    }
    if (torch == 0) {
        torch = 168;
    }

    memset(&r, 0, sizeof(r));
    r.name = "crafting_table";
    r.hint = "四个格子各放一个原木（任意木头）";
    r.out = workbench;
    r.out_count = 1;
    r.tag[0] = r.tag[1] = r.tag[2] = r.tag[3] = INV_TAG_LOG;
    kRecipes[n++] = r;

    memset(&r, 0, sizeof(r));
    r.name = "木板";
    r.hint = "一个原木可以做出四块木板";
    r.out = BLK_PLANKS;
    r.out_count = 4;
    r.tag[0] = INV_TAG_LOG;
    r.dynamic_planks = true;
    kRecipes[n++] = r;

    memset(&r, 0, sizeof(r));
    r.name = "木棍";
    r.hint = "两块木板竖着放，做出四根木棍";
    r.out = ITEM_STICK;
    r.out_count = 4;
    r.tag[0] = INV_TAG_PLANKS;
    r.tag[2] = INV_TAG_PLANKS;
    kRecipes[n++] = r;

    memset(&r, 0, sizeof(r));
    r.name = "工作台（木板）";
    r.hint = "四块木板也能拼出工作台";
    r.out = workbench;
    r.out_count = 1;
    r.tag[0] = r.tag[1] = r.tag[2] = r.tag[3] = INV_TAG_PLANKS;
    kRecipes[n++] = r;

    memset(&r, 0, sizeof(r));
    r.name = "torch";
    r.hint = "煤炭放上面、木棍放下面，做出四根火把";
    r.out = torch;
    r.out_count = 4;
    r.in[0] = ITEM_COAL;
    r.in[2] = ITEM_STICK;
    kRecipes[n++] = r;

    memset(&r, 0, sizeof(r));
    r.name = "stone_bricks";
    r.hint = "四个圆石压成一块石砖";
    r.out = bricks;
    r.out_count = 1;
    r.in[0] = r.in[1] = r.in[2] = r.in[3] = BLK_COBBLE;
    kRecipes[n++] = r;

    memset(&r, 0, sizeof(r));
    r.name = "sandstone";
    r.hint = "四个沙子压成一块砂岩";
    r.out = sandstone;
    r.out_count = 1;
    r.in[0] = r.in[1] = r.in[2] = r.in[3] = BLK_SAND;
    kRecipes[n++] = r;

    memset(&r, 0, sizeof(r));
    r.name = "铁块";
    r.hint = "四个铁锭铸成一块铁块";
    r.out = iron_block;
    r.out_count = 1;
    r.in[0] = r.in[1] = r.in[2] = r.in[3] = ITEM_IRON_INGOT;
    kRecipes[n++] = r;

    memset(&r, 0, sizeof(r));
    r.name = "煤炭块";
    r.hint = "四个煤炭压成一块煤炭块";
    r.out = coal_block;
    r.out_count = 1;
    r.in[0] = r.in[1] = r.in[2] = r.in[3] = ITEM_COAL;
    kRecipes[n++] = r;

    memset(&r, 0, sizeof(r));
    r.name = "钻石块";
    r.hint = "四颗钻石压成一块钻石块";
    r.out = diamond_block;
    r.out_count = 1;
    r.in[0] = r.in[1] = r.in[2] = r.in[3] = ITEM_DIAMOND;
    kRecipes[n++] = r;

    kRecipeCount = n;
    kRecipesReady = true;
}

int inventory_recipe_count(void)
{
    if (!kRecipesReady) {
        recipe_init();
    }
    return kRecipeCount;
}

const Recipe *inventory_recipe(int index)
{
    if (!kRecipesReady) {
        recipe_init();
    }
    if (index < 0 || index >= kRecipeCount) {
        return NULL;
    }
    return &kRecipes[index];
}

static bool slot_ok(const ItemStack *s, const Recipe *r, int i)
{
    if (s->id == 0 || s->count == 0) {
        return r->in[i] == 0 && r->tag[i] == INV_TAG_NONE;
    }
    if (r->tag[i] != INV_TAG_NONE) {
        return item_matches_tag(s->id, r->tag[i]);
    }
    return r->in[i] != 0 && s->id == r->in[i];
}

bool inventory_recipe_match(const Inventory *inv, unsigned short *out, int *out_count,
                            char *name, size_t name_cap, int *times)
{
    int r;
    int i;

    if (!kRecipesReady) {
        recipe_init();
    }
    if (out != NULL) {
        *out = 0;
    }
    if (out_count != NULL) {
        *out_count = 0;
    }
    if (times != NULL) {
        *times = 0;
    }
    for (r = 0; r < kRecipeCount; ++r) {
        const Recipe *rec = &kRecipes[r];
        bool ok = true;
        int t = 255;
        for (i = 0; i < INV_CRAFT; ++i) {
            if (!slot_ok(&inv->craft[i], rec, i)) {
                ok = false;
                break;
            }
            if (inv->craft[i].id != 0 && inv->craft[i].count < t) {
                t = inv->craft[i].count;
            }
        }
        if (!ok) {
            continue;
        }
        if (t == 255 || t <= 0) {
            continue;
        }
        if (out != NULL) {
            if (rec->dynamic_planks) {
                *out = planks_for_log(inv->craft[0].id);
            } else {
                *out = rec->out;
            }
        }
        if (out_count != NULL) {
            *out_count = rec->out_count;
        }
        if (name != NULL) {
            copy_str(name, name_cap, rec->name);
        }
        if (times != NULL) {
            *times = t;
        }
        return true;
    }
    return false;
}

int inventory_fill_recipe(Inventory *inv, const Recipe *r, char *msg, size_t msg_cap)
{
    int i;
    int filled = 0;
    char missing[96];
    int missing_n = 0;

    if (r == NULL) {
        copy_str(msg, msg_cap, "没有这个配方");
        return 0;
    }
    /* put the previous contents back first; refuse when the backpack cannot hold them */
    for (i = 0; i < INV_CRAFT; ++i) {
        ItemStack *s = &inv->craft[i];
        if (s->id != 0 && s->count > 0) {
            int added = inventory_add(inv, s->id, s->count);
            s->count = (uint8_t)(s->count - added);
            if (s->count == 0) {
                s->id = 0;
            } else {
                copy_str(msg, msg_cap, "背包已满，无法取回合成格里的材料");
                return 0;
            }
        }
    }

    missing[0] = 0;
    for (i = 0; i < INV_CRAFT; ++i) {
        int found;
        if (r->in[i] == 0 && r->tag[i] == INV_TAG_NONE) {
            continue;
        }
        found = find_source(inv, r->in[i], r->tag[i], -1);
        if (found < 0) {
            const char *need = r->tag[i] == INV_TAG_LOG ? "原木"
                               : r->tag[i] == INV_TAG_PLANKS ? "木板"
                                                             : item_name(r->in[i]);
            if (missing[0] != 0) {
                size_t l = strlen(missing);
                _snprintf(missing + l, sizeof(missing) - l, "、%s", need);
            } else {
                copy_str(missing, sizeof(missing), need);
            }
            ++missing_n;
            continue;
        }
        inv->craft[i].id = inv->slots[found].id;
        inv->craft[i].count = 1;
        inv->slots[found].count = (uint8_t)(inv->slots[found].count - 1);
        if (inv->slots[found].count == 0) {
            inv->slots[found].id = 0;
        }
        ++filled;
    }
    inv->dirty = true;
    if (missing_n > 0) {
        _snprintf(msg, msg_cap, "已放入 %d 个材料，还缺：%s", filled, missing);
    } else if (filled > 0) {
        _snprintf(msg, msg_cap, "材料已放入，点击输出格合成「%s」", r->name);
    } else {
        copy_str(msg, msg_cap, "背包里没有这个配方需要的材料");
    }
    msg[msg_cap > 0 ? msg_cap - 1 : 0] = 0;
    return filled;
}

int inventory_craft(Inventory *inv, int times, char *msg, size_t msg_cap)
{
    unsigned short out = 0;
    int out_count = 0;
    int max_times = 0;
    int i;
    int space;
    int made;
    int added;
    char name[64];

    name[0] = 0;
    if (!inventory_recipe_match(inv, &out, &out_count, name, sizeof(name), &max_times)) {
        copy_str(msg, msg_cap, "合成格里还没有匹配的配方");
        return 0;
    }
    if (times <= 0 || times > max_times) {
        times = max_times;
    }
    if (times <= 0 || out == 0 || out_count <= 0) {
        copy_str(msg, msg_cap, "材料不足");
        return 0;
    }
    space = inventory_space_for(inv, out, item_max_stack(out));
    {
        int by_space = space / out_count;
        if (by_space < times) {
            times = by_space;
        }
    }
    if (times <= 0) {
        copy_str(msg, msg_cap, "背包已满，先整理出空位再合成");
        return 0;
    }
    for (i = 0; i < INV_CRAFT; ++i) {
        if (inv->craft[i].id != 0) {
            if (inv->craft[i].count <= times) {
                inv->craft[i].id = 0;
                inv->craft[i].count = 0;
            } else {
                inv->craft[i].count = (uint8_t)(inv->craft[i].count - times);
            }
        }
    }
    made = out_count * times;
    added = inventory_add(inv, out, made);
    inv->dirty = true;
    if (added < made) {
        _snprintf(msg, msg_cap, "背包几乎满了：只装下 %d 个「%s」", added, item_name(out));
    } else {
        _snprintf(msg, msg_cap, "已合成「%s」×%d", item_name(out), made);
    }
    msg[msg_cap > 0 ? msg_cap - 1 : 0] = 0;
    return times;
}

/* ---------------------------------------------------------------- lifecycle */

void inventory_reset(Inventory *inv)
{
    int i;
    for (i = 0; i < INV_STORAGE; ++i) {
        inv->slots[i].id = 0;
        inv->slots[i].count = 0;
    }
    for (i = 0; i < INV_CRAFT; ++i) {
        inv->craft[i].id = 0;
        inv->craft[i].count = 0;
    }
    inv->cursor.id = 0;
    inv->cursor.count = 0;
    inv->selected = 0;
    inv->loaded = false;
    inv->dirty = false;
}

void inventory_seed_start_kit(Inventory *inv)
{
    static const unsigned short kit[INV_HOTBAR] = {BLK_GRASS, BLK_DIRT,  BLK_STONE, BLK_COBBLE,
                                                   BLK_PLANKS, BLK_LOG,  BLK_LEAVES, BLK_SAND,
                                                   BLK_SNOW};
    int i;
    for (i = 0; i < INV_HOTBAR; ++i) {
        ItemStack *s = &inv->slots[INV_MAIN + i];
        s->id = kit[i];
        s->count = 64;
    }
    inv->selected = 0;
    inv->loaded = true;
    inv->dirty = true;
}

void inventory_seed_demo(Inventory *inv)
{
    unsigned short workbench = inventory_find_block("crafting_table");
    unsigned short torch = inventory_find_block("torch");
    unsigned short bricks = inventory_find_block("stone_bricks");
    unsigned short iron_block = inventory_find_block("iron_block");
    unsigned short diamond_block = inventory_find_block("diamond_block");
    int i;
    int n = 0;

    inventory_reset(inv);
    inventory_seed_start_kit(inv);
    /* main backpack: a believable mix of blocks, materials and tools */
    if (workbench != 0) {
        inv->slots[n].id = workbench;
        inv->slots[n++].count = 1;
    }
    if (torch != 0) {
        inv->slots[n].id = torch;
        inv->slots[n++].count = 16;
    }
    if (bricks != 0) {
        inv->slots[n].id = bricks;
        inv->slots[n++].count = 32;
    }
    if (iron_block != 0) {
        inv->slots[n].id = iron_block;
        inv->slots[n++].count = 3;
    }
    if (diamond_block != 0) {
        inv->slots[n].id = diamond_block;
        inv->slots[n++].count = 1;
    }
    inv->slots[n].id = BLK_PLANKS;
    inv->slots[n++].count = 48;
    inv->slots[n].id = BLK_LOG;
    inv->slots[n++].count = 24;
    inv->slots[n].id = ITEM_COAL;
    inv->slots[n++].count = 12;
    inv->slots[n].id = ITEM_IRON_INGOT;
    inv->slots[n++].count = 9;
    inv->slots[n].id = ITEM_DIAMOND;
    inv->slots[n++].count = 4;
    inv->slots[n].id = ITEM_APPLE;
    inv->slots[n++].count = 5;
    inv->slots[n].id = ITEM_IRON_PICKAXE;
    inv->slots[n++].count = 1;

    /* full iron armour so the player model shows the real overlay path */
    inv->slots[INV_MAIN + INV_HOTBAR + 0].id = ITEM_IRON_HELMET;
    inv->slots[INV_MAIN + INV_HOTBAR + 0].count = 1;
    inv->slots[INV_MAIN + INV_HOTBAR + 1].id = ITEM_IRON_CHESTPLATE;
    inv->slots[INV_MAIN + INV_HOTBAR + 1].count = 1;
    inv->slots[INV_MAIN + INV_HOTBAR + 2].id = ITEM_IRON_LEGGINGS;
    inv->slots[INV_MAIN + INV_HOTBAR + 2].count = 1;
    inv->slots[INV_MAIN + INV_HOTBAR + 3].id = ITEM_IRON_BOOTS;
    inv->slots[INV_MAIN + INV_HOTBAR + 3].count = 1;

    /* a filled 2x2 grid: the output preview is live */
    for (i = 0; i < INV_CRAFT; ++i) {
        inv->craft[i].id = BLK_LOG;
        inv->craft[i].count = 1;
    }
    inv->selected = 0;
    inv->loaded = true;
    inv->dirty = true;
}

#define INV_MAGIC "MCINV001"

/* While a server session owns the backpack (every join fetches window 0 from the
 * server), writing it to inventory.dat would replace the single-player bag with
 * the server's items. The shell turns persistence off for that session. */
static bool g_persist = true;

void inventory_set_persist_enabled(bool on)
{
    if (g_persist != on) {
        g_persist = on;
        mc_logf("inventory: local persistence %s", on ? "on" : "off (server session)");
    }
}

bool inventory_persist_enabled(void)
{
    return g_persist;
}

bool inventory_load(Inventory *inv)
{
    FILE *f;
    char magic[8];
    uint32_t version = 0;
    uint32_t storage = 0;
    uint32_t craft = 0;
    uint32_t selected = 0;
    ItemStack slots[INV_STORAGE];
    ItemStack craft_slots[INV_CRAFT];
    int i;

    if (inv->path[0] == 0) {
        return false;
    }
    f = fopen(inv->path, "rb");
    if (f == NULL) {
        return false;
    }
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, INV_MAGIC, 8) != 0 ||
        fread(&version, sizeof(version), 1, f) != 1 || (version != 1 && version != 2) ||
        fread(&storage, sizeof(storage), 1, f) != 1 || storage != INV_STORAGE ||
        fread(&craft, sizeof(craft), 1, f) != 1 || craft != INV_CRAFT ||
        fread(&selected, sizeof(selected), 1, f) != 1 ||
        fread(slots, sizeof(ItemStack), INV_STORAGE, f) != INV_STORAGE ||
        fread(craft_slots, sizeof(ItemStack), INV_CRAFT, f) != INV_CRAFT) {
        fclose(f);
        mc_logf("inventory: bad or truncated file %s", inv->path);
        return false;
    }
    fclose(f);
    if (selected >= INV_HOTBAR) {
        selected = 0;
    }
    for (i = 0; i < INV_STORAGE; ++i) {
        if (!valid_item_id(slots[i].id) || slots[i].count > item_max_stack(slots[i].id)) {
            mc_logf("inventory: slot %d is invalid (%u x %u)", i, (unsigned)slots[i].id,
                    (unsigned)slots[i].count);
            return false;
        }
        if (slots[i].id == 0 || slots[i].count == 0) {
            slots[i].id = 0;
            slots[i].count = 0;
        }
    }
    for (i = 0; i < INV_CRAFT; ++i) {
        if (!valid_item_id(craft_slots[i].id) ||
            craft_slots[i].count > item_max_stack(craft_slots[i].id)) {
            return false;
        }
        if (craft_slots[i].id == 0 || craft_slots[i].count == 0) {
            craft_slots[i].id = 0;
            craft_slots[i].count = 0;
        }
    }
    if (version == 1) {
        /* v1 used ids 1000..1014 for the synthetic items; the 26.3 block table
         * now occupies that range, so move them to ITEM_SYNTH_BASE. */
        int k;
        for (k = 0; k < INV_STORAGE; ++k) {
            if (slots[k].id >= 1000 && slots[k].id <= 1014) {
                slots[k].id = (uint16_t)(slots[k].id - 1000 + ITEM_SYNTH_BASE);
            }
        }
        for (k = 0; k < INV_CRAFT; ++k) {
            if (craft_slots[k].id >= 1000 && craft_slots[k].id <= 1014) {
                craft_slots[k].id = (uint16_t)(craft_slots[k].id - 1000 + ITEM_SYNTH_BASE);
            }
        }
    }
    memcpy(inv->slots, slots, sizeof(slots));
    memcpy(inv->craft, craft_slots, sizeof(craft_slots));
    inv->selected = (int)selected;
    inv->cursor.id = 0;
    inv->cursor.count = 0;
    inv->loaded = true;
    inv->dirty = false;
    mc_logf("inventory: loaded %s (main %d/%d, hotbar %d/%d)", inv->path,
            INV_MAIN - inventory_empty_slots(inv, INV_ZONE_MAIN), INV_MAIN,
            INV_HOTBAR - inventory_empty_slots(inv, INV_ZONE_HOTBAR), INV_HOTBAR);
    return true;
}

bool inventory_save(Inventory *inv)
{
    FILE *f;
    char tmp[640];
    uint32_t version = 2;
    uint32_t storage = INV_STORAGE;
    uint32_t craft = INV_CRAFT;
    uint32_t selected;
    int ok;

    if (inv == NULL || inv->path[0] == 0) {
        return false;
    }
    if (!g_persist) {
        /* Server session: the bag on screen came from window 0, not from disk. */
        inv->dirty = false;
        mc_logf("inventory: server session, not writing %s", inv->path);
        return true;
    }
    _snprintf(tmp, sizeof(tmp), "%s.tmp", inv->path);
    tmp[sizeof(tmp) - 1] = 0;
    f = fopen(tmp, "wb");
    if (f == NULL) {
        mc_logf("inventory: cannot write %s", tmp);
        return false;
    }
    selected = (uint32_t)inv->selected;
    ok = fwrite(INV_MAGIC, 1, 8, f) == 8 &&
         fwrite(&version, sizeof(version), 1, f) == 1 &&
         fwrite(&storage, sizeof(storage), 1, f) == 1 &&
         fwrite(&craft, sizeof(craft), 1, f) == 1 &&
         fwrite(&selected, sizeof(selected), 1, f) == 1 &&
         fwrite(inv->slots, sizeof(ItemStack), INV_STORAGE, f) == INV_STORAGE &&
         fwrite(inv->craft, sizeof(ItemStack), INV_CRAFT, f) == INV_CRAFT;
    if (fclose(f) != 0) {
        ok = false;
    }
    if (!ok) {
        mc_logf("inventory: write failed %s", tmp);
        remove(tmp);
        return false;
    }
    remove(inv->path);
    if (rename(tmp, inv->path) != 0) {
        mc_logf("inventory: rename %s -> %s failed", tmp, inv->path);
        remove(tmp);
        return false;
    }
    inv->dirty = false;
    return true;
}

void inventory_init(Inventory *inv, const char *path)
{
    memset(inv, 0, sizeof(*inv));
    inv->creative = true; /* standalone tests and the sandbox start creative */
    if (path != NULL) {
        copy_str(inv->path, sizeof(inv->path), path);
    }
    if (!inventory_load(inv)) {
        inventory_reset(inv);
        inventory_seed_start_kit(inv);
        mc_logf("inventory: new profile at %s", inv->path);
    }
}

void inventory_free(Inventory *inv)
{
    if (inv != NULL && inv->dirty) {
        inventory_save(inv);
    }
}

/* ---------------------------------------------------------------- self-test */

static bool st_check(const char *what, bool ok)
{
    mc_logf("invtest: %-34s %s", what, ok ? "ok" : "FAIL");
    return ok;
}

bool inventory_selftest(const char *path)
{
    Inventory inv;
    Inventory again;
    bool ok = true;
    char msg[160];
    unsigned short out = 0;
    int out_count = 0;
    int times = 0;
    int i;
    char name[64];
    const Recipe *r;

    remove(path);
    inventory_init(&inv, path);
    inventory_reset(&inv);
    memset(inv.slots, 0, sizeof(inv.slots));
    memset(inv.craft, 0, sizeof(inv.craft));

    inventory_add(&inv, BLK_LOG, 5);
    ok &= st_check("added 5 logs", inventory_count(&inv, BLK_LOG) == 5);

    r = inventory_recipe(0); /* 4 logs -> workbench */
    inventory_fill_recipe(&inv, r, msg, sizeof(msg));
    ok &= st_check("filled the 4-log recipe", inv.craft[0].id != 0 && inv.craft[3].id != 0);
    ok &= st_check("recipe matches", inventory_recipe_match(&inv, &out, &out_count, name,
                                                             sizeof(name), &times) &&
                                            out == inventory_find_block("crafting_table") && times == 1);
    inventory_craft(&inv, 1, msg, sizeof(msg));
    ok &= st_check("crafted a workbench",
                   inventory_count(&inv, inventory_find_block("crafting_table")) == 1);
    ok &= st_check("consumed four logs", inventory_count(&inv, BLK_LOG) == 1);

    /* one log -> four planks */
    memset(inv.craft, 0, sizeof(inv.craft));
    inv.craft[0].id = BLK_LOG;
    inv.craft[0].count = 1;
    inventory_craft(&inv, 1, msg, sizeof(msg));
    ok &= st_check("one log -> four planks", inventory_count(&inv, BLK_PLANKS) == 4);

    /* A full 64-count stack in every craft slot must still match: the match
     * times are capped by the smallest stack, not by a sentinel value. */
    memset(inv.craft, 0, sizeof(inv.craft));
    for (i = 0; i < INV_CRAFT; ++i) {
        inv.craft[i].id = BLK_LOG;
        inv.craft[i].count = 64;
    }
    ok &= st_check("64-count stacks still match",
                   inventory_recipe_match(&inv, &out, &out_count, name, sizeof(name), &times) &&
                       times == 64);
    memset(inv.craft, 0, sizeof(inv.craft));

    ok &= st_check("saved", inventory_save(&inv));
    inventory_init(&again, path);
    ok &= st_check("reloaded", again.loaded);
    ok &= st_check("persisted workbench", inventory_count(&again,
                                                          inventory_find_block("crafting_table")) == 1);
    ok &= st_check("persisted planks", inventory_count(&again, BLK_PLANKS) == 4);
    remove(path);
    mc_logf("invtest: %s", ok ? "PASS" : "FAIL");
    return ok;
}
