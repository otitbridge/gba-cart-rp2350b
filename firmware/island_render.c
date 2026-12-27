#include <math.h>
#include <stdint.h>
#include <string.h>
#include "pico/assert.h"
#include "island_protocol.h"
#include "island_render.h"

enum {
    RING = 12, TERRAIN_RINGS = 4, SUBDIVISIONS = 4,
    DENSE_RING = RING * SUBDIVISIONS, DENSE_ROWS = TERRAIN_RINGS * SUBDIVISIONS,
    ISLAND_PROPS_POINTS = 142, BOAT_POINTS = 28,
    MAX_POINTS = DENSE_RING * DENSE_ROWS + 1 + ISLAND_PROPS_POINTS + BOAT_POINTS,
    MAX_FACES = ISLAND_DENSE_TRIANGLES + ISLAND_BOAT_TRIANGLES,
    SUBPIXEL = 256, TEXTURE_SIZE = 32,
};

typedef struct { float x, y, z; } Point;
typedef struct { int u, v; } TexCoord;
typedef struct { int x, y, depth; TexCoord uv; } Projected;

typedef struct {
    uint16_t a, b, c;
    uint8_t material;
    Point normal;
} Face;

static Point points[MAX_POINTS];
static Projected projected[MAX_POINTS];
static Face faces[MAX_FACES];
static unsigned point_count, face_count;
static unsigned terrain_faces;
static bool textured_scene;
static unsigned boat_first_point, boat_first_face;
static uint16_t depth_buffer[ISLAND_WIDE_WIDTH * ISLAND_WIDE_HEIGHT];
static int8_t terrain_textures[4][TEXTURE_SIZE * TEXTURE_SIZE];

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

static void sailboat(void) {
    enum { SIDES = 6 };
    static const Point rim[SIDES] = {{0, 0, .84f}, {.28f, 0, .38f}, {.26f, 0, -.43f},
                                     {0, 0, -.66f}, {-.26f, 0, -.43f}, {-.28f, 0, .38f}};
    unsigned bottom = point_count;
    for (unsigned j = 0; j < SIDES; ++j)
        vertex(rim[j].x * .68f, .04f, rim[j].z * .86f);
    unsigned top = point_count;
    for (unsigned j = 0; j < SIDES; ++j)
        vertex(rim[j].x, .23f, rim[j].z);
    unsigned deck = vertex(0, .235f, 0);
    for (unsigned j = 0; j < SIDES; ++j) {
        unsigned next = (j + 1) % SIDES;
        quad(bottom + j, bottom + next, top + next, top + j, ISLAND_RED);
        triangle(top + j, top + next, deck, ISLAND_BARK);
    }
    unsigned mast = vertex(-.025f, .23f, .13f);
    vertex(.025f, .23f, .13f);
    vertex(.025f, 1.54f, .13f);
    vertex(-.025f, 1.54f, .13f);
    quad(mast, mast + 1, mast + 2, mast + 3, ISLAND_BARK);
    mast = vertex(0, .23f, .105f);
    vertex(0, .23f, .155f);
    vertex(0, 1.54f, .155f);
    vertex(0, 1.54f, .105f);
    quad(mast, mast + 1, mast + 2, mast + 3, ISLAND_BARK);
    unsigned head = vertex(0, 1.50f, .12f);
    unsigned tack = vertex(0, .48f, .12f);
    unsigned stripe = vertex(.15f, .46f, -.29f);
    unsigned clew = vertex(.38f, .42f, -.67f);
    triangle(head, tack, stripe, ISLAND_SAIL);
    triangle(head, stripe, clew, ISLAND_RED);
    unsigned jib = vertex(0, 1.24f, .17f);
    vertex(.04f, .29f, .76f);
    vertex(.18f, .43f, .25f);
    triangle(jib, jib + 1, jib + 2, ISLAND_SAIL);
}

static Point coastline_vertex(unsigned row, unsigned j) {
    static const float coastline[RING] = {1.04f, .93f, 1.05f, .90f, 1.05f, 1.12f,
                                          .99f, .91f, 1.10f, 1.15f, .98f, .88f};
    static const float foothill[RING] = {.24f, .37f, .48f, .46f, .30f, .54f,
                                         .65f, .31f, .43f, .58f, .35f, .38f};
    static const float shoulder[RING] = {1.13f, .83f, .93f, 1.25f, 1.39f, 1.08f,
                                         .89f, 1.07f, 1.04f, .83f, .91f, .89f};
    static const float radii[] = {3.53f, 3.09f, 2.43f, 1.32f};
    float angle = (j + (row == 3 ? .38f : 0.0f)) * (6.2831853f / RING);
    float radius = radii[row] * coastline[j];
    float y = row == 0 ? -.07f : row == 1 ? .03f : row == 2 ? foothill[j] : shoulder[j];
    return (Point){sinf(angle) * radius + (row == 3 ? .28f : 0.0f), y,
                   cosf(angle) * radius * .86f - (row == 3 ? .22f : 0.0f)};
}

static const Point summit = {.50f, 1.80f, -.38f};

static void coarse_terrain(void) {
    for (unsigned row = 0; row < TERRAIN_RINGS; ++row) {
        for (unsigned j = 0; j < RING; ++j) {
            Point p = coastline_vertex(row, j);
            vertex(p.x, p.y, p.z);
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
    unsigned peak = vertex(summit.x, summit.y, summit.z);
    for (unsigned j = 0; j < RING; ++j)
        triangle(3 * RING + j, 3 * RING + (j + 1) % RING, peak,
                 j % 4 == 0 ? ISLAND_GRASS : ISLAND_ROCK);
}

static Point blend(Point a, Point b, float t) {
    return (Point){a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

static unsigned terrain_noise(unsigned row, unsigned column) {
    uint32_t n = (row + 1) * 0x9e3779b1u ^ (column + 1) * 0x85ebca6bu;
    n ^= n >> 15;
    n *= 0xc2b2ae35u;
    return n ^ (n >> 16);
}

static unsigned dense_material(unsigned row, unsigned column) {
    unsigned patch = terrain_noise(row / 2, column / 3) & 7;
    if (row <= 4) return ISLAND_REEF;
    if (row <= 7) return row == 7 && patch >= 2 ? ISLAND_GRASS : ISLAND_SAND;
    if (row >= 12) return patch == 0 ? ISLAND_GRASS : ISLAND_ROCK;
    return patch == 0 ? ISLAND_ROCK : ISLAND_GRASS;
}

static void dense_terrain(void) {
    Point control[TERRAIN_RINGS + 1][RING];
    for (unsigned j = 0; j < RING; ++j) {
        for (unsigned row = 0; row < TERRAIN_RINGS; ++row)
            control[row][j] = coastline_vertex(row, j);
        control[TERRAIN_RINGS][j] = summit;
    }
    for (unsigned row = 0; row < DENSE_ROWS; ++row) {
        unsigned band = row / SUBDIVISIONS;
        float t = (float)(row % SUBDIVISIONS) / SUBDIVISIONS;
        for (unsigned j = 0; j < DENSE_RING; ++j) {
            unsigned sector = j / SUBDIVISIONS, next = (sector + 1) % RING;
            float u = (float)(j % SUBDIVISIONS) / SUBDIVISIONS;
            Point outer = blend(control[band][sector], control[band][next], u);
            Point inner = blend(control[band + 1][sector], control[band + 1][next], u);
            Point p = blend(outer, inner, t);
            if (t != 0.0f || u != 0.0f) {
                unsigned noise = terrain_noise(row, j);
                float relief = band == 0 ? .025f : band == 1 ? .070f : .16f;
                if (band == TERRAIN_RINGS - 1) relief *= 1.0f - t;
                p.y += ((int)(noise & 255) - 128) * (relief / 128.0f);
                float edge = ((int)((noise >> 8) & 63) - 32) * .0013f;
                if (band == TERRAIN_RINGS - 1) edge *= 1.0f - t;
                p.x += p.x * edge;
                p.z += p.z * edge;
            }
            vertex(p.x, p.y, p.z);
        }
        if (row == 0) continue;
        for (unsigned j = 0; j < DENSE_RING; ++j) {
            unsigned next = (j + 1) % DENSE_RING;
            unsigned outer = (row - 1) * DENSE_RING, inner = row * DENSE_RING;
            quad(outer + j, outer + next, inner + next, inner + j, dense_material(row, j));
        }
    }
    unsigned peak = vertex(summit.x, summit.y, summit.z);
    unsigned rim = peak - DENSE_RING;
    for (unsigned j = 0; j < DENSE_RING; ++j)
        triangle(rim + j, rim + (j + 1) % DENSE_RING, peak, ISLAND_ROCK);
}

static void init_textures(void) {
    for (unsigned y = 0; y < TEXTURE_SIZE; ++y) {
        for (unsigned x = 0; x < TEXTURE_SIZE; ++x) {
            unsigned i = y * TEXTURE_SIZE + x;
            unsigned grain = terrain_noise(y, x);
            unsigned patch = terrain_noise(y / 4, x / 4);
            unsigned reef = (x + (y * 3) / 2 + ((y / 4) & 3)) & 7;
            unsigned strata = (y + x / 3 + ((x / 4) & 1)) & 7;
            terrain_textures[0][i] = reef < 2 ? 2 : (grain & 7) == 0 ? -1 : 0;
            terrain_textures[1][i] = (grain & 7) == 0 ? -2 : (grain & 7) >= 6 ? 1 : 0;
            terrain_textures[2][i] = (int)(patch % 5) - 2 + ((grain & 3) == 0);
            terrain_textures[3][i] = strata == 0 ? -2 : strata == 1 ? 2 : (int)(grain % 3) - 1;
        }
    }
}

void island_init(IslandScene scene) {
    bool dense = scene != ISLAND_COARSE;
    textured_scene = scene == ISLAND_TEXTURED || scene == ISLAND_BOAT;
    if (textured_scene) init_textures();
    point_count = face_count = 0;
    if (dense) dense_terrain();
    else coarse_terrain();
    terrain_faces = face_count;
    lighthouse();
    unsigned step = dense ? SUBDIVISIONS : 1;
    unsigned row_width = dense ? DENSE_RING : RING;
    unsigned foothill = 2 * step * row_width;
    palm(points[foothill + 1 * step], 1.02f, .20f);
    palm(points[foothill + 4 * step], .90f, .48f);
    palm(points[foothill + 8 * step], 1.12f, .10f);
    if (dense) hard_assert(face_count == ISLAND_DENSE_TRIANGLES);
    boat_first_point = point_count;
    boat_first_face = face_count;
    if (scene == ISLAND_BOAT) {
        sailboat();
        hard_assert(point_count - boat_first_point == BOAT_POINTS);
        hard_assert(face_count - boat_first_face == ISLAND_BOAT_TRIANGLES);
    }
}

unsigned island_face_count(void) {
    return face_count;
}

static void backdrop(uint8_t *pixels, int width, int height, int horizon, unsigned frame) {
    for (int y = 0; y < height; ++y) {
        unsigned color = y < horizon ? ISLAND_SKY + (unsigned)(15 * y / horizon) :
                         ISLAND_SEA + (unsigned)(15 * (y - horizon) / (height - horizon));
        memset(pixels + y * width, color, width);
    }
    for (unsigned i = 0; i < 8; ++i) {
        unsigned x = (23 * i + frame / 5) % (unsigned)width;
        unsigned y = (i * 7 + 4) % (unsigned)(horizon - 2);
        unsigned length = 10 + i;
        if (x + length < (unsigned)width)
            memset(pixels + y * width + x, ISLAND_CLOUD, length);
    }
    for (int y = horizon + 4; y < height; y += 3) {
        unsigned depth = (unsigned)(y - horizon);
        unsigned x = ((unsigned)y * 97 + frame / 2) % (unsigned)width;
        unsigned length = depth / 9 + 3;
        if (x + length < (unsigned)width)
            memset(pixels + y * width + x, ISLAND_GLINT, length);
    }
}

typedef struct { int x, depth, dx, dz; TexCoord uv, uv_step; } Edge;

static Edge edge(const Projected *a, const Projected *b, int y, bool textured) {
    int dy = b->y - a->y;
    int advance = y - a->y;
    Edge out = {0};
    out.dx = (b->x - a->x) * SUBPIXEL / dy;
    out.dz = (b->depth - a->depth) * SUBPIXEL / dy;
    out.x = a->x * SUBPIXEL + advance * out.dx;
    out.depth = a->depth * SUBPIXEL + advance * out.dz;
    if (textured) {
        out.uv_step.u = (b->uv.u - a->uv.u) * SUBPIXEL / dy;
        out.uv_step.v = (b->uv.v - a->uv.v) * SUBPIXEL / dy;
        out.uv.u = a->uv.u * SUBPIXEL + advance * out.uv_step.u;
        out.uv.v = a->uv.v * SUBPIXEL + advance * out.uv_step.v;
    }
    return out;
}

static int shade_index(int shade) {
    if (shade < 0) return 0;
    if (shade > 7) return 7;
    return shade;
}

static void textured_span(uint8_t *pixels, int offset, int count, int z, int dz,
                          const Edge *left, const Edge *right, int advance,
                          uint8_t color, const int8_t *texture) {
    int span = right->x - left->x;
    int diff_u = right->uv.u - left->uv.u, diff_v = right->uv.v - left->uv.v;
    int u = left->uv.u, v = left->uv.v;
    int du = 0, dv = 0;
    if (count == 1) {
        // A subpixel-wide sliver can have a large gradient. Sample it
        // once without extrapolating a full pixel interval beyond it.
        if (advance) {
            u += (int)((int64_t)diff_u * advance / span);
            v += (int)((int64_t)diff_v * advance / span);
        }
    } else {
        du = (int)((int64_t)diff_u * SUBPIXEL / span);
        dv = (int)((int64_t)diff_v * SUBPIXEL / span);
        u += (int)(((int64_t)du * advance) >> 8);
        v += (int)(((int64_t)dv * advance) >> 8);
    }
    unsigned material = color & ~7u;
    int shade = color & 7;
    for (int i = 0; i < count; ++i, ++offset, z += dz, u += du, v += dv) {
        uint16_t depth = (uint16_t)(z >> 8);
        if (depth > depth_buffer[offset]) {
            // The interpolated coordinates are u/z and v/z. Divide by
            // interpolated inverse depth to sample the world-space tile.
            unsigned tx = (unsigned)(u / z) & (TEXTURE_SIZE - 1);
            unsigned ty = (unsigned)(v / z) & (TEXTURE_SIZE - 1);
            depth_buffer[offset] = depth;
            pixels[offset] = (uint8_t)(material + shade_index(shade + texture[ty * TEXTURE_SIZE + tx]));
        }
    }
}

static void half_triangle(uint8_t *pixels, int width, int height,
                          const Projected *top, const Projected *bottom,
                          const Projected *a, const Projected *b, uint8_t color, const int8_t *texture) {
    int y = a->y < 0 ? 0 : a->y;
    int end = b->y > height ? height : b->y;
    if (y >= end) return;
    Edge long_edge = edge(top, bottom, y, texture != NULL);
    Edge short_edge = edge(a, b, y, texture != NULL);
    for (; y < end; ++y) {
        Edge left = long_edge, right = short_edge;
        if (left.x > right.x) {
            left = short_edge;
            right = long_edge;
        }
        int first = (left.x + SUBPIXEL - 1) >> 8;
        int end_x = (right.x + SUBPIXEL - 1) >> 8;
        if (first < 0) first = 0;
        if (end_x > width) end_x = width;
        if (first < end_x) {
            int advance = first * SUBPIXEL - left.x;
            int dz = (int)(((int64_t)(right.depth - left.depth) * SUBPIXEL) / (right.x - left.x));
            int z = left.depth + (int)(((int64_t)dz * advance) >> 8);
            int offset = y * width + first;
            if (texture) {
                textured_span(pixels, offset, end_x - first, z, dz, &left, &right, advance, color, texture);
            } else {
                for (int x = first; x < end_x; ++x, ++offset, z += dz) {
                    uint16_t depth = (uint16_t)(z >> 8);
                    if (depth > depth_buffer[offset]) {
                        depth_buffer[offset] = depth;
                        pixels[offset] = color;
                    }
                }
            }
        }
        long_edge.x += long_edge.dx;
        long_edge.depth += long_edge.dz;
        short_edge.x += short_edge.dx;
        short_edge.depth += short_edge.dz;
        if (texture) {
            long_edge.uv.u += long_edge.uv_step.u;
            long_edge.uv.v += long_edge.uv_step.v;
            short_edge.uv.u += short_edge.uv_step.u;
            short_edge.uv.v += short_edge.uv_step.v;
        }
    }
}

static void rasterize(uint8_t *pixels, int width, int height,
                      const Projected *a, const Projected *b, const Projected *c,
                      uint8_t color, const int8_t *texture) {
    if (a->y > b->y) { const Projected *t = a; a = b; b = t; }
    if (b->y > c->y) { const Projected *t = b; b = c; c = t; }
    if (a->y > b->y) { const Projected *t = a; a = b; b = t; }
    half_triangle(pixels, width, height, a, c, a, b, color, texture);
    half_triangle(pixels, width, height, a, c, b, c, color, texture);
}

typedef struct {
    float s, c, down, forward, distance, focal, center_x, center_y;
} Camera;

static Projected project_point(Point p, const Camera *camera, bool textured) {
    float radial = p.x * camera->s + p.z * camera->c;
    float y = p.y - .67f;
    float inv = 1.0f / (camera->distance - camera->forward * radial - camera->down * y);
    float inverse_depth = 65535.0f * inv;
    TexCoord uv = {0};
    if (textured) {
        uv.u = (int)((p.x + p.y * .22f + 5.0f) * 15.0f * inverse_depth);
        uv.v = (int)((p.z + p.y * .43f + 5.0f) * 15.0f * inverse_depth);
    }
    return (Projected){(int)(camera->center_x + camera->focal * (p.x * camera->c - p.z * camera->s) * inv),
                       (int)(camera->center_y - camera->focal *
                             (camera->forward * y - camera->down * radial) * inv),
                       (int)inverse_depth, uv};
}

typedef struct { float x, z, bob, forward_x, forward_z; } BoatPose;

static Point boat_offset(Point p, const BoatPose *boat) {
    return (Point){boat->x + p.x * boat->forward_z + p.z * boat->forward_x, p.y + boat->bob,
                   boat->z - p.x * boat->forward_x + p.z * boat->forward_z};
}

static void project_boat(uint8_t *pixels, int width, int height, const Camera *camera,
                         const BoatPose *boat, float light_x, float light_z) {
    Projected shadow[BOAT_POINTS];
    for (unsigned i = 0; i < BOAT_POINTS; ++i) {
        Point p = boat_offset(points[boat_first_point + i], boat);
        projected[boat_first_point + i] = project_point(p, camera, false);
        // Project along the same light direction used for the visible faces.
        float drop = (p.y - .018f) / .86f;
        Point on_water = {p.x - light_x * drop, .018f, p.z - light_z * drop};
        shadow[i] = project_point(on_water, camera, false);
    }
    for (unsigned i = 0; i < 2; ++i) {
        float side = i == 0 ? -1.0f : 1.0f;
        Point a = boat_offset((Point){side * .10f, 0, -.55f}, boat);
        Point b = boat_offset((Point){side * .26f, 0, -1.18f}, boat);
        Point c = boat_offset((Point){side * .64f, 0, -1.85f}, boat);
        a.y = b.y = c.y = .012f;
        Projected tip = project_point(a, camera, false);
        Projected inner = project_point(b, camera, false);
        Projected outer = project_point(c, camera, false);
        rasterize(pixels, width, height, &tip, &inner, &outer, ISLAND_WAKE, NULL);
    }
    for (unsigned i = boat_first_face; i < face_count; ++i) {
        const Face *face = &faces[i];
        rasterize(pixels, width, height, &shadow[face->a - boat_first_point],
                  &shadow[face->b - boat_first_point], &shadow[face->c - boat_first_point],
                  ISLAND_SHADOW, NULL);
    }
}

static inline void draw_face(uint8_t *pixels, int width, int height, unsigned i,
                             Point normal, float light_x, float light_z) {
    const Face *face = &faces[i];
    float light = normal.x * light_x + normal.y * .86f + normal.z * light_z;
    int shade = shade_index((int)(light * 4.0f + 3.0f));
    const int8_t *texture = textured_scene && i < terrain_faces ?
                            terrain_textures[(face->material - ISLAND_REEF) / 8] : NULL;
    rasterize(pixels, width, height, &projected[face->a], &projected[face->b], &projected[face->c],
              (uint8_t)(face->material + shade), texture);
}

void island_render(uint8_t *pixels, unsigned frame, int width, int height, unsigned terrain_eighths) {
    float angle = (frame & 511) * (6.2831853f / 512);
    float s = sinf(angle), c = cosf(angle);
    const float radius = 7.65f;
    float camera_height = 2.14f + .31f * sinf(2 * angle);
    float distance = sqrtf(radius * radius + camera_height * camera_height);
    float down = camera_height / distance, forward = radius / distance;
    float scale = (float)height / ISLAND_HEIGHT;
    float focal = 121.0f * scale, center_y = 61.0f * scale;
    Camera camera = {s, c, down, forward, distance, focal, width * .5f, center_y};
    int horizon = (int)(center_y - focal * down / forward);
    for (unsigned i = 0; i < boat_first_point; ++i)
        projected[i] = project_point(points[i], &camera, textured_scene);
    float light_x = .50f * cosf(2 * angle + .6f);
    float light_z = .50f * sinf(2 * angle + .6f);
    unsigned depth_bytes = (unsigned)(width * height) * sizeof depth_buffer[0];
    if (terrain_eighths) {
        memset(depth_buffer, 0, depth_bytes);
        // The dense mesh has 1,488 terrain faces. Select the same portion
        // from each group of eight so every step adds 186 faces across the mesh.
        for (unsigned group = 0; group < terrain_faces; group += 8) {
            for (unsigned j = 0; j < terrain_eighths && group + j < terrain_faces; ++j) {
                unsigned i = group + j;
                draw_face(pixels, width, height, i, faces[i].normal, light_x, light_z);
            }
        }
    }
    // The final pass overwrites the extra pass and starts with fresh depth.
    backdrop(pixels, width, height, horizon, frame);
    memset(depth_buffer, 0, depth_bytes);
    BoatPose boat = {0};
    if (boat_first_face != face_count) {
        float route = .75f + (frame & 1023) * (6.2831853f / 1024);
        float across = sinf(route), along = cosf(route);
        boat = (BoatPose){4.43f * across, 4.43f * along, .022f * sinf(5 * route), along, -across};
        project_boat(pixels, width, height, &camera, &boat, light_x, light_z);
    }
    for (unsigned i = 0; i < face_count; ++i) {
        const Face *face = &faces[i];
        Point n = face->normal;
        if (i >= boat_first_face) {
            float x = n.x * boat.forward_z + n.z * boat.forward_x;
            n.z = n.z * boat.forward_z - n.x * boat.forward_x;
            n.x = x;
        }
        draw_face(pixels, width, height, i, n, light_x, light_z);
    }
}
