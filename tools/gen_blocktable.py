"""Generate src/blocktable.h/.c - every vanilla block, with real textures.

Input:  tools/blocks_1_21_8.json (state ids) and assets/textures/block/*.png
        (all 1300 vanilla textures extracted from the client jar).
Output: a texture list, one "kind" per distinct (top, side, bottom) triple, and a
        state-id -> kind table. Kinds 1..15 are pinned to the blocks the local
        world generator and the hotbar use, so BLK_* keeps its meaning; the rest
        follow in registry order.
"""
import io
import json
import os
import struct
import zlib

TEXDIR = 'assets/textures/block'
have = {f[:-4] for f in os.listdir(TEXDIR) if f.endswith('.png')}

# the 15 blocks the generator/hotbar reference, in the order of the old BLK_* enum
PINNED = [
    ('grass', 'grass_block'),
    ('dirt', 'dirt'),
    ('stone', 'stone'),
    ('cobble', 'cobblestone'),
    ('sand', 'sand'),
    ('log', 'oak_log'),
    ('leaves', 'oak_leaves'),
    ('planks', 'oak_planks'),
    ('water', 'water'),
    ('bedrock', 'bedrock'),
    ('coal', 'coal_ore'),
    ('iron', 'iron_ore'),
    ('gravel', 'gravel'),
    ('snow', 'snow_block'),
    ('sandstone', 'sandstone'),
]

WOODS = ['oak', 'spruce', 'birch', 'jungle', 'acacia', 'dark_oak', 'cherry',
         'pale_oak', 'mangrove', 'bamboo', 'crimson', 'warped']

SHAPES = ('_stairs', '_slab', '_wall', '_fence_gate', '_fence', '_door', '_trapdoor',
          '_pressure_plate', '_button', '_sign', '_hanging_sign')


def first(*cands):
    for c in cands:
        if c and c in have:
            return c
    return None


def triple(name, depth=0):
    if depth > 6:
        return None
    if name in ('air', 'cave_air', 'void_air'):
        return ('air', 'air', 'air')
    if name in ('water', 'bubble_column', 'flowing_water'):
        return ('water_still', 'water_still', 'water_still')
    if name in ('lava', 'flowing_lava'):
        return ('lava_still', 'lava_still', 'lava_still')
    if name in have:
        return (name, name, name)
    # grass-like blocks with a distinct top and side
    for base in (name, name.replace('_block', '')):
        top = first(base + '_top')
        side = first(base + '_side')
        if top and side:
            bot = first(base + '_bottom', 'dirt', 'stone', 'sand', name)
            return (top, side, bot or top)
    # logs, stripped logs, wood, stems, hyphae
    for wood in WOODS:
        if name.startswith(wood) or name.startswith('stripped_' + wood):
            base = name[:-5] if name.endswith('_wood') else name
            side = first(name, base + '_log', base + '_stem', base + '_wood')
            top = first(name + '_top', base + '_log_top', base + '_stem_top')
            if side:
                return (top or side, side, top or side)
    # cut / polished / chiseled / cracked / mossy variants of another block
    for cut in ('cut_', 'chiseled_', 'polished_', 'smooth_', 'cracked_', 'mossy_',
                'chipped_', 'infested_', 'waxed_', 'exposed_', 'weathered_', 'oxidized_'):
        if name.startswith(cut):
            t = triple(name[len(cut):], depth + 1)
            if t and None not in t:
                return t
    for cut in ('_coral_block', '_coral', '_coral_plant', '_coral_fan', '_coral_wall_fan'):
        if name.endswith(cut):
            t = triple(name[: -len(cut)] + '_coral_block', depth + 1)
            if t and None not in t:
                return t
    if name.endswith('_wall_fan'):
        t = triple(name[:-5], depth + 1)
        if t and None not in t:
            return t
    # derived shapes fall back to their base material
    for suf in SHAPES:
        if name.endswith(suf):
            t = triple(name[: -len(suf)], depth + 1)
            if t and None not in t:
                return t
    # *everything* else: drop one qualifier and retry, then give up
    if '_' in name:
        t = triple(name.rsplit('_', 1)[0], depth + 1)
        if t and None not in t:
            return t
    return None


def load_png_rgba(path):
    """Minimal PNG reader (8-bit, non-interlaced) - enough for average colours."""
    d = io.open(path, 'rb').read()
    if d[:8] != b'\x89PNG\r\n\x1a\n':
        return None
    p = 8
    w = h = None
    bitdepth = colortype = None
    idat = b''
    palette = None
    trns = None
    while p < len(d):
        ln = struct.unpack('>I', d[p:p + 4])[0]
        typ = d[p + 4:p + 8]
        data = d[p + 8:p + 8 + ln]
        if typ == b'IHDR':
            w, h, bitdepth, colortype = struct.unpack('>IIBB', data[:10])
            if data[12] != 0:
                return None
        elif typ == b'PLTE':
            palette = data
        elif typ == b'tRNS':
            trns = data
        elif typ == b'IDAT':
            idat += data
        elif typ == b'IEND':
            break
        p += 12 + ln
    if w is None or bitdepth not in (4, 8):
        return None
    try:
        raw = zlib.decompress(idat)
    except Exception:  # noqa: BLE001
        return None
    bpp = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(colortype)
    if bpp is None:
        return None
    if bitdepth == 4:
        if colortype != 3:
            return None
        stride = (w + 1) // 2
        rows = [raw[i * (1 + stride) + 1:i * (1 + stride) + 1 + stride] for i in range(h)]
        # undo the per-row filters on nibble-packed palette indices
        out4 = []
        prev = bytearray(stride)
        for y, row in enumerate(rows):
            ft = raw[y * (1 + stride)]
            line = bytearray(row)
            if ft == 1:
                for i in range(1, stride):
                    line[i] = (line[i] + line[i - 1]) & 0xFF
            elif ft == 2:
                for i in range(stride):
                    line[i] = (line[i] + prev[i]) & 0xFF
            out4.append(bytes(line))
            prev = line
        r = g = b = n = 0
        for y in range(h):
            for x in range(w):
                byte = out4[y][x // 2]
                idx = (byte >> 4) if (x % 2 == 0) else (byte & 0x0F)
                if palette is None or idx * 3 + 2 >= len(palette):
                    continue
                if trns is not None and idx < len(trns) and trns[idx] == 0:
                    continue
                r += palette[idx * 3]
                g += palette[idx * 3 + 1]
                b += palette[idx * 3 + 2]
                n += 1
        if n == 0:
            return None
        return '#%02x%02x%02x' % (r // n, g // n, b // n)
    stride = w * bpp
    out = bytearray(stride * h)
    prev = bytearray(stride)
    q = 0
    for y in range(h):
        ft = raw[q]
        q += 1
        line = bytearray(raw[q:q + stride])
        q += stride
        if ft == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 0xFF
        elif ft == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif ft == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif ft == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        out[y * stride:(y + 1) * stride] = line
        prev = line
    # average colour
    r = g = b = n = 0
    for y in range(h):
        for x in range(w):
            o = y * stride + x * bpp
            if colortype == 3:
                idx = out[o]
                if palette is None or idx * 3 + 2 >= len(palette):
                    continue
                rr, gg, bb = palette[idx * 3], palette[idx * 3 + 1], palette[idx * 3 + 2]
                if trns is not None and idx < len(trns) and trns[idx] == 0:
                    continue
            elif colortype == 6:
                rr, gg, bb, aa = out[o], out[o + 1], out[o + 2], out[o + 3]
                if aa < 8:
                    continue
            elif colortype == 2:
                rr, gg, bb = out[o], out[o + 1], out[o + 2]
            elif colortype == 0:
                rr = gg = bb = out[o]
            else:
                continue
            r += rr
            g += gg
            b += bb
            n += 1
    if n == 0:
        return None
    return '#%02x%02x%02x' % (r // n, g // n, b // n)


blocks = json.load(io.open('tools/blocks_1_21_8.json', encoding='utf-8'))
by_name = {b['name']: b for b in blocks}

resolved = {}
unresolved = []
for b in blocks:
    t = triple(b['name'])
    if t is None or None in t:
        unresolved.append(b['name'])
        resolved[b['name']] = ('stone', 'stone', 'stone')
    else:
        resolved[b['name']] = t
print('blocks:', len(blocks), 'unresolved:', len(unresolved))
print('unresolved sample:', unresolved[:10])

# kind 0 is air; then the pinned 15; then everything else
kinds = [('air', 'air', 'air', '空气')]
kind_of_triple = {kinds[0][:3]: 0}
for label, bname in PINNED:
    t = resolved.get(bname, ('stone', 'stone', 'stone'))
    if t not in kind_of_triple:
        kind_of_triple[t] = len(kinds)
        kinds.append((t[0], t[1], t[2], bname))
    else:
        # pinned block shares a texture with an earlier kind: reuse it
        pass
for b in blocks:
    t = resolved[b['name']]
    if t not in kind_of_triple:
        kind_of_triple[t] = len(kinds)
        kinds.append((t[0], t[1], t[2], b['name']))

print('kinds:', len(kinds))

# texture list: one entry per distinct file name
tex_names = []
tex_index = {}
for k in kinds:
    for f in (k[0], k[1], k[2]):
        if f not in tex_index:
            tex_index[f] = len(tex_names)
            tex_names.append(f)
print('texture layers:', len(tex_names))

CN_NAMES = {
    'grass_block': '草方块', 'dirt': '泥土', 'coarse_dirt': '砂土', 'podzol': '灰化土',
    'stone': '石头', 'cobblestone': '圆石', 'granite': '花岗岩', 'diorite': '闪长岩',
    'andesite': '安山岩', 'deepslate': '深板岩', 'tuff': '凝灰岩', 'calcite': '方解石',
    'bedrock': '基岩', 'sand': '沙子', 'red_sand': '红沙', 'sandstone': '砂岩',
    'gravel': '砂砾', 'clay': '黏土', 'water': '水', 'lava': '岩浆', 'ice': '冰',
    'snow_block': '雪块', 'snow': '雪', 'coal_ore': '煤矿石', 'iron_ore': '铁矿石',
    'copper_ore': '铜矿石', 'gold_ore': '金矿石', 'redstone_ore': '红石矿石',
    'diamond_ore': '钻石矿石', 'lapis_ore': '青金石矿石', 'emerald_ore': '绿宝石矿石',
    'oak_log': '橡木原木', 'spruce_log': '云杉原木', 'birch_log': '白桦原木',
    'jungle_log': '丛林原木', 'acacia_log': '金合欢原木', 'dark_oak_log': '深色橡木原木',
    'cherry_log': '樱花原木', 'mangrove_log': '红树原木', 'oak_planks': '橡木木板',
    'spruce_planks': '云杉木板', 'birch_planks': '白桦木板', 'jungle_planks': '丛林木板',
    'acacia_planks': '金合欢木板', 'dark_oak_planks': '深色橡木木板',
    'cherry_planks': '樱花木板', 'oak_leaves': '橡木树叶', 'spruce_leaves': '云杉树叶',
    'birch_leaves': '白桦树叶', 'jungle_leaves': '丛林树叶', 'acacia_leaves': '金合欢树叶',
    'dark_oak_leaves': '深色橡木树叶', 'cherry_leaves': '樱花树叶',
    'glass': '玻璃', 'obsidian': '黑曜石', 'netherrack': '下界岩', 'soul_sand': '灵魂沙',
    'glowstone': '荧石', 'kelp': '海带', 'seagrass': '海草', 'tall_seagrass': '高海草',
    'short_grass': '矮草', 'tall_grass': '高草', 'fern': '蕨', 'dandelion': '蒲公英',
    'poppy': '虞美人', 'torch': '火把', 'crafting_table': '工作台', 'furnace': '熔炉',
    'chest': '箱子', 'bamboo_block': '竹块', 'mud': '泥', 'moss_block': '苔藓块',
    'stone_bricks': '石砖', 'bricks': '红砖块', 'terracotta': '陶瓦',
}

TINT = {
    # vanilla stores these textures in greyscale and tints them at runtime; we
    # bake the tint in when the texture is loaded
    'grass_block_top': '#91bd59',
    'water_still': '#3f76e4',
    'water_flow': '#3f76e4',
    'short_grass': '#7cbd54',
    'tall_grass': '#7cbd54',
    'fern': '#7cbd54',
    'large_fern': '#7cbd54',
    'vine': '#48b518',
    'lily_pad': '#208030',
    'sugar_cane': '#8fbf6a',
    'oak_leaves': '#48b518',
    'spruce_leaves': '#619961',
    'birch_leaves': '#80a755',
    'jungle_leaves': '#48b518',
    'acacia_leaves': '#677535',
    'dark_oak_leaves': '#586a32',
    'cherry_leaves': '#e8a0c8',
    'azalea_leaves': '#4a7a2b',
    'flowering_azalea_leaves': '#6b8f3f',
}
TINT_ONLY_LEAVES = ('_leaves',)

# average colours for the HUD swatches
colors = []
for f in tex_names:
    c = None
    if f != 'air':
        c = load_png_rgba(os.path.join(TEXDIR, f + '.png'))
    colors.append(c or '#8f8f8f')

# state -> kind
mc = json.load(io.open('tools/blocks_1_21_8.json', encoding='utf-8'))
state_limit = max(b['maxStateId'] for b in mc) + 1
state_kind = [0] * state_limit
for b in mc:
    k = kind_of_triple[resolved[b['name']]]
    for s in range(b['minStateId'], min(b['maxStateId'] + 1, state_limit)):
        state_kind[s] = k

# flags per kind: bit0 solid, bit1 opaque, bit2 water, bit3 tinted
FLAG_SOLID, FLAG_OPAQUE, FLAG_WATER, FLAG_TINT = 1, 2, 4, 8
FLAG_PLANT, FLAG_NOCULL = 16, 32

# blocks drawn as a cross with no collision box
PLANT_NAMES = (
    '_sapling', 'short_grass', 'tall_grass', 'fern', 'large_fern', 'dandelion',
    'poppy', 'blue_orchid', 'allium', 'azure_bluet', 'oxeye_daisy', 'cornflower',
    'lily_of_the_valley', 'wither_rose', 'tulip', 'sunflower', 'lilac', 'rose_bush',
    'peony', 'brown_mushroom', 'red_mushroom', 'wheat', 'carrots', 'potatoes',
    'beetroots', 'sugar_cane', 'kelp', 'seagrass', 'sweet_berry_bush',
    'nether_sprouts', 'crimson_roots', 'warped_roots', 'dead_bush', 'torchflower',
    'pitcher_plant', 'pink_petals', 'spore_blossom', 'cave_vines', 'glow_lichen',
    'lily_pad', 'torch', 'vine', 'hanging_roots', 'azalea', 'mangrove_propagule',
    'cocoa', 'bamboo',
)
flags = []
for i, k in enumerate(kinds):
    name = k[3]
    if i == 0:
        flags.append(0)
        continue
    f = FLAG_SOLID | FLAG_OPAQUE
    if k[1] in ('water_still', 'lava_still'):
        f = FLAG_WATER
    if k[1] in TINT or k[1].endswith(TINT_ONLY_LEAVES):
        f |= FLAG_TINT
    if any(p in name for p in PLANT_NAMES):
        f = FLAG_PLANT | FLAG_TINT if (f & FLAG_TINT) else FLAG_PLANT
    if name.endswith('_leaves'):
        f |= FLAG_NOCULL
        f &= ~FLAG_OPAQUE
    flags.append(f)

hdr = io.StringIO()
hdr.write('/* Generated by tools/gen_blocktable.py - do not edit.\n')
hdr.write(' * %d block kinds covering all %d vanilla blocks, textures from the\n' % (len(kinds), len(mc)))
hdr.write(' * installed client jar (assets/textures/block). */\n')
hdr.write('#ifndef MC_BLOCKTABLE_H\n#define MC_BLOCKTABLE_H\n\n')
hdr.write('#include <stdbool.h>\n\n#include "texture.h"\n\n')
hdr.write('#define MC_TEX_COUNT %d\n' % len(tex_names))
hdr.write('#define MC_KIND_COUNT %d\n' % len(kinds))
hdr.write('#define MC_STATE_COUNT %d\n\n' % state_limit)
hdr.write('enum { MC_F_SOLID = 1, MC_F_OPAQUE = 2, MC_F_WATER = 4, MC_F_TINT = 8, MC_F_PLANT = 16, MC_F_NOCULL = 32 };\n\n')
hdr.write('/* texture layer index for "file.png", or -1 */\n')
hdr.write('int mc_tex_layer(const char *file_with_png);\n\n')
hdr.write('extern const TexLayer MC_TEX_LAYERS[MC_TEX_COUNT];\n\n')
hdr.write('typedef struct {\n    unsigned short top, side, bottom;\n    unsigned char flags;\n    const char *name;\n    unsigned int color;\n} McKindDef;\n\n')
hdr.write('extern const McKindDef MC_KINDS[MC_KIND_COUNT];\n')
hdr.write('extern const unsigned short MC_KIND_OF_STATE[MC_STATE_COUNT];\n\n')
hdr.write('/* stable ids for the blocks the local generator and the hotbar use */\n')
for i, (label, bname) in enumerate(PINNED):
    t = resolved.get(bname, ('stone', 'stone', 'stone'))
    kid = kind_of_triple[t]
    hdr.write('#define BLK_%-12s %d\n' % (label.upper(), kid))
hdr.write('#define BLK_AIR 0\n')
hdr.write('#define BLK_COUNT MC_KIND_COUNT\n\n')
hdr.write('static inline bool blk_solid(unsigned short kind) { return kind != 0 && (MC_KINDS[kind].flags & MC_F_SOLID) != 0; }\n')
hdr.write('static inline bool blk_opaque(unsigned short kind) { return kind != 0 && (MC_KINDS[kind].flags & MC_F_OPAQUE) != 0; }\n')
hdr.write('static inline bool blk_water(unsigned short kind) { return kind != 0 && (MC_KINDS[kind].flags & MC_F_WATER) != 0; }\n')
hdr.write('static inline bool blk_tinted(unsigned short kind) { return kind != 0 && (MC_KINDS[kind].flags & MC_F_TINT) != 0; }\n\n')
hdr.write('static inline bool blk_plant(unsigned short kind) { return kind != 0 && (MC_KINDS[kind].flags & MC_F_PLANT) != 0; }\n')
hdr.write('static inline bool blk_nocull(unsigned short kind) { return kind != 0 && (MC_KINDS[kind].flags & MC_F_NOCULL) != 0; }\n\n')
hdr.write('#endif /* MC_BLOCKTABLE_H */\n')
io.open('src/blocktable.h', 'w', encoding='utf-8', newline='\n').write(hdr.getvalue())

src = io.StringIO()
src.write('/* Generated by tools/gen_blocktable.py - do not edit. */\n')
src.write('#include "blocktable.h"\n\n#include <string.h>\n\n')
src.write('const TexLayer MC_TEX_LAYERS[MC_TEX_COUNT] = {\n')
for f in tex_names:
    tint = TINT.get(f)
    if tint is None and f.endswith(TINT_ONLY_LEAVES):
        tint = '#48b518'
    nearest = 'false' if f in ('water_still', 'lava_still') else 'true'
    src.write('    {"%s.png", %s, %s},\n' % (f, ('"%s"' % tint) if tint else 'NULL', nearest))
src.write('};\n\n')
src.write('const McKindDef MC_KINDS[MC_KIND_COUNT] = {\n')
for i, k in enumerate(kinds):
    ci = int(colors[tex_index[k[1]]][1:], 16)
    display = CN_NAMES.get(k[3], k[3])
    src.write('    {%d, %d, %d, %d, "%s", 0x%06x},\n' % (
        tex_index[k[0]], tex_index[k[1]], tex_index[k[2]], flags[i], display, ci))
src.write('};\n\n')
src.write('const unsigned short MC_KIND_OF_STATE[MC_STATE_COUNT] = {\n')
for i in range(0, state_limit, 16):
    src.write('    ' + ', '.join(str(v) for v in state_kind[i:i + 16]) + ',\n')
src.write('};\n\n')
src.write('int mc_tex_layer(const char *file_with_png)\n{\n')
src.write('    static const char *const NAMES[MC_TEX_COUNT] = {\n')
for f in tex_names:
    src.write('        "%s.png",\n' % f)
src.write('    };\n')
src.write('    int i;\n')
src.write('    for (i = 0; i < MC_TEX_COUNT; ++i) {\n')
src.write('        if (strcmp(NAMES[i], file_with_png) == 0) {\n')
src.write('            return i;\n')
src.write('        }\n')
src.write('    }\n')
src.write('    return -1;\n')
src.write('}\n')
io.open('src/blocktable.c', 'w', encoding='utf-8', newline='\n').write(src.getvalue())
print('wrote src/blocktable.h and src/blocktable.c')
