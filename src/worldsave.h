/*
 * worldsave.h - single-player save slots.
 *
 * A slot is a self-contained MCSV file under <exe>\saves\: seed, world size,
 * player transform/mode and the full block array. Entity/inventory data stays
 * in the existing inventory.dat; this module is deliberately only the world.
 */
#ifndef MC_WORLDSAVE_H
#define MC_WORLDSAVE_H

#include <stdbool.h>
#include <stddef.h>

#include "game.h"

#define SAVE_SLOTS 5

typedef struct {
    int slot;              /* 0-based; the UI shows slot + 1 */
    bool exists;
    unsigned int seed;
    unsigned long long stamp;
    int sx, sy, sz;
} SaveInfo;

/* <exe dir>\saves */
void saves_dir(char *out, size_t cap);

/* Fills out[SAVE_SLOTS]; returns the number of existing slots. */
int saves_scan(const char *dir, SaveInfo out[SAVE_SLOTS]);

bool saves_write(const char *dir, int slot, const Game *g);
bool saves_delete(const char *dir, int slot);

/* Reads the slot, shuts down the current game, initialises a fresh one with the
 * saved seed, then restores the saved blocks and player state. */
bool saves_load_game(const char *dir, int slot, Game *g, const char *inv_path);

#endif /* MC_WORLDSAVE_H */
