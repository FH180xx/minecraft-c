/*
 * entity_test.c - headless check for the MCM entity model pipeline.
 *
 *   entity_test.exe <asset folder>
 *
 * Verifies that every layer referenced by the generated entity visual table was
 * actually produced by tools/entitydump, and that the five frequently used
 * models parse with a sane part/quad count. No GL context is created.
 */
#include "entitymodel.h"
#include "entityvisual.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "build\\MC-26.2-Assets";
    static const char *CHECK[] = {"minecraft:player#main", "minecraft:cow#main",
                                  "minecraft:zombie#main", "minecraft:creeper#main",
                                  "minecraft:ender_dragon#main"};
    int missing = 0;
    int i;

    if (!entity_models_load(dir)) {
        printf("entity_test SKIP: no .mcm models in %s\\实体模型\n", dir);
        return 0;
    }
    printf("entity_test: %d models loaded\n", entity_models_count());
    for (i = 0; i < MC_ENTITY_VISUAL_COUNT; ++i) {
        const McEntityVisual *v = &MC_ENTITY_VISUALS[i];
        McEntityModel *m = entity_model_find(v->layer);
        if (m == NULL) {
            printf("  MISSING layer %s (%s)\n", v->layer, v->entity);
            missing++;
            continue;
        }
        if (v->baby_layer != NULL && entity_model_find(v->baby_layer) == NULL) {
            printf("  MISSING baby layer %s (%s)\n", v->baby_layer, v->entity);
            missing++;
        }
    }
    for (i = 0; i < (int)(sizeof(CHECK) / sizeof(CHECK[0])); ++i) {
        McEntityModel *m = entity_model_find(CHECK[i]);
        if (m == NULL) {
            printf("  MISSING check model %s\n", CHECK[i]);
            missing++;
            continue;
        }
        printf("  %-28s %3d parts %5d quads %dx%d\n", CHECK[i], entity_model_parts(m),
               entity_model_quads(m), entity_model_tex_w(m), entity_model_tex_h(m));
        if (entity_model_parts(m) <= 0 || entity_model_quads(m) <= 0) {
            printf("  BAD geometry in %s\n", CHECK[i]);
            missing++;
        }
    }
    entity_models_unload();
    if (missing != 0) {
        printf("entity_test: FAIL (%d problems)\n", missing);
        return 1;
    }
    printf("entity_test: PASS\n");
    return 0;
}
