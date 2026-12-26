#include <math.h>
#include <stdint.h>
#include <string.h>
#include "pico/assert.h"
#include "island_protocol.h"
#include "island_render.h"

enum { RING = 12, MAX_POINTS = 200, MAX_FACES = 280, SUBPIXEL = 256 };

typedef struct { float x, y, z; } Point;
typedef struct { int x, y, depth; } Projected;

typedef struct {
    uint8_t a, b, c, material;
    Point normal;
} Face;

static Point points[MAX_POINTS];
static Projected projected[MAX_POINTS];
static Face faces[MAX_FACES];
static unsigned point_count, face_count;
static uint16_t depth_buffer[ISLAND_WIDTH * ISLAND_HEIGHT];

static unsigned vertex(float x, float y, float z) {
    hard_assert(point_count < MAX_POINTS);
    points[point_count] = (Point){x, y, z};
    return point_count++;
}

static void triangle(unsigned a, unsigned b, unsigned c, unsigned material) {
    hard_assert(face_count < MAX_FACES);
    Point p = points[a], q = points[b], r = points[c];
    Point u = {q.x - p.x, q.y - p.y, q.z - p.z};
    Point v = {r.x - p.x, r.y - p.y, r.z - p.z};
    Point n = {u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
    float inv = 1.0f / sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
    faces[face_count++] = (Face){a, b, c, material, {n.x * inv, n.y * inv, n.z * inv}};
}

static void quad(unsigned a, unsigned b, unsigned c, unsigned d, unsigned material) {
    triangle(a, b, c, material);
    triangle(a, c, d, material);
}

static void lighthouse(void) {
    static const float heights[] = {1.74f, 2.05f, 2.25f, 2.51f, 2.65f, 2.72f};
    static const float radii[] = {.27f, .24f, .22f, .20f, .29f, .27f};
    static const unsigned materials[] = {ISLAND_STONE, ISLAND_RED, ISLAND_STONE,
                                         ISLAND_LANTERN, ISLAND_RED};
    enum { SIDES = 8 };
    unsigned base = point_count;
    for (unsigned row = 0; row < sizeof heights / sizeof heights[0]; ++row) {
        for (unsigned j = 0; j < SIDES; ++j) {
            float angle = j * (6.2831853f / SIDES);
            vertex(.50f + radii[row] * sinf(angle), heights[row], -.38f + radii[row] * cosf(angle));
        }
        if (row == 0) continue;
        unsigned bottom = base + (row - 1) * SIDES;
        unsigned top = bottom + SIDES;
        for (unsigned j = 0; j < SIDES; ++j) {
            unsigned next = (j + 1) % SIDES;
            unsigned material = materials[row - 1];
            if (material == ISLAND_LANTERN && (j & 1)) material = ISLAND_ROCK;
            quad(bottom + j, bottom + next, top + next, top + j, material);
        }
    }
    unsigned tip = vertex(.50f, 2.94f, -.38f);
    unsigned rim = tip - SIDES;
    for (unsigned j = 0; j < SIDES; ++j)
        triangle(rim + j, rim + (j + 1) % SIDES, tip, ISLAND_RED);
}

static void palm(Point ground, float scale, float turn) {
    enum { SIDES = 4, FRONDS = 6 };
    unsigned base = point_count;
    for (unsigned row = 0; row < 3; ++row) {
        for (unsigned j = 0; j < SIDES; ++j) {
            float angle = j * (6.2831853f / SIDES);
            float radius = scale * (.085f - row * .020f);
            vertex(ground.x + scale * row * .10f + radius * sinf(angle),
                   ground.y + scale * row * .39f,
                   ground.z + radius * cosf(angle));
        }
        if (row == 0) continue;
        unsigned bottom = base + (row - 1) * SIDES;
        unsigned top = bottom + SIDES;
        for (unsigned j = 0; j < SIDES; ++j) {
            unsigned next = (j + 1) % SIDES;
            quad(bottom + j, bottom + next, top + next, top + j, ISLAND_BARK);
        }
    }
    Point crown = {ground.x + .20f * scale, ground.y + .79f * scale, ground.z};
    unsigned hub = vertex(crown.x, crown.y, crown.z);
    for (unsigned j = 0; j < FRONDS; ++j) {
        float angle = turn + j * (6.2831853f / FRONDS);
        float s = sinf(angle) * scale, c = cosf(angle) * scale;
        unsigned left = vertex(crown.x + .32f * s - .13f * c, crown.y + .14f * scale,
                               crown.z + .32f * c + .13f * s);
        unsigned right = vertex(crown.x + .32f * s + .13f * c, crown.y + .11f * scale,
                                crown.z + .32f * c - .13f * s);
        unsigned tip = vertex(crown.x + .67f * s, crown.y - .13f * scale, crown.z + .67f * c);
        triangle(hub, left, tip, ISLAND_LEAF);
        triangle(hub, tip, right, ISLAND_LEAF);
    }
}

void island_init(void) {
    static const float coastline[RING] = {1.04f, .93f, 1.05f, .90f, 1.05f, 1.12f,
                                          .99f, .91f, 1.10f, 1.15f, .98f, .88f};
    static const float foothill[RING] = {.24f, .37f, .48f, .46f, .30f, .54f,
                                         .65f, .31f, .43f, .58f, .35f, .38f};
    static const float shoulder[RING] = {1.13f, .83f, .93f, 1.25f, 1.39f, 1.08f,
                                         .89f, 1.07f, 1.04f, .83f, .91f, .89f};
    static const float radii[] = {3.53f, 3.09f, 2.43f, 1.32f};
    point_count = face_count = 0;
    for (unsigned row = 0; row < 4; ++row) {
        for (unsigned j = 0; j < RING; ++j) {
            float angle = (j + (row == 3 ? .38f : 0.0f)) * (6.2831853f / RING);
            float radius = radii[row] * coastline[j];
            float y = row == 0 ? -.07f : row == 1 ? .03f : row == 2 ? foothill[j] : shoulder[j];
            vertex(sinf(angle) * radius + (row == 3 ? .28f : 0.0f), y,
                   cosf(angle) * radius * .86f - (row == 3 ? .22f : 0.0f));
        }
        if (row == 0) continue;
        for (unsigned j = 0; j < RING; ++j) {
            unsigned next = (j + 1) % RING;
            unsigned outer = (row - 1) * RING;
            unsigned inner = row * RING;
            unsigned material = row == 1 ? ISLAND_REEF : row == 2 ? ISLAND_SAND :
                                j % 4 == 2 ? ISLAND_ROCK : ISLAND_GRASS;
            triangle(outer + j, outer + next, inner + j, material);
            triangle(outer + next, inner + next, inner + j,
                     row == 2 && j % 3 != 0 ? ISLAND_GRASS : material);
        }
    }
    unsigned peak = vertex(.50f, 1.80f, -.38f);
    for (unsigned j = 0; j < RING; ++j)
        triangle(3 * RING + j, 3 * RING + (j + 1) % RING, peak,
                 j % 4 == 0 ? ISLAND_GRASS : ISLAND_ROCK);
    lighthouse();
    palm(points[2 * RING + 1], 1.02f, .20f);
    palm(points[2 * RING + 4], .90f, .48f);
    palm(points[2 * RING + 8], 1.12f, .10f);
}

static void backdrop(uint8_t *pixels, int horizon, unsigned frame) {
    for (int y = 0; y < ISLAND_HEIGHT; ++y) {
        unsigned color = y < horizon ? ISLAND_SKY + (unsigned)(15 * y / horizon) :
                         ISLAND_SEA + (unsigned)(15 * (y - horizon) / (ISLAND_HEIGHT - horizon));
        memset(pixels + y * ISLAND_WIDTH, color, ISLAND_WIDTH);
    }
    for (unsigned i = 0; i < 8; ++i) {
        unsigned x = (23 * i + frame / 5) % ISLAND_WIDTH;
        unsigned y = (i * 7 + 4) % (unsigned)(horizon - 2);
        unsigned length = 10 + i;
        if (x + length < ISLAND_WIDTH)
            memset(pixels + y * ISLAND_WIDTH + x, ISLAND_CLOUD, length);
    }
    for (int y = horizon + 4; y < ISLAND_HEIGHT; y += 3) {
        unsigned depth = (unsigned)(y - horizon);
        unsigned x = ((unsigned)y * 97 + frame / 2) % ISLAND_WIDTH;
        unsigned length = depth / 9 + 3;
        if (x + length < ISLAND_WIDTH)
            memset(pixels + y * ISLAND_WIDTH + x, ISLAND_GLINT, length);
    }
}

typedef struct { int x, depth, dx, dz; } Edge;

static Edge edge(Projected a, Projected b, int y) {
    int dy = b.y - a.y;
    int dx = (b.x - a.x) * SUBPIXEL / dy;
    int dz = (b.depth - a.depth) * SUBPIXEL / dy;
    return (Edge){a.x * SUBPIXEL + (y - a.y) * dx,
                  a.depth * SUBPIXEL + (y - a.y) * dz, dx, dz};
}

static void half_triangle(uint8_t *pixels, Projected top, Projected bottom,
                          Projected a, Projected b, uint8_t color) {
    int y = a.y < 0 ? 0 : a.y;
    int end = b.y > ISLAND_HEIGHT ? ISLAND_HEIGHT : b.y;
    if (y >= end) return;
    Edge long_edge = edge(top, bottom, y), short_edge = edge(a, b, y);
    for (; y < end; ++y) {
        Edge left = long_edge, right = short_edge;
        if (left.x > right.x) {
            left = short_edge;
            right = long_edge;
        }
        int first = (left.x + SUBPIXEL - 1) >> 8;
        int end_x = (right.x + SUBPIXEL - 1) >> 8;
        if (first < 0) first = 0;
        if (end_x > ISLAND_WIDTH) end_x = ISLAND_WIDTH;
        if (first < end_x) {
            int dz = (int)(((int64_t)(right.depth - left.depth) * SUBPIXEL) / (right.x - left.x));
            int z = left.depth + (int)(((int64_t)dz * (first * SUBPIXEL - left.x)) >> 8);
            int offset = y * ISLAND_WIDTH + first;
            for (int x = first; x < end_x; ++x, ++offset, z += dz) {
                uint16_t depth = (uint16_t)(z >> 8);
                if (depth > depth_buffer[offset]) {
                    depth_buffer[offset] = depth;
                    pixels[offset] = color;
                }
            }
        }
        long_edge.x += long_edge.dx;
        long_edge.depth += long_edge.dz;
        short_edge.x += short_edge.dx;
        short_edge.depth += short_edge.dz;
    }
}

static void rasterize(uint8_t *pixels, Projected a, Projected b, Projected c, uint8_t color) {
    if (a.y > b.y) { Projected t = a; a = b; b = t; }
    if (b.y > c.y) { Projected t = b; b = c; c = t; }
    if (a.y > b.y) { Projected t = a; a = b; b = t; }
    half_triangle(pixels, a, c, a, b, color);
    half_triangle(pixels, a, c, b, c, color);
}

void island_render(uint8_t *pixels, unsigned frame) {
    float angle = (frame & 511) * (6.2831853f / 512);
    float s = sinf(angle), c = cosf(angle);
    const float radius = 7.65f;
    float height = 2.14f + .31f * sinf(2 * angle);
    float distance = sqrtf(radius * radius + height * height);
    float down = height / distance, forward = radius / distance;
    const float focal = 121.0f;
    int horizon = (int)(61.0f - focal * down / forward);
    backdrop(pixels, horizon, frame);
    memset(depth_buffer, 0, sizeof depth_buffer);

    for (unsigned i = 0; i < point_count; ++i) {
        Point p = points[i];
        float radial = p.x * s + p.z * c;
        float y = p.y - .67f;
        float inv = 1.0f / (distance - forward * radial - down * y);
        projected[i] = (Projected){(int)(80.0f + focal * (p.x * c - p.z * s) * inv),
                                   (int)(61.0f - focal * (forward * y - down * radial) * inv),
                                   (int)(65535.0f * inv)};
    }
    float light_x = .50f * cosf(2 * angle + .6f);
    float light_z = .50f * sinf(2 * angle + .6f);
    for (unsigned i = 0; i < face_count; ++i) {
        const Face *face = &faces[i];
        Point n = face->normal;
        float light = n.x * light_x + n.y * .86f + n.z * light_z;
        int shade = (int)(light * 4.0f + 3.0f);
        if (shade < 0) shade = 0;
        if (shade > 7) shade = 7;
        rasterize(pixels, projected[face->a], projected[face->b], projected[face->c],
                  (uint8_t)(face->material + shade));
    }
}
