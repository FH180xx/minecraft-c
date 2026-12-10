#!/usr/bin/env python3
"""Generate src/entityvisual.c from the entity list + dumped model layer index.

Reverse-engineering helper for Minecraft C. The model layer names come from the
player's own client jar (EntityModelSet.vanilla()), so nothing Mojang-owned is
stored in this script; only registry ids, layer ids and texture paths.

Usage:
  python tools/gen_entityvisual.py \
      --index build/MC-26.2-Assets/实体模型/index.txt \
      --entities tools/entities_26.3.txt \
      --out src/entityvisual.c
"""
import argparse

# entity id -> default texture (path below assets/minecraft/textures/)
TEXTURES = {
    "allay": "entity/allay/allay.png",
    "armadillo": "entity/armadillo/armadillo.png",
    "armor_stand": "entity/armorstand/armorstand.png",
    "arrow": "entity/projectiles/arrow.png",
    "axolotl": "entity/axolotl/axolotl_lucy.png",
    "bat": "entity/bat/bat.png",
    "bee": "entity/bee/bee.png",
    "blaze": "entity/blaze/blaze.png",
    "bogged": "entity/skeleton/bogged.png",
    "breeze": "entity/breeze/breeze.png",
    "camel": "entity/camel/camel.png",
    "camel_husk": "entity/camel/camel_husk.png",
    "cat": "entity/cat/cat_tabby.png",
    "cave_spider": "entity/spider/cave_spider.png",
    "chicken": "entity/chicken/chicken_temperate.png",
    "cod": "entity/fish/cod.png",
    "copper_golem": "entity/copper_golem/copper_golem.png",
    "cow": "entity/cow/cow_temperate.png",
    "creaking": "entity/creaking/creaking.png",
    "creeper": "entity/creeper/creeper.png",
    "cushion": "entity/cushion/black_cushion.png",
    "dolphin": "entity/dolphin/dolphin.png",
    "donkey": "entity/horse/donkey.png",
    "drowned": "entity/zombie/drowned.png",
    "elder_guardian": "entity/guardian/guardian_elder.png",
    "end_crystal": "entity/end_crystal/end_crystal.png",
    "ender_dragon": "entity/enderdragon/dragon.png",
    "enderman": "entity/enderman/enderman.png",
    "endermite": "entity/endermite/endermite.png",
    "evoker": "entity/illager/evoker.png",
    "evoker_fangs": "entity/illager/evoker_fangs.png",
    "fox": "entity/fox/fox.png",
    "frog": "entity/frog/frog_temperate.png",
    "ghast": "entity/ghast/ghast.png",
    "giant": "entity/zombie/zombie.png",
    "glow_squid": "entity/squid/glow_squid.png",
    "goat": "entity/goat/goat.png",
    "guardian": "entity/guardian/guardian.png",
    "happy_ghast": "entity/ghast/happy_ghast.png",
    "hoglin": "entity/hoglin/hoglin.png",
    "horse": "entity/horse/horse_brown.png",
    "husk": "entity/zombie/husk.png",
    "illusioner": "entity/illager/illusioner.png",
    "iron_golem": "entity/iron_golem/iron_golem.png",
    "leash_knot": "entity/lead_knot/lead_knot.png",
    "llama": "entity/llama/llama_creamy.png",
    "llama_spit": "entity/llama/llama_spit.png",
    "magma_cube": "entity/slime/magmacube.png",
    "mannequin": "entity/player/wide/steve.png",
    "minecart": "entity/minecart/minecart.png",
    "mooshroom": "entity/cow/mooshroom_red.png",
    "mule": "entity/horse/mule.png",
    "nautilus": "entity/nautilus/nautilus.png",
    "ocelot": "entity/cat/ocelot.png",
    "panda": "entity/panda/panda.png",
    "parched": "entity/skeleton/parched.png",
    "parrot": "entity/parrot/parrot_red_blue.png",
    "phantom": "entity/phantom/phantom.png",
    "pig": "entity/pig/pig_temperate.png",
    "piglin": "entity/piglin/piglin.png",
    "piglin_brute": "entity/piglin/piglin_brute.png",
    "pillager": "entity/illager/pillager.png",
    "player": "entity/player/wide/steve.png",
    "polar_bear": "entity/bear/polarbear.png",
    "pufferfish": "entity/fish/pufferfish.png",
    "rabbit": "entity/rabbit/rabbit_brown.png",
    "ravager": "entity/illager/ravager.png",
    "salmon": "entity/fish/salmon.png",
    "sheep": "entity/sheep/sheep.png",
    "shulker": "entity/shulker/shulker.png",
    "shulker_bullet": "entity/shulker/spark.png",
    "silverfish": "entity/silverfish/silverfish.png",
    "skeleton": "entity/skeleton/skeleton.png",
    "skeleton_horse": "entity/horse/horse_skeleton.png",
    "slime": "entity/slime/slime.png",
    "sniffer": "entity/sniffer/sniffer.png",
    "snow_golem": "entity/snow_golem/snow_golem.png",
    "spectral_arrow": "entity/projectiles/arrow_spectral.png",
    "spider": "entity/spider/spider.png",
    "squid": "entity/squid/squid.png",
    "stray": "entity/skeleton/stray.png",
    "strider": "entity/strider/strider.png",
    "sulfur_cube": "entity/sulfur_cube/sulfur_cube_outer.png",
    "tadpole": "entity/tadpole/tadpole.png",
    "trader_llama": "entity/llama/llama_creamy.png",
    "trident": "entity/trident/trident.png",
    "tropical_fish": "entity/fish/tropical_a.png",
    "turtle": "entity/turtle/turtle.png",
    "vex": "entity/illager/vex.png",
    "villager": "entity/villager/villager.png",
    "vindicator": "entity/illager/vindicator.png",
    "wandering_trader": "entity/wandering_trader/wandering_trader.png",
    "warden": "entity/warden/warden.png",
    "wind_charge": "entity/projectiles/wind_charge.png",
    "witch": "entity/witch/witch.png",
    "wither": "entity/wither/wither.png",
    "wither_skull": "entity/wither/wither.png",
    "wither_skeleton": "entity/skeleton/wither_skeleton.png",
    "wolf": "entity/wolf/wolf.png",
    "zoglin": "entity/hoglin/zoglin.png",
    "zombie": "entity/zombie/zombie.png",
    "zombie_horse": "entity/horse/horse_zombie.png",
    "zombie_nautilus": "entity/nautilus/zombie_nautilus.png",
    "zombie_villager": "entity/zombie_villager/zombie_villager.png",
    "zombified_piglin": "entity/piglin/zombified_piglin.png",
}

# layer id overrides where the registry id and the model layer id differ.
LAYER_ALIAS = {
    "camel_husk": "camel",
    "mannequin": "player",
    "tropical_fish": "tropical_fish_large",
    "pufferfish": "pufferfish_big",
    "spectral_arrow": "arrow",
    "bamboo_raft": "boat/bamboo",
    "bamboo_chest_raft": "chest_boat/bamboo",
    "oak_boat": "boat/oak",
    "birch_boat": "boat/birch",
    "cherry_boat": "boat/cherry",
    "dark_oak_boat": "boat/dark_oak",
    "jungle_boat": "boat/jungle",
    "mangrove_boat": "boat/mangrove",
    "pale_oak_boat": "boat/pale_oak",
    "poplar_boat": "boat/poplar",
    "spruce_boat": "boat/spruce",
    "acacia_boat": "boat/acacia",
    "oak_chest_boat": "chest_boat/oak",
    "birch_chest_boat": "chest_boat/birch",
    "cherry_chest_boat": "chest_boat/cherry",
    "dark_oak_chest_boat": "chest_boat/dark_oak",
    "jungle_chest_boat": "chest_boat/jungle",
    "mangrove_chest_boat": "chest_boat/mangrove",
    "pale_oak_chest_boat": "chest_boat/pale_oak",
    "poplar_chest_boat": "chest_boat/poplar",
    "spruce_chest_boat": "chest_boat/spruce",
    "acacia_chest_boat": "chest_boat/acacia",
    "chest_minecart": "minecart",
    "command_block_minecart": "minecart",
    "furnace_minecart": "minecart",
    "hopper_minecart": "minecart",
    "spawner_minecart": "minecart",
    "tnt_minecart": "minecart",
}

# extra texture overrides for entities not in the mob list above
TEXTURE_EXTRA = {
    "oak_boat": "entity/boat/oak.png",
    "birch_boat": "entity/boat/birch.png",
    "cherry_boat": "entity/boat/cherry.png",
    "dark_oak_boat": "entity/boat/dark_oak.png",
    "jungle_boat": "entity/boat/jungle.png",
    "mangrove_boat": "entity/boat/mangrove.png",
    "pale_oak_boat": "entity/boat/pale_oak.png",
    "poplar_boat": "entity/boat/poplar.png",
    "spruce_boat": "entity/boat/spruce.png",
    "acacia_boat": "entity/boat/acacia.png",
    "bamboo_raft": "entity/boat/bamboo.png",
    "oak_chest_boat": "entity/chest_boat/oak.png",
    "birch_chest_boat": "entity/chest_boat/birch.png",
    "cherry_chest_boat": "entity/chest_boat/cherry.png",
    "dark_oak_chest_boat": "entity/chest_boat/dark_oak.png",
    "jungle_chest_boat": "entity/chest_boat/jungle.png",
    "mangrove_chest_boat": "entity/chest_boat/mangrove.png",
    "pale_oak_chest_boat": "entity/chest_boat/pale_oak.png",
    "poplar_chest_boat": "entity/chest_boat/poplar.png",
    "spruce_chest_boat": "entity/chest_boat/spruce.png",
    "acacia_chest_boat": "entity/chest_boat/acacia.png",
    "bamboo_chest_raft": "entity/chest_boat/bamboo.png",
    "chest_minecart": "entity/minecart/minecart.png",
    "command_block_minecart": "entity/minecart/minecart.png",
    "furnace_minecart": "entity/minecart/minecart.png",
    "hopper_minecart": "entity/minecart/minecart.png",
    "spawner_minecart": "entity/minecart/minecart.png",
    "tnt_minecart": "entity/minecart/minecart.png",
}

# Optional second model layer drawn with the same animation.
OVERLAYS = {
    "sheep": ("minecraft:sheep#wool", "entity/sheep/sheep_wool.png"),
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--index", required=True)
    ap.add_argument("--entities", required=True)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()

    layers = {}
    for line in open(args.index, encoding="utf-8"):
        if line.startswith("#") or "|" not in line:
            continue
        parts = line.strip().split("|")
        layers[parts[0]] = parts[1]

    entities = [line.strip() for line in open(args.entities, encoding="utf-8") if line.strip()]
    rows = []
    missing = []
    for e in entities:
        lid = LAYER_ALIAS.get(e, e)
        layer = "minecraft:" + lid + "#main"
        tex = TEXTURES.get(e) or TEXTURE_EXTRA.get(e)
        if layer not in layers:
            if tex:
                missing.append(e + ": no layer " + layer)
            continue
        if not tex:
            missing.append(e + ": no texture")
            continue
        baby_layer = "minecraft:" + e + "_baby#main"
        if baby_layer not in layers:
            baby_layer = None
        rows.append((e, layer, tex, baby_layer))

    with open(args.out, "w", encoding="utf-8") as f:
        f.write("/* Generated by tools/gen_entityvisual.py - do not edit. */\n")
        f.write('#include "entityvisual.h"\n\n')
        f.write("#include <stddef.h>\n#include <string.h>\n\n")
        f.write("const McEntityVisual MC_ENTITY_VISUALS[] = {\n")
        for e, layer, tex, baby in rows:
            ov = OVERLAYS.get(e)
            f.write('    {"' + e + '", "' + layer + '", "' + tex + '", ')
            f.write(('"' + baby + '"') if baby else "NULL")
            f.write(", ")
            if ov:
                f.write('NULL, "' + ov[0] + '", "' + ov[1] + '"},\n')
            else:
                f.write("NULL, NULL, NULL},\n")
        f.write("};\n\n")
        f.write("const int MC_ENTITY_VISUAL_COUNT =\n")
        f.write("    (int)(sizeof(MC_ENTITY_VISUALS) / sizeof(MC_ENTITY_VISUALS[0]));\n\n")
        f.write("const McEntityVisual *mc_entity_visual(const char *entity)\n")
        f.write("{\n")
        f.write("    int i;\n")
        f.write("    if (entity == NULL) {\n")
        f.write("        return NULL;\n")
        f.write("    }\n")
        f.write("    for (i = 0; i < MC_ENTITY_VISUAL_COUNT; ++i) {\n")
        f.write("        if (MC_ENTITY_VISUALS[i].entity != NULL &&\n")
        f.write("            strcmp(MC_ENTITY_VISUALS[i].entity, entity) == 0) {\n")
        f.write("            return &MC_ENTITY_VISUALS[i];\n")
        f.write("        }\n")
        f.write("    }\n")
        f.write("    return NULL;\n")
        f.write("}\n")

    print("wrote", len(rows), "visuals,", len(missing), "skipped")
    for m in missing:
        print("  skip:", m)


if __name__ == "__main__":
    main()
