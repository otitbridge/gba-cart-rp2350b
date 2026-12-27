#ifndef ISLAND_RENDER_H
#define ISLAND_RENDER_H

#include <stdint.h>

enum {
    ISLAND_SKY = 1, ISLAND_SEA = 17, ISLAND_CLOUD = 33, ISLAND_GLINT = 34,
    ISLAND_REEF = 48, ISLAND_SAND = 56, ISLAND_GRASS = 64, ISLAND_ROCK = 72,
    ISLAND_LEAF = 80, ISLAND_BARK = 88, ISLAND_STONE = 96,
    ISLAND_RED = 104, ISLAND_LANTERN = 112,
    ISLAND_SHADOW = 120, ISLAND_WAKE = 121, ISLAND_SAIL = 128,
};

typedef enum { ISLAND_COARSE, ISLAND_DENSE, ISLAND_TEXTURED, ISLAND_BOAT } IslandScene;

void island_init(IslandScene scene);
unsigned island_face_count(void);
void island_render(uint8_t *pixels, unsigned frame, int width, int height, unsigned terrain_eighths);

#endif
