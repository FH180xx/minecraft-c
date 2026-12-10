/* Validates the generated 26.3 block table.
 *
 *   gcc -std=c11 -O2 -Isrc tools/blocktable_test.c src/blocktable.c -o build/blocktable_test.exe
 *   build/blocktable_test.exe
 *
 * The checks mirror what the generator promises: every kind has real texture
 * layers, a finite vanilla hardness and a unique name; every one of the 35723
 * block states maps into the kind range. */
#include "blocktable.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    int bad = 0;
    int i;
    int j;
    int air_kinds = 0;
    int unbreakable = 0;
    int instant = 0;
    int requires_tool = 0;

    for (i = 0; i < MC_KIND_COUNT; ++i) {
        const McKindDef *k = &MC_KINDS[i];
        if (k->top >= MC_TEX_COUNT || k->side >= MC_TEX_COUNT || k->bottom >= MC_TEX_COUNT) {
            printf("FAIL kind %d (%s): texture layer out of range\n", i, k->name);
            bad++;
        }
        if (k->name == NULL || k->name[0] == 0) {
            printf("FAIL kind %d: empty name\n", i);
            bad++;
        }
        if (!(k->hardness == k->hardness) || k->hardness > 1.0e6f || k->hardness < -1.0f) {
            printf("FAIL kind %d (%s): bad hardness %f\n", i, k->name, (double)k->hardness);
            bad++;
        }
        if (k->hardness < 0.0f) {
            unbreakable++;
        } else if (k->hardness == 0.0f) {
            instant++;
        }
        if (k->requires_tool) {
            requires_tool++;
        }
        if (i == 0) {
            continue;
        }
        for (j = i + 1; j < MC_KIND_COUNT; ++j) {
            if (strcmp(k->name, MC_KINDS[j].name) == 0) {
                printf("FAIL duplicate kind name %s (%d/%d)\n", k->name, i, j);
                bad++;
            }
        }
    }
    if (MC_KINDS[0].flags != 0) {
        printf("FAIL air kind has flags %u\n", (unsigned)MC_KINDS[0].flags);
        bad++;
    }
    for (i = 0; i < MC_STATE_COUNT; ++i) {
        if (MC_KIND_OF_STATE[i] >= MC_KIND_COUNT) {
            printf("FAIL state %d -> kind %u out of range\n", i, MC_KIND_OF_STATE[i]);
            bad++;
        }
        if (MC_KIND_OF_STATE[i] == 0) {
            air_kinds++;
        }
    }
    printf("blocktable: kinds=%d states=%d air_states=%d unbreakable=%d instant=%d "
           "requires_tool=%d bad=%d\n",
           MC_KIND_COUNT, MC_STATE_COUNT, air_kinds, unbreakable, instant, requires_tool, bad);
    printf("blocktable: %s\n", bad == 0 ? "PASS" : "FAIL");
    return bad == 0 ? 0 : 1;
}
