// COMET RAIN: an original vertical shooter for the WeAct cartridge ROM slot.
// Mode 0 with a scrolling star layer (BG0), a text layer (BG1) and sprites.
// Sound uses the PSG: square 2 plays the tune, the wave channel the bass,
// square 1 the shot and hit effects, noise the explosions.
// Controls: D-pad move, A or B fire, START begin / pause.
#include <stdint.h>
#include "assets.h"

#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))
#define DISPCNT     REG16(0x04000000)
#define DISPSTAT    REG16(0x04000004)
#define BG0CNT      REG16(0x04000008)
#define BG1CNT      REG16(0x0400000a)
#define BG0VOFS     REG16(0x04000012)
#define SOUND1CNT_L REG16(0x04000060)
#define SOUND1CNT_H REG16(0x04000062)
#define SOUND1CNT_X REG16(0x04000064)
#define SOUND2CNT_L REG16(0x04000068)
#define SOUND2CNT_H REG16(0x0400006c)
#define SOUND3CNT_L REG16(0x04000070)
#define SOUND3CNT_H REG16(0x04000072)
#define SOUND3CNT_X REG16(0x04000074)
#define SOUND4CNT_L REG16(0x04000078)
#define SOUND4CNT_H REG16(0x0400007c)
#define SOUNDCNT_L  REG16(0x04000080)
#define SOUNDCNT_H  REG16(0x04000082)
#define SOUNDCNT_X  REG16(0x04000084)
#define WAVE_RAM    ((volatile uint16_t *)0x04000090)
#define DMA3SAD     REG32(0x040000d4)
#define DMA3DAD     REG32(0x040000d8)
#define DMA3CNT     REG32(0x040000dc)
#define KEYINPUT    REG16(0x04000130)
#define IE          REG16(0x04000200)
#define WAITCNT     REG16(0x04000204)
#define IME         REG16(0x04000208)
#define IRQ_VECTOR  REG32(0x03007ffc)
#define PAL_BG      ((volatile uint16_t *)0x05000000)
#define PAL_OBJ     ((volatile uint16_t *)0x05000200)
#define BG_TILES    ((volatile uint32_t *)0x06000000)
#define MAP_STARS   ((volatile uint16_t *)0x0600e000)  // screen block 28
#define MAP_TEXT    ((volatile uint16_t *)0x0600f000)  // screen block 30
#define OBJ_TILES   ((volatile uint32_t *)0x06010000)
#define OAM         ((volatile uint32_t *)0x07000000)

enum { KEY_A = 1, KEY_B = 2, KEY_START = 8, KEY_RIGHT = 16, KEY_LEFT = 32, KEY_UP = 64, KEY_DOWN = 128 };
enum { PAL_WHITE = 1, PAL_YELLOW = 2 };
enum { MAX_BULLETS = 6, MAX_METEORS = 10, MAX_BOOMS = 6 };
enum { TITLE, PLAY, PAUSE, OVER };

extern void irq_handler(void);

static void vblank_wait(void) {
    __asm__ volatile("swi 0x05" ::: "r0", "r1", "r2", "r3", "memory");
}

static void dma32(const void *src, volatile void *dst, uint32_t words) {
    DMA3SAD = (uint32_t)src;
    DMA3DAD = (uint32_t)dst;
    DMA3CNT = 0x84000000u | words;  // 32-bit units, both addresses increment
}

static uint32_t seed = 0x2468ace1;
static uint32_t rnd(uint32_t n) {  // 0 .. n-1
    seed = seed * 1664525u + 1013904223u;
    return ((seed >> 16) * n) >> 16;
}

// ---- text layer ----
static void text(int col, int row, const char *s, int pal) {
    for (; *s; ++s) MAP_TEXT[row * 32 + col++] = (uint16_t)*s | (uint16_t)(pal << 12);
}

static void number(int col, int row, uint32_t value, int digits, int pal) {
    char buf[8];
    for (int i = digits - 1; i >= 0; --i) {
        buf[i] = (char)('0' + value % 10);
        value /= 10;
    }
    buf[digits] = 0;
    text(col, row, buf, pal);
}

static void clear_text(void) {
    for (int i = 0; i < 32 * 32; ++i) MAP_TEXT[i] = 0;
}

// ---- sprites: a shadow OAM copied by DMA during VBlank ----
static uint16_t oam[128 * 4] __attribute__((aligned(4)));
static int sprites;

static void sprite(int x, int y, int tile, int pal, int big) {
    if (sprites >= 128) return;
    uint16_t *o = &oam[4 * sprites++];
    o[0] = (uint16_t)(y & 0xff);                                // square, 4bpp
    o[1] = (uint16_t)((x & 0x1ff) | (big ? 0x4000 : 0));        // 16x16 or 8x8
    o[2] = (uint16_t)(tile | (1 << 10) | (pal << 12));          // priority 1
}

static void finish_sprites(void) {
    for (int i = sprites; i < 128; ++i) oam[4 * i] = 0x0200;   // hidden
}

// ---- sound ----
static int music_step, music_timer, music_on;

static void sound_init(void) {
    SOUNDCNT_X = 0x0080;  // master enable first
    SOUNDCNT_L = 0xff77;  // all four PSG channels, both sides, full volume
    SOUNDCNT_H = 0x0002;  // PSG at 100 %
    SOUND3CNT_L = 0x0000; // play bank 0, so writes go to bank 1
    for (int i = 0; i < 8; ++i) {  // a 32-step triangle wave
        int s0 = 4 * i, s1 = s0 + 1, s2 = s0 + 2, s3 = s0 + 3;
        int t[4] = {s0, s1, s2, s3};
        for (int k = 0; k < 4; ++k) t[k] = t[k] < 16 ? t[k] : 31 - t[k];
        WAVE_RAM[i] = (uint16_t)((t[0] << 4) | t[1] | (t[2] << 12) | (t[3] << 8));
    }
    SOUND3CNT_L = 0x00c0; // play bank 1, enable
}

static void music_tick(void) {
    if (!music_on) return;
    if (music_timer-- > 0) return;
    music_timer = 7;  // one step = 8 frames
    uint16_t lead = music_lead[music_step];
    if (lead) {
        SOUND2CNT_L = 0x6280;           // 50 % duty, volume 6, decay
        SOUND2CNT_H = (uint16_t)(0x8000 | lead);
    }
    if ((music_step & 3) == 0) {
        SOUND3CNT_H = 0x4000;           // 50 % volume
        SOUND3CNT_X = (uint16_t)(0x8000 | music_bass[music_step >> 2]);
    }
    music_step = (music_step + 1) & 31;
}

static void music(int on) {
    music_on = on;
    music_step = 0;
    music_timer = 0;
    if (!on) {
        SOUND2CNT_L = 0;
        SOUND2CNT_H = 0x8000;
        SOUND3CNT_H = 0;
    }
}

static void sfx_shot(void) {
    SOUND1CNT_L = 0x002a;  // sweep down
    SOUND1CNT_H = 0xa180;
    SOUND1CNT_X = 0x8000 | 1900;
}

static void sfx_boom(int big) {
    SOUND4CNT_L = big ? 0xf400 : 0xc300;
    SOUND4CNT_H = (uint16_t)(0x8000 | (big ? 0x72 : 0x52));
}

static void sfx_hit(void) {
    SOUND1CNT_L = 0x0073;  // sweep up
    SOUND1CNT_H = 0xf380;
    SOUND1CNT_X = 0x8000 | 1100;
}

static void sfx_blip(void) {
    SOUND1CNT_L = 0x0000;
    SOUND1CNT_H = 0x8180;
    SOUND1CNT_X = 0x8000 | 1840;
}

// ---- game ----
typedef struct { int x, y, vx, vy, hp, points, on; } Meteor;  // 1/16 pixel units
typedef struct { int x, y, on; } Bullet;              // pixels
typedef struct { int x, y, t; } Boom;                 // t > 0 while shown

static Meteor meteors[MAX_METEORS];
static Bullet bullets[MAX_BULLETS];
static Boom booms[MAX_BOOMS];
static int state, ship_x, ship_y, lives, invuln, cooldown, spawn, frame, wait;
static uint32_t score, hi_score, shown_score = 0xffffffff;
static int shown_lives = -1;

static int level(void) {
    int l = 1 + (int)(score / 300);
    return l > 9 ? 9 : l;
}

static void add_boom(int x, int y) {
    for (int i = 0; i < MAX_BOOMS; ++i)
        if (!booms[i].t) {
            booms[i] = (Boom){x, y, 15};
            return;
        }
}

static void draw_hud(void) {
    if (score != shown_score) {
        number(7, 0, score, 5, PAL_WHITE);
        if (score > hi_score) hi_score = score;
        number(17, 0, hi_score, 5, PAL_WHITE);
        shown_score = score;
    }
    if (lives != shown_lives) {
        number(29, 0, (uint32_t)lives, 1, PAL_YELLOW);
        shown_lives = lives;
    }
}

static void enter_title(void) {
    state = TITLE;
    for (int i = 0; i < MAX_METEORS; ++i) meteors[i].on = 0;
    for (int i = 0; i < MAX_BULLETS; ++i) bullets[i].on = 0;
    clear_text();
    text(10, 6, "COMET RAIN", PAL_YELLOW);
    text(12, 14, "HI", PAL_WHITE);
    number(15, 14, hi_score, 5, PAL_WHITE);
    text(7, 17, "DPAD MOVE  A FIRE", PAL_WHITE);
    music(1);
}

static void start_game(void) {
    state = PLAY;
    for (int i = 0; i < MAX_METEORS; ++i) meteors[i].on = 0;
    for (int i = 0; i < MAX_BULLETS; ++i) bullets[i].on = 0;
    for (int i = 0; i < MAX_BOOMS; ++i) booms[i].t = 0;
    ship_x = 112;
    ship_y = 136;
    lives = 3;
    invuln = 60;
    cooldown = 0;
    spawn = 40;
    score = 0;
    shown_score = 0xffffffff;
    shown_lives = -1;
    clear_text();
    text(1, 0, "SCORE", PAL_WHITE);
    text(14, 0, "HI", PAL_WHITE);
    text(24, 0, "SHIP", PAL_WHITE);
    draw_hud();
    sfx_blip();
}

static void enter_over(void) {
    state = OVER;
    wait = 60;
    text(10, 9, "GAME OVER", PAL_YELLOW);
    music(0);
}

static void update_play(uint16_t held, uint16_t pressed) {
    if (pressed & KEY_START) {
        state = PAUSE;
        text(12, 9, "PAUSE", PAL_YELLOW);
        music_on = 0;
        return;
    }
    // ship
    if (held & KEY_LEFT) ship_x -= 2;
    if (held & KEY_RIGHT) ship_x += 2;
    if (held & KEY_UP) ship_y -= 2;
    if (held & KEY_DOWN) ship_y += 2;
    if (ship_x < 0) ship_x = 0;
    if (ship_x > 224) ship_x = 224;
    if (ship_y < 80) ship_y = 80;
    if (ship_y > 144) ship_y = 144;
    if (invuln) --invuln;
    if (cooldown) --cooldown;
    if ((held & (KEY_A | KEY_B)) && !cooldown) {
        for (int i = 0; i < MAX_BULLETS; ++i)
            if (!bullets[i].on) {
                bullets[i] = (Bullet){ship_x + 4, ship_y - 6, 1};
                cooldown = 8;
                sfx_shot();
                break;
            }
    }
    for (int i = 0; i < MAX_BULLETS; ++i)
        if (bullets[i].on && (bullets[i].y -= 5) < -8) bullets[i].on = 0;

    // meteors
    int lv = level();
    if (--spawn <= 0) {
        spawn = 48 - 4 * lv + (int)rnd(20);
        for (int i = 0; i < MAX_METEORS; ++i)
            if (!meteors[i].on) {
                int icy = rnd(5) == 0;
                meteors[i] = (Meteor){(int)rnd(225) << 4, -256, (int)rnd(17) - 8,
                                      14 + 3 * lv + (int)rnd(12), icy ? 2 : 1, icy ? 25 : 10, 1};
                break;
            }
    }
    for (int i = 0; i < MAX_METEORS; ++i) {
        Meteor *m = &meteors[i];
        if (!m->on) continue;
        m->x += m->vx;
        m->y += m->vy;
        if (m->x < 0 || m->x > (224 << 4)) m->vx = -m->vx;
        int mx = m->x >> 4, my = m->y >> 4;
        if (my > 160) {
            m->on = 0;
            continue;
        }
        for (int b = 0; b < MAX_BULLETS; ++b) {
            Bullet *s = &bullets[b];
            if (s->on && s->x + 5 > mx + 2 && s->x + 3 < mx + 14 && s->y + 6 > my + 2 && s->y < my + 14) {
                s->on = 0;
                if (--m->hp == 0) {
                    m->on = 0;
                    score += (uint32_t)m->points;
                    add_boom(mx, my);
                    sfx_boom(0);
                } else {
                    sfx_blip();
                }
                break;
            }
        }
        if (m->on && !invuln && mx + 13 > ship_x + 3 && mx + 3 < ship_x + 13 && my + 13 > ship_y + 4 && my + 3 < ship_y + 14) {
            m->on = 0;
            add_boom(ship_x, ship_y);
            sfx_boom(1);
            sfx_hit();
            invuln = 90;
            if (--lives == 0) {
                draw_hud();
                enter_over();
                return;
            }
        }
    }
    draw_hud();
}

static void draw_objects(void) {
    sprites = 0;
    if (state == PLAY || state == PAUSE)
        if (!(invuln & 4)) sprite(ship_x, ship_y, OBJ_SHIP, 0, 1);
    for (int i = 0; i < MAX_BULLETS; ++i)
        if (bullets[i].on) sprite(bullets[i].x, bullets[i].y, OBJ_BULLET, 0, 0);
    for (int i = 0; i < MAX_METEORS; ++i)
        if (meteors[i].on) sprite(meteors[i].x >> 4, meteors[i].y >> 4, OBJ_METEOR, meteors[i].hp == 2 ? 3 : 1, 1);
    for (int i = 0; i < MAX_BOOMS; ++i)
        if (booms[i].t) {
            sprite(booms[i].x, booms[i].y, OBJ_BOOM + 4 * ((15 - booms[i].t) / 5), 2, 1);
            if (state != PAUSE) --booms[i].t;
        }
    finish_sprites();
}

int main(void) {
    WAITCNT = 0x4317;  // WS0 3/1, prefetch, as most games set it
    DISPCNT = 0x0080;  // forced blank while loading

    dma32(bg_tiles, BG_TILES, sizeof bg_tiles / 4);
    dma32(obj_tiles, OBJ_TILES, sizeof obj_tiles / 4);
    for (unsigned i = 0; i < sizeof bg_palette / 2; ++i) PAL_BG[i] = bg_palette[i];
    for (unsigned i = 0; i < sizeof obj_palette / 2; ++i) PAL_OBJ[i] = obj_palette[i];
    for (int i = 0; i < 32 * 32; ++i) {
        uint32_t r = rnd(24);
        MAP_STARS[i] = (uint16_t)(r < 3 ? r + 1 : 0);
    }
    clear_text();
    finish_sprites();
    dma32(oam, OAM, sizeof oam / 4);

    BG0CNT = (28 << 8) | 3;  // stars: screen block 28, lowest priority
    BG1CNT = (30 << 8) | 0;  // text: screen block 30, top priority
    DISPCNT = 0x1340;        // mode 0, BG0, BG1, OBJ, 1D sprite tiles

    sound_init();
    IRQ_VECTOR = (uint32_t)irq_handler;
    DISPSTAT = 1 << 3;  // VBlank IRQ
    IE = 1;
    IME = 1;

    enter_title();
    uint16_t prev = 0;
    for (;;) {
        vblank_wait();
        dma32(oam, OAM, sizeof oam / 4);
        BG0VOFS = (uint16_t)(-(frame >> 1));
        ++frame;
        music_tick();

        uint16_t held = (uint16_t)(~KEYINPUT & 0x03ff), pressed = held & (uint16_t)~prev;
        prev = held;
        switch (state) {
        case TITLE:
            text(9, 10, (frame & 32) ? "PRESS START" : "           ", PAL_WHITE);
            if (pressed & KEY_START) {
                rnd(frame);  // mix the start time into the random sequence
                start_game();
            }
            break;
        case PLAY:
            update_play(held, pressed);
            break;
        case PAUSE:
            if (pressed & KEY_START) {
                state = PLAY;
                text(12, 9, "     ", PAL_WHITE);
                music_on = 1;
            }
            break;
        case OVER:
            if (wait) --wait;
            text(9, 12, (frame & 32) ? "PRESS START" : "           ", PAL_WHITE);
            if (!wait && (pressed & KEY_START)) enter_title();
            break;
        }
        draw_objects();
    }
}
