"""Generate src/blocktable.h/.c from Minecraft 26.3 data.

Inputs (all derived from the player's own installation):
  tools/blocks_26.3.txt          stateId|minecraft:block_id   (BlockDump)
  tools/blocks_26.3_hardness.txt minecraft:block_id|destroyTime|requiresCorrectTool
  build/MC-26.2-Assets/*.jar     the client jar, for block textures and average colours

Output: one "kind" per vanilla block (so the name, hardness and texture stay
exact), pinned ids 1..15 for the local generator/hotbar, a state table that
covers every 26.3 block state, and the texture layer list (including the ten
destroy_stage_N crack textures).

The 26.3 id table is authoritative: every state is looked up by its block name,
so a newly added 26.3 block can never silently become stone (it gets its own
kind; only a missing *texture* falls back, and that is reported).
"""
import io
import json
import os
import struct
import zipfile
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
JAR = os.path.join(ROOT, 'build', 'MC-26.2-Assets')
STATES = os.path.join(ROOT, 'tools', 'blocks_26.3.txt')
HARDNESS = os.path.join(ROOT, 'tools', 'blocks_26.3_hardness.txt')

# ------------------------------------------------------------------ textures --

def find_jar():
    for name in sorted(os.listdir(JAR)):
        if name.endswith('.jar'):
            return os.path.join(JAR, name)
    raise SystemExit('no client jar under ' + JAR)


JAR_PATH = find_jar()
ZIP = zipfile.ZipFile(JAR_PATH)
TEX = {}
for info in ZIP.infolist():
    p = info.filename
    if p.startswith('assets/minecraft/textures/block/') and p.endswith('.png'):
        TEX[os.path.basename(p)[:-4]] = info
HAVE = set(TEX)
print('jar:', os.path.basename(JAR_PATH), 'block textures:', len(HAVE))


def tex_bytes(name):
    return ZIP.read(TEX[name])


def avg_color(name):
    try:
        return _avg_color(name)
    except Exception:
        return '#8f8f8f'


def _avg_color(name):
    data = tex_bytes(name)
    d = data
    if d[:8] != b'\x89PNG\r\n\x1a\n':
        return '#8f8f8f'
    p = 8
    w = h = None
    bitdepth = colortype = None
    idat = b''
    palette = trns = None
    while p < len(d):
        ln = struct.unpack('>I', d[p:p + 4])[0]
        typ = d[p + 4:p + 8]
        chunk = d[p + 8:p + 8 + ln]
        if typ == b'IHDR':
            w, h, bitdepth, colortype = struct.unpack('>IIBB', chunk[:10])
        elif typ == b'PLTE':
            palette = chunk
        elif typ == b'tRNS':
            trns = chunk
        elif typ == b'IDAT':
            idat += chunk
        elif typ == b'IEND':
            break
        p += 12 + ln
    try:
        raw = zlib.decompress(idat)
    except Exception:
        return '#8f8f8f'
    bpp = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(colortype)
    if not w or not h or bpp is None:
        return '#8f8f8f'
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
    r = g = b = n = 0
    for y in range(0, h, max(1, h // 16)):
        for x in range(0, w, max(1, w // 16)):
            i = y * stride + x * bpp
            if colortype == 6:
                if out[i + 3] < 32:
                    continue
                r += out[i]
                g += out[i + 1]
                b += out[i + 2]
            elif colortype == 2:
                r += out[i]
                g += out[i + 1]
                b += out[i + 2]
            elif colortype == 3 and palette is not None:
                idx = out[i]
                if trns is not None and idx < len(trns) and trns[idx] == 0:
                    continue
                r += palette[idx * 3]
                g += palette[idx * 3 + 1]
                b += palette[idx * 3 + 2]
            else:
                v = out[i]
                r += v
                g += v
                b += v
            n += 1
    if n == 0:
        return '#8f8f8f'
    return '#%02x%02x%02x' % (r // n, g // n, b // n)


def first(*cands):
    for c in cands:
        if c and c in HAVE:
            return c
    return None


WOODS = ['oak', 'spruce', 'birch', 'jungle', 'acacia', 'dark_oak', 'cherry',
         'pale_oak', 'mangrove', 'bamboo', 'crimson', 'warped', 'poplar',
         'sulfur', 'cinnabar', 'copper']

SHAPES = ('_stairs', '_slab', '_wall', '_fence_gate', '_fence', '_door', '_trapdoor',
          '_pressure_plate', '_button', '_sign', '_hanging_sign', '_shelf', '_carpet',
          '_pane', '_fence_gate')


def triple(name, depth=0):
    if depth > 8:
        return None
    if name in ('air', 'cave_air', 'void_air'):
        return ('air', 'air', 'air')
    if name.endswith('_bed'):
        b = name[:-4] + '_wool'
        return (b, b, b) if b in HAVE else ('white_wool', 'white_wool', 'white_wool')
    if name.endswith('_carpet'):
        b = name[:-len('_carpet')] + '_wool'
        if b in HAVE:
            return (b, b, b)
    if name in ('lilac', 'rose_bush', 'peony', 'tall_grass', 'large_fern'):
        top = first(name + '_top', name)
        bot = first(name + '_bottom', name)
        return (top, top, bot)
    if name.endswith('_wall_banner'):
        b = name[:-len('_wall_banner')] + '_wool'
        if b in HAVE:
            return (b, b, b)
    if name.endswith('_banner'):
        b = name[:-len('_banner')] + '_wool'
        if b in HAVE:
            return (b, b, b)
    if name == 'sunflower':
        return ('sunflower_top', 'sunflower_front', 'sunflower_bottom')
    if name == 'hopper':
        return ('hopper_top', 'hopper_outside', 'hopper_inside')
    if name in ('anvil', 'chipped_anvil', 'damaged_anvil'):
        return ('anvil_top', 'anvil', 'anvil')
    if name == 'heavy_weighted_pressure_plate':
        return ('iron_block', 'iron_block', 'iron_block')
    if name == 'light_weighted_pressure_plate':
        return ('gold_block', 'gold_block', 'gold_block')
    if name.endswith('_wall_sign') or name.endswith('_wall_hanging_sign'):
        t = triple(name.replace('_wall_', '_', 1), depth + 1)
        if t:
            return t
    if name.endswith('_pressure_plate') or name.endswith('_button'):
        base = name.rsplit('_', 2 if name.endswith('_pressure_plate') else 1)[0]
        for cand in (base, base + '_planks', base + '_block'):
            if cand in HAVE:
                return (cand, cand, cand)
    if name.endswith('_wall_torch'):
        t = triple(name[:-len('_wall_torch')] + '_torch', depth + 1)
        if t:
            return t
    if name in ('tall_seagrass',):
        return ('tall_seagrass_top', 'seagrass', 'tall_seagrass_bottom')
    if name in ('fire', 'soul_fire'):
        return ('fire_0', 'fire_0', 'fire_0')
    if name in ('wheat',):
        return ('wheat_stage7', 'wheat_stage7', 'wheat_stage7')
    if name in ('nether_wart',):
        return ('nether_wart_stage2', 'nether_wart_stage2', 'nether_wart_stage2')
    if name == 'redstone_wire':
        return ('redstone_dust_dot', 'redstone_dust_dot', 'redstone_dust_dot')
    if name in ('chest', 'trapped_chest', 'ender_chest'):
        w = first('oak_planks', 'barrel_side', 'stone')
        return (w, w, w)
    if name == 'moving_piston':
        return ('piston_side', 'piston_side', 'piston_side')
    if name.endswith('command_block'):
        return ('command_block_front', 'command_block_side', 'command_block_back')
    if name in ('barrier', 'light', 'structure_void'):
        return ('glass', 'glass', 'glass')
    if name.endswith('_head') or name.endswith('_skull'):
        return ('bone_block_top', 'bone_block_side', 'bone_block_top')
    if name in ('carrots', 'potatoes', 'beetroots'):
        return (name + '_stage3', name + '_stage3', name + '_stage3')
    if name == 'cocoa':
        return ('cocoa_stage2', 'cocoa_stage2', 'cocoa_stage2')
    if name in ('end_portal', 'end_gateway'):
        return ('obsidian', 'obsidian', 'obsidian')
    if name == 'shelf_mushroom':
        return ('brown_mushroom_block', 'brown_mushroom_block', 'brown_mushroom_block')
    if name.endswith('_brick') and (name + 's') in HAVE:
        return (name + 's', name + 's', name + 's')
    if name in ('dispenser', 'dropper'):
        f = first('dispenser_front', 'furnace_side', 'stone')
        s = first('dispenser_side', 'furnace_side', 'stone')
        return (f, s, f)
    if name in ('piston', 'sticky_piston'):
        top = first('piston_top_sticky' if name == 'sticky_piston' else 'piston_top', 'piston_top')
        side = first('piston_side')
        bottom = first('piston_bottom')
        if top and side and bottom:
            return (top, side, bottom)
    if name.startswith('suspicious_sand'):
        return ('suspicious_sand_0', 'suspicious_sand_0', 'suspicious_sand_0')
    if name.startswith('suspicious_gravel'):
        return ('suspicious_gravel_0', 'suspicious_gravel_0', 'suspicious_gravel_0')
    if name in ('water', 'bubble_column', 'flowing_water'):
        return ('water_still', 'water_still', 'water_still')
    if name in ('lava', 'flowing_lava'):
        return ('lava_still', 'lava_still', 'lava_still')
    if name.endswith('_door'):
        top = first(name + '_top')
        bottom = first(name + '_bottom')
        if top and bottom:
            return (top, bottom, bottom)
    if name.startswith('potted_'):
        t = triple(name[len('potted_'):], depth + 1)
        if t:
            return t
    if name.startswith('wall_') and name.endswith('torch'):
        t = triple(name[len('wall_'):], depth + 1)
        if t:
            return t
    if name in HAVE:
        return (name, name, name)
    for base in (name, name.replace('_block', '')):
        top = first(base + '_top')
        side = first(base + '_side')
        if top and side:
            bot = first(base + '_bottom', 'dirt', 'stone', 'sand', name)
            return (top, side, bot or top)
    for wood in WOODS:
        if name.startswith(wood) or name.startswith('stripped_' + wood):
            base = name[:-5] if name.endswith('_wood') else name
            side = first(name, base + '_log', base + '_stem', base + '_wood')
            top = first(name + '_top', base + '_log_top', base + '_stem_top')
            if side:
                return (top or side, side, top or side)
    for cut in ('cut_', 'chiseled_', 'polished_', 'smooth_', 'cracked_', 'mossy_',
                'chipped_', 'infested_', 'waxed_', 'exposed_', 'weathered_', 'oxidized_'):
        if name.startswith(cut):
            t = triple(name[len(cut):], depth + 1)
            if t:
                return t
    for cut in ('_coral_block', '_coral', '_coral_plant', '_coral_fan', '_coral_wall_fan'):
        if name.endswith(cut):
            t = triple(name[:-len(cut)] + '_coral_block', depth + 1)
            if t:
                return t
    if name.endswith('_wall_fan'):
        t = triple(name[:-5], depth + 1)
        if t:
            return t
    for suf in SHAPES:
        if name.endswith(suf):
            base = name[:-len(suf)]
            for cand in (base, base + '_block', base + '_planks', base + '_bricks', base + 's'):
                t = triple(cand, depth + 1)
                if t:
                    return t
    if name.startswith('stripped_'):
        t = triple(name[len('stripped_'):], depth + 1)
        if t:
            return t
    for pref in ('tiny_', 'potted_'):
        if name.startswith(pref):
            t = triple(name[len(pref):], depth + 1)
            if t:
                return t
    # last resort: drop one qualifier
    if '_' in name:
        t = triple(name.rsplit('_', 1)[0], depth + 1)
        if t:
            return t
    return None


# --------------------------------------------------------------- 26.3 tables --

states = []
for line in io.open(STATES, encoding='utf-8'):
    line = line.strip()
    if not line:
        continue
    sid, name = line.split('|')
    states.append(name.replace('minecraft:', ''))
STATE_COUNT = len(states)
print('states:', STATE_COUNT)

block_order = []
seen = set()
for n in states:
    if n not in seen:
        seen.add(n)
        block_order.append(n)
print('blocks:', len(block_order))

hardness = {}
requires_tool = {}
for line in io.open(HARDNESS, encoding='utf-8'):
    line = line.strip()
    if not line:
        continue
    parts = line.split('|')
    b = parts[0].replace('minecraft:', '')
    hardness[b] = float(parts[1])
    requires_tool[b] = int(parts[2])

PINNED = [
    ('grass', 'grass_block'), ('dirt', 'dirt'), ('stone', 'stone'),
    ('cobble', 'cobblestone'), ('sand', 'sand'), ('log', 'oak_log'),
    ('leaves', 'oak_leaves'), ('planks', 'oak_planks'), ('water', 'water'),
    ('bedrock', 'bedrock'), ('coal', 'coal_ore'), ('iron', 'iron_ore'),
    ('gravel', 'gravel'), ('snow', 'snow_block'), ('sandstone', 'sandstone'),
]

resolved = {}
fallbacks = []
for name in block_order:
    t = triple(name)
    if t is None or None in t:
        fallbacks.append(name)
        t = ('stone', 'stone', 'stone')
    resolved[name] = t
print('texture fallbacks:', len(fallbacks), fallbacks[:20])

kinds = [('air', 'air', 'air', 'air')]
kind_of_block = {}
for label, bname in PINNED:
    kind_of_block[bname] = len(kinds)
    kinds.append(resolved[bname] + (bname,))
for name in block_order:
    if name in kind_of_block or name in ('air', 'cave_air', 'void_air'):
        continue
    kind_of_block[name] = len(kinds)
    kinds.append(resolved[name] + (name,))
print('kinds:', len(kinds))

# texture layers: air first, then every referenced texture, then the cracks
tex = ['air']
tex_index = {'air': 0}
for k in kinds:
    for f in (k[0], k[1], k[2]):
        if f not in tex_index:
            tex_index[f] = len(tex)
            tex.append(f)
for i in range(10):
    f = 'destroy_stage_%d' % i
    if f in HAVE and f not in tex_index:
        tex_index[f] = len(tex)
        tex.append(f)
print('texture layers:', len(tex))

TINT = {
    'grass_block_top': '#91bd59', 'water_still': '#3f76e4', 'water_flow': '#3f76e4',
    'short_grass': '#7cbd54', 'tall_grass': '#7cbd54', 'fern': '#7cbd54',
    'large_fern': '#7cbd54', 'vine': '#48b518', 'lily_pad': '#208030',
    'sugar_cane': '#8fbf6a', 'oak_leaves': '#48b518', 'spruce_leaves': '#619961',
    'birch_leaves': '#80a755', 'jungle_leaves': '#48b518', 'acacia_leaves': '#677535',
    'dark_oak_leaves': '#586a32', 'cherry_leaves': '#e8a0c8',
    'azalea_leaves': '#4a7a2b', 'flowering_azalea_leaves': '#6b8f3f',
    'mangrove_leaves': '#48b518', 'pale_oak_leaves': '#7a8a5a',
    'poplar_leaves': '#6a9a4a',
}

PLANT_NAMES = (
    '_sapling', 'short_grass', 'tall_grass', 'fern', 'large_fern', 'dandelion',
    'poppy', 'blue_orchid', 'allium', 'azure_bluet', 'oxeye_daisy', 'cornflower',
    'lily_of_the_valley', 'wither_rose', 'tulip', 'sunflower', 'lilac', 'rose_bush',
    'peony', 'brown_mushroom', 'red_mushroom', 'wheat', 'carrots', 'potatoes',
    'beetroots', 'sugar_cane', 'kelp', 'seagrass', 'sweet_berry_bush',
    'nether_sprouts', 'crimson_roots', 'warped_roots', 'dead_bush', 'torchflower',
    'pitcher_plant', 'pink_petals', 'spore_blossom', 'cave_vines', 'glow_lichen',
    'lily_pad', 'torch', 'vine', 'hanging_roots', 'azalea', 'mangrove_propagule',
    'cocoa', 'bamboo', 'bush', 'leaf_litter', 'wildflowers', 'dry_grass',
    'cactus_flower', 'sprouts', 'fungus', 'roots', 'petals',
)

NON_OPAQUE = (
    '_leaves', 'glass', 'ice', 'slime_block', 'honey_block', 'barrier', 'light',
    'water', 'lava', 'fence', 'wall', 'door', 'trapdoor', 'stairs', 'slab',
    'button', 'pressure_plate', 'sign', 'torch', 'rail', 'ladder', 'chain',
    'bars', 'pane', 'carpet', 'bed', 'candle', 'campfire', 'lantern', 'chest',
    'banner', 'skull', 'head', 'flower_pot', 'decorated_pot', 'cake', 'cauldron',
    'composter', 'lectern', 'shelf', 'anvil', 'brewing_stand', 'hopper', 'beacon',
    'conduit', 'sculk_sensor', 'sculk_shrieker', 'trial_spawner', 'vault',
    'command_block', 'structure', 'jigsaw',
)

SOLID_NAMES = ('air', 'cave_air', 'void_air', 'water', 'lava', 'bubble_column',
               'light', 'barrier', 'torch', 'wall_torch', 'soul_torch', 'soul_wall_torch',
               'redstone_wall_torch', 'redstone_torch', 'fire', 'soul_fire',
               'short_grass', 'tall_grass', 'fern', 'large_fern', 'dead_bush')

def is_plant(name):
    return any(p in name for p in PLANT_NAMES)

def flags_for(name):
    if name in ('air', 'cave_air', 'void_air'):
        return 0
    solid = name not in SOLID_NAMES
    opaque = solid
    if any(p in name for p in NON_OPAQUE) or is_plant(name):
        opaque = False
    tint = any(f in TINT for f in resolved[name])
    if name.endswith('_leaves'):
        tint = True
    f = 0
    if solid:
        f |= 1
    if opaque:
        f |= 2
    if name == 'water' or name == 'bubble_column':
        f |= 4
    if tint:
        f |= 8
    if is_plant(name):
        f = 16 | (8 if tint else 0)
    if name.endswith('_leaves'):
        f |= 32
        f &= ~2
    return f

FLAGS = [flags_for(k[3]) for k in kinds]
COLORS = [avg_color(k[1]) if k[1] != 'air' else '#8f8f8f' for k in kinds]

state_kind = [0] * STATE_COUNT
for s, name in enumerate(states):
    state_kind[s] = kind_of_block.get(name, 0)

# validation report
unbreakable = [n for n in block_order if hardness.get(n, 1.0) < 0]
zero_hard = [n for n in block_order if hardness.get(n, 0.0) == 0.0]
print('unbreakable blocks:', len(unbreakable))
print('instant blocks:', len(zero_hard))
print('states with kind 0:', sum(1 for s, n in enumerate(states) if kind_of_block.get(n, 0) == 0))

# ------------------------------------------------------------------- emit ----

hdr = io.StringIO()
hdr.write('/* Generated by tools/gen_blocktable26.py from the 26.3 client jar - do not edit.\n')
hdr.write(' * %d block kinds (one per vanilla block), %d states; hardness is the\n' % (len(kinds), STATE_COUNT))
hdr.write(' * vanilla BlockBehaviour destroyTime (negative = unbreakable). */\n')
hdr.write('#ifndef MC_BLOCKTABLE_H\n#define MC_BLOCKTABLE_H\n\n')
hdr.write('#include <stdbool.h>\n\n#include "texture.h"\n\n')
hdr.write('#define MC_TEX_COUNT %d\n' % len(tex))
hdr.write('#define MC_KIND_COUNT %d\n' % len(kinds))
hdr.write('#define MC_STATE_COUNT %d\n\n' % STATE_COUNT)
hdr.write('enum { MC_F_SOLID = 1, MC_F_OPAQUE = 2, MC_F_WATER = 4, MC_F_TINT = 8, MC_F_PLANT = 16, MC_F_NOCULL = 32 };\n\n')
hdr.write('/* texture layer index for "file.png", or -1 */\nint mc_tex_layer(const char *file_with_png);\n\n')
hdr.write('extern const TexLayer MC_TEX_LAYERS[MC_TEX_COUNT];\n\n')
hdr.write('typedef struct {\n    unsigned short top, side, bottom;\n    unsigned char flags;\n    float hardness;      /* vanilla destroyTime, < 0 = unbreakable */\n    unsigned char requires_tool;\n    const char *name;\n    unsigned int color;\n} McKindDef;\n\n')
hdr.write('extern const McKindDef MC_KINDS[MC_KIND_COUNT];\n')
hdr.write('extern const unsigned short MC_KIND_OF_STATE[MC_STATE_COUNT];\n\n')
hdr.write('/* stable ids for the blocks the local generator and the hotbar use */\n')
for label, bname in PINNED:
    hdr.write('#define BLK_%-12s %d\n' % (label.upper(), kind_of_block[bname]))
hdr.write('#define BLK_AIR 0\n#define BLK_COUNT MC_KIND_COUNT\n\n')
hdr.write('static inline bool blk_solid(unsigned short kind) { return kind != 0 && (MC_KINDS[kind].flags & MC_F_SOLID) != 0; }\n')
hdr.write('static inline bool blk_opaque(unsigned short kind) { return kind != 0 && (MC_KINDS[kind].flags & MC_F_OPAQUE) != 0; }\n')
hdr.write('static inline bool blk_water(unsigned short kind) { return kind != 0 && (MC_KINDS[kind].flags & MC_F_WATER) != 0; }\n')
hdr.write('static inline bool blk_tinted(unsigned short kind) { return kind != 0 && (MC_KINDS[kind].flags & MC_F_TINT) != 0; }\n')
hdr.write('static inline bool blk_plant(unsigned short kind) { return kind != 0 && (MC_KINDS[kind].flags & MC_F_PLANT) != 0; }\n')
hdr.write('static inline bool blk_nocull(unsigned short kind) { return kind != 0 && (MC_KINDS[kind].flags & MC_F_NOCULL) != 0; }\n')
hdr.write('static inline float blk_hardness(unsigned short kind) { return kind != 0 ? MC_KINDS[kind].hardness : 0.0f; }\n')
hdr.write('static inline bool blk_requires_tool(unsigned short kind) { return kind != 0 && MC_KINDS[kind].requires_tool != 0; }\n\n')
hdr.write('#endif /* MC_BLOCKTABLE_H */\n')
io.open(os.path.join(ROOT, 'src', 'blocktable.h'), 'w', encoding='utf-8', newline='\n').write(hdr.getvalue())

src = io.StringIO()
src.write('/* Generated by tools/gen_blocktable26.py - do not edit. */\n')
src.write('#include "blocktable.h"\n\n#include <string.h>\n\n')
src.write('const TexLayer MC_TEX_LAYERS[MC_TEX_COUNT] = {\n')
for f in tex:
    tint = TINT.get(f)
    src.write('    {"%s.png", %s, true},\n' % (f, '"%s"' % tint if tint else 'NULL'))
src.write('};\n\n')
src.write('const McKindDef MC_KINDS[MC_KIND_COUNT] = {\n')
for i, k in enumerate(kinds):
    tint = TINT.get(k[1])
    color = COLORS[i].lstrip('#')
    src.write('    {%d, %d, %d, %d, %sf, %d, "%s", 0x%su},\n' % (
        tex_index[k[0]], tex_index[k[1]], tex_index[k[2]], FLAGS[i],
        ('%.3f' % hardness.get(k[3], 1.0)), requires_tool.get(k[3], 0), k[3], color))
src.write('};\n\n')
src.write('const unsigned short MC_KIND_OF_STATE[MC_STATE_COUNT] = {\n')
for s in range(0, STATE_COUNT, 24):
    src.write('    ' + ', '.join(str(v) for v in state_kind[s:s + 24]) + ',\n')
src.write('};\n\n')
src.write('int mc_tex_layer(const char *file_with_png)\n{\n')
src.write('    int i;\n    if (file_with_png == NULL) {\n        return -1;\n    }\n')
src.write('    for (i = 0; i < MC_TEX_COUNT; ++i) {\n        if (strcmp(MC_TEX_LAYERS[i].file, file_with_png) == 0) {\n            return i;\n        }\n    }\n    return -1;\n}\n')
io.open(os.path.join(ROOT, 'src', 'blocktable.c'), 'w', encoding='utf-8', newline='\n').write(src.getvalue())
print('wrote src/blocktable.c/.h')
