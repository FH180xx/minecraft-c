/*
 * inventory.h - the player's real, persistent inventory and the 2x2 crafting
 * rules that go with it.
 *
 * The web reference for this screen is a browser app; here the same data model
 * lives in plain C. Block items keep the generated block-table ids, synthetic
 * items (sticks, ingots, armour, tools) start at ITEM_SYNTH_BASE so the two
 * ranges can never collide. Every mutation is saved to a small binary file next
 * to the executable, so closing the game and starting it again keeps the
 * backpack exactly as it was.
 */
#ifndef MC_INVENTORY_H
#define MC_INVENTORY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define INV_MAIN 27
#define INV_HOTBAR 9
#define INV_ARMOR 4
#define INV_CRAFT 4
#define INV_STORAGE (INV_MAIN + INV_HOTBAR + INV_ARMOR)
#define INV_ALL (INV_STORAGE + INV_CRAFT + 1)

/* Item ids above the block table. */
enum {
    ITEM_NONE = 0,
    ITEM_STICK = 4096,
    ITEM_COAL,
    ITEM_IRON_INGOT,
    ITEM_GOLD_INGOT,
    ITEM_DIAMOND,
    ITEM_IRON_HELMET,
    ITEM_IRON_CHESTPLATE,
    ITEM_IRON_LEGGINGS,
    ITEM_IRON_BOOTS,
    ITEM_APPLE,
    ITEM_BREAD,
    ITEM_IRON_SWORD,
    ITEM_IRON_PICKAXE,
    ITEM_IRON_AXE,
    ITEM_IRON_SHOVEL,
    ITEM_SYNTH_END
};

#define ITEM_SYNTH_BASE ITEM_STICK

typedef enum {
    ITEMK_BLOCK = 0,
    ITEMK_MATERIAL,
    ITEMK_TOOL,
    ITEMK_ARMOR,
    ITEMK_FOOD,
    ITEMK_UTILITY
} ItemKind;

typedef enum {
    ITEMCAT_ALL = 0,
    ITEMCAT_BUILD,
    ITEMCAT_NATURE,
    ITEMCAT_FUNCTION,
    ITEMCAT_DECOR,
    ITEMCAT_MISC,
    ITEMCAT_COUNT
} ItemCategory;

/* Procedural icon family used by the screen (blocks use their texture). */
typedef enum {
    INV_ICON_BLOCK = 0,
    INV_ICON_STICK,
    INV_ICON_INGOT,
    INV_ICON_GEM,
    INV_ICON_COAL,
    INV_ICON_HELMET,
    INV_ICON_CHESTPLATE,
    INV_ICON_LEGGINGS,
    INV_ICON_BOOTS,
    INV_ICON_APPLE,
    INV_ICON_BREAD,
    INV_ICON_SWORD,
    INV_ICON_PICKAXE,
    INV_ICON_AXE,
    INV_ICON_SHOVEL
} InvIcon;

typedef struct {
    uint16_t id;
    uint8_t count;
} ItemStack;

typedef struct {
    unsigned short id;
    const char *name;
    const char *desc;
    unsigned int color;
    unsigned short max_stack;
    unsigned char kind;
    unsigned char armor_slot; /* 0 none, 1 helmet, 2 chest, 3 legs, 4 boots */
    unsigned char armor_points;
    unsigned char category;
    unsigned short block; /* block-table id when this is a placeable block */
    unsigned short tex;   /* texture-array layer for the icon, 0 for synthetic */
    unsigned char icon;   /* INV_ICON_* */
} ItemInfo;

/* Zones addressable from the screen. */
enum {
    INV_ZONE_MAIN = 0,
    INV_ZONE_HOTBAR,
    INV_ZONE_ARMOR,
    INV_ZONE_CRAFT,
    INV_ZONE_CURSOR,
    INV_ZONE_OUTPUT,
    INV_ZONE_CATALOG
};

typedef struct {
    ItemStack slots[INV_STORAGE]; /* main 0..26, hotbar 27..35, armour 36..39 */
    ItemStack craft[INV_CRAFT];
    ItemStack cursor; /* held by the mouse, never written to disk */
    int selected;     /* hotbar 0..8 */
    bool creative;    /* creative: the catalogue can hand out items */
    char path[512];
    bool loaded;
    bool dirty;
} Inventory;

/* Recipe tags let a slot accept any wood type without enumerating 11 ids. */
enum { INV_TAG_NONE = 0, INV_TAG_LOG = 1, INV_TAG_PLANKS = 2 };

typedef struct {
    const char *name;
    const char *hint;
    unsigned short out;
    unsigned char out_count;
    unsigned short in[4];  /* exact id, or 0 when the slot must be empty */
    unsigned char tag[4];  /* INV_TAG_* when the slot accepts a family */
    bool dynamic_planks;   /* output depends on the log that was used */
} Recipe;

/* ------------------------------------------------------------------- lifecycle */

void inventory_init(Inventory *inv, const char *path);
void inventory_reset(Inventory *inv);
void inventory_seed_start_kit(Inventory *inv);
/* Screenshot/demo helper: a rich but entirely optional profile (never used for
 * a normal launch). */
void inventory_seed_demo(Inventory *inv);
bool inventory_load(Inventory *inv);
bool inventory_save(Inventory *inv);
/* Turns the inventory.dat writes off/on. The shell disables them while the
 * backpack is owned by a server session (window 0 is the only source then). */
void inventory_set_persist_enabled(bool on);
bool inventory_persist_enabled(void);
void inventory_free(Inventory *inv);

/* ---------------------------------------------------------------- item info */

ItemInfo item_info(unsigned short id);
const char *item_name(unsigned short id);
/* Jar item id (e.g. "iron_sword") used to look up the real item texture. */
const char *item_texture_name(unsigned short id);
unsigned int item_color(unsigned short id);
unsigned short item_max_stack(unsigned short id);
bool item_is_block(unsigned short id);
int item_armor_slot(unsigned short id);
int item_armor_points(unsigned short id);
int item_total_armor(const Inventory *inv);
bool item_matches_tag(unsigned short id, unsigned char tag);
unsigned short inventory_find_block(const char *name);
/* Server registry name ("minecraft:iron_sword") -> local item id, or 0. */
unsigned short inventory_find_item(const char *name);
const char *item_category_name(int category);

/* ---------------------------------------------------------------- inventory */

ItemStack *inv_slot(Inventory *inv, int zone, int index);
const ItemStack *inv_slot_const(const Inventory *inv, int zone, int index);
int inventory_add(Inventory *inv, unsigned short id, int count);
int inventory_add_hotbar(Inventory *inv, unsigned short id, int count);
int inventory_count(const Inventory *inv, unsigned short id);
int inventory_remove(Inventory *inv, unsigned short id, int count);
bool inventory_has_space(const Inventory *inv, unsigned short id, int count);
void inventory_sort(Inventory *inv);
void inventory_quick_move(Inventory *inv, int zone, int index);
void inventory_return_cursor(Inventory *inv);
int inventory_empty_slots(const Inventory *inv, int zone);
unsigned short inventory_drop_for(unsigned short block);

/* ----------------------------------------------------------------- recipes */

int inventory_recipe_count(void);
const Recipe *inventory_recipe(int index);
/* True when the four craft slots match a recipe. times = how many crafts the
 * current ingredient counts allow. */
bool inventory_recipe_match(const Inventory *inv, unsigned short *out, int *out_count,
                            char *name, size_t name_cap, int *times);
/* Moves one of each required ingredient from main/hotbar into the craft grid.
 * Returns how many slots were filled; writes a short human message. */
int inventory_fill_recipe(Inventory *inv, const Recipe *r, char *msg, size_t msg_cap);
/* Consumes one ingredient per non-empty slot and adds the output. Returns the
 * number of crafts performed (0 when the grid no longer matches). */
int inventory_craft(Inventory *inv, int times, char *msg, size_t msg_cap);

/* Headless self-test used by --inv-test. Returns true on success. */
bool inventory_selftest(const char *path);

#endif /* MC_INVENTORY_H */
