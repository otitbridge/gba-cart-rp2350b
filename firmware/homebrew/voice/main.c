#include <stdbool.h>
#include "voice.h"
#include "greeting.h"
#include "font.inc"

#define R16(a) (*(volatile uint16_t *)(a))
#define R32(a) (*(volatile uint32_t *)(a))
#define CART 0x08000000u
#define VRAM ((volatile uint16_t *)0x06000000)
#define REPORT ((const volatile VoiceReport *)(CART + VOICE_STATUS))
#define SAVE_REPORT ((const volatile VoiceSaveReport *)(CART + VOICE_SAVE_STATUS))
#define AUDIO ((int8_t *)0x02000000)
#define IWRAM __attribute__((section(".iwram"),noinline))
#define K(ch) ((ch) - 0x3040)
#define RGB(r,g,b) ((r) | ((g)<<5) | ((b)<<10))

enum { A=1,B=2,SELECT=4,START=8,RIGHT=16,LEFT=32,UP=64,DOWN=128,R=256,L=512 };
enum { BG=RGB(24,26,17), PAPER=RGB(27,29,20), INK=RGB(5,8,5),
       LIGHT=RGB(18,22,13), ACCENT=RGB(8,13,7), WHITE=RGB(30,31,23) };

static uint8_t text[VOICE_MAX_TEXT];
static unsigned length, row, col, page, ticket, errors, last_ms;
enum { MENU = 6, SAVING, SAVED, LOADED, NO_SAVE, SAVE_ERROR, SAVE_UNAVAILABLE };
static unsigned menu_item;
static const uint8_t keys[2][5][10] = {
    {
        {K(U'あ'),K(U'か'),K(U'さ'),K(U'た'),K(U'な'),K(U'は'),K(U'ま'),K(U'や'),K(U'ら'),K(U'わ')},
        {K(U'い'),K(U'き'),K(U'し'),K(U'ち'),K(U'に'),K(U'ひ'),K(U'み'),K(U'ゆ'),K(U'り'),K(U'を')},
        {K(U'う'),K(U'く'),K(U'す'),K(U'つ'),K(U'ぬ'),K(U'ふ'),K(U'む'),K(U'よ'),K(U'る'),K(U'ん')},
        {K(U'え'),K(U'け'),K(U'せ'),K(U'て'),K(U'ね'),K(U'へ'),K(U'め'),88,K(U'れ'),87},
        {K(U'お'),K(U'こ'),K(U'そ'),K(U'と'),K(U'の'),K(U'ほ'),K(U'も'),90,K(U'ろ'),89},
    },
    {
        {K(U'ぁ'),K(U'が'),K(U'ざ'),K(U'だ'),K(U'ば'),K(U'ぱ'),K(U'ゃ'),0,0,0},
        {K(U'ぃ'),K(U'ぎ'),K(U'じ'),K(U'ぢ'),K(U'び'),K(U'ぴ'),K(U'ゅ'),0,0,0},
        {K(U'ぅ'),K(U'ぐ'),K(U'ず'),K(U'づ'),K(U'ぶ'),K(U'ぷ'),K(U'ょ'),0,0,0},
        {K(U'ぇ'),K(U'げ'),K(U'ぜ'),K(U'で'),K(U'べ'),K(U'ぺ'),K(U'っ'),88,K(U'ゔ'),87},
        {K(U'ぉ'),K(U'ご'),K(U'ぞ'),K(U'ど'),K(U'ぼ'),K(U'ぽ'),K(U'ゎ'),90,0,89},
    },
};
static void rect(unsigned x,unsigned y,unsigned w,unsigned h,unsigned color) {
    for (unsigned j=y;j<y+h;++j)
        for (unsigned i=x;i<x+w;++i) VRAM[j*240+i]=color;
}
static void kana(unsigned x,unsigned y,unsigned index,unsigned color,bool small) {
    if (!index) return;
    unsigned size=small?11:12;
    for (unsigned j=0;j<12;++j) {
        unsigned bits=voice_font[index-1][j];
        for (unsigned i=0;i<size;++i)
            if (bits & (1u << i)) VRAM[(y+j)*240+x+i]=color;
    }
}
static const uint8_t glyphs[][5] = {
    {7,5,5,5,7},{2,6,2,2,7},{7,1,7,4,7},{7,1,7,1,7},{5,5,7,1,1},
    {7,4,7,1,7},{7,4,7,5,7},{7,1,2,2,2},{7,5,7,5,7},{7,5,7,1,7},
    {2,5,7,5,5},{6,5,6,5,6},{7,4,4,4,7},{6,5,5,5,6},{7,4,6,4,7},
    {7,4,6,4,4},{7,4,5,5,7},{5,5,7,5,5},{7,2,2,2,7},{1,1,1,5,7},
    {5,5,6,5,5},{4,4,4,4,7},{5,7,7,5,5},{5,7,7,7,5},{7,5,5,5,7},
    {7,5,7,4,4},{7,5,5,7,1},{6,5,6,5,5},{7,4,7,1,7},{7,2,2,2,2},
    {5,5,5,5,7},{5,5,5,5,2},{5,5,7,7,5},{5,5,2,5,5},{5,5,2,2,2},
    {7,1,2,4,7}
};
static void label(unsigned x,unsigned y,const char *s,unsigned color) {
    for (;*s;++s,x+=5) {
        char c=*s;
        if (c==' ') continue;
        if (c=='-') { rect(x,y+2,3,1,color); continue; }
        if (c==':') { rect(x+1,y+1,1,1,color); rect(x+1,y+3,1,1,color); continue; }
        unsigned index=c<='9'?(unsigned)(c-'0'):(unsigned)(c-'A'+10);
        if (index>=36) continue;
        for (unsigned j=0;j<5;++j)
            for (unsigned i=0;i<3;++i)
                if (glyphs[index][j] & (4>>i)) VRAM[(y+j)*240+x+i]=color;
    }
}
static void number(unsigned x,unsigned y,unsigned n,unsigned count,unsigned color) {
    char str[7]={0};
    while (count) { str[--count]='0'+n%10;n/=10; }
    label(x,y,str,color);
}
static void vblank(void) {
    // Read the LCD state directly. No BIOS IRQ handler is needed.
    while (R16(0x04000004) & 1) {}
    while (!(R16(0x04000004) & 1)) {}
}
static IWRAM void command(unsigned offset) {
    (void)R16(CART + offset);
}
static IWRAM bool stage_text(void) {
    for (unsigned i=0;i<length;++i) {
        unsigned offset=VOICE_INPUT+(i*128+text[i])*4;
        // Reissue only if the observer has not yet latched this character.
        for (unsigned attempt=0;attempt<12;++attempt) {
            command(offset);
            for (unsigned delay=0;delay<10;++delay)
                if (REPORT->text[i]==text[i]) goto received;
        }
        return false;
received:;
    }
    return true;
}
static void start_audio(unsigned count) {
    volatile int8_t *pad = AUDIO + count;
    for (unsigned i=0;i<512;++i) pad[i]=0;
    R16(0x04000084)=0x80;
    R16(0x04000082)=0x0b04; // FIFO A, both speakers, timer 0, reset, full volume
    R32(0x040000bc)=(uintptr_t)AUDIO;
    R32(0x040000c0)=0x040000a0;
    R32(0x040000c4)=0xb6400000; // FIFO-triggered, 32-bit, repeated, fixed destination
    R32(0x04000104)=0x00840000; // count timer 0 overflows
    R32(0x04000100)=0x00800000 | (65536u - 16777216u / VOICE_RATE);
}
static void stop_audio(void) {
    R16(0x04000102)=0;
    R16(0x04000106)=0;
    R16(0x040000c6)=0;
    R16(0x04000082)=0x0800;
}

static void load_greeting(void) {
    length = sizeof voice_greeting;
    for (unsigned i = 0; i < length; ++i) text[i] = voice_greeting[i];
    row = col = page = 0;
}

static bool load_saved_text(void) {
    if (SAVE_REPORT->magic != VOICE_SAVE_MAGIC || !SAVE_REPORT->has_save) return false;
    unsigned count = SAVE_REPORT->length;
    if (count > VOICE_MAX_TEXT) return false;
    uint8_t saved[VOICE_MAX_TEXT];
    for (unsigned i = 0; i < count; ++i) {
        saved[i] = SAVE_REPORT->text[i];
        if (saved[i] == 0 || saved[i] > 90) return false;
    }
    for (unsigned i = 0; i < count; ++i) text[i] = saved[i];
    length = count;
    return true;
}

static void show(unsigned state) {
    rect(0,0,240,160,BG);
    rect(0,0,240,37,PAPER);
    for (unsigned i=0;i<length;++i) kana(6+i%20*11,3+i/20*15,text[i],INK,true);
    rect(6,38,228,1,ACCENT);
    label(7,44,"V3",ACCENT);
    const char *status=state==1?"GENERATING":state==2?"PLAYING":state==3?"CHECK ROM":
                       state==4?"ERROR":state==5?"STOPPED":state==MENU?"TEXT MENU":
                       state==SAVING?"SAVING":state==SAVED?"SAVED":state==LOADED?"LOADED":
                       state==NO_SAVE?"NO SAVED TEXT":state==SAVE_ERROR?"SAVE ERROR":
                       state==SAVE_UNAVAILABLE?"UPDATE FIRMWARE":"START TO SPEAK";
    label(41,44,status,INK);
    if (last_ms) {
        number(158,44,last_ms,4,INK);
        label(179,44,"MS",INK);
    }
    label(198,44,"ERR",INK);
    number(216,44,errors,3,INK);
    rect(6,53,228,1,ACCENT);
    if (state == MENU) {
        static const char *const items[] = {"SAVE TEXT", "LOAD TEXT", "RESET TO GREETING"};
        for (unsigned i = 0; i < 3; ++i) {
            unsigned y = 58 + 25 * i;
            bool selected = i == menu_item;
            rect(40,y,160,19,selected?ACCENT:PAPER);
            label(55,y+7,items[i],selected?WHITE:INK);
        }
    } else for (unsigned y=0;y<5;++y)
        for (unsigned x=0;x<10;++x) {
            unsigned lx=7+x*23, ly=56+y*17;
            bool selected=x==col && y==row;
            if (selected) rect(lx,ly,20,16,ACCENT);
            else rect(lx,ly+15,20,1,LIGHT);
            kana(lx+4,ly+2,keys[page][y][x],selected?WHITE:INK,false);
        }
    rect(0,144,240,16,ACCENT);
    label(7,150,state == MENU ? "UP DOWN  A SELECT  B BACK" :
          "A ADD  B BACK  R KANA  L CLEAR  SEL MENU",WHITE);
}
int main(void) {
    R16(0x04000204)=0x4317;
    R16(0x04000208)=0;       // Poll VBlank without entering the BIOS IRQ handler.
    R16(0x04000200)=0;
    R16(0x04000202)=0x3fff;
    R16(0x04000004)=0;
    R16(0x04000000)=0x0483; // Forced blank during the first full redraw.
    unsigned previous=0,state=0,ticks=0,count=0,frames=0;
    bool dirty=false, muted=false;
    load_greeting();
    bool restored = load_saved_text();
    state = restored ? LOADED : 0;
    show(state);
    R16(0x04000000)=0x0403;
    for (;;) {
        vblank();
        unsigned pressed=~R16(0x04000130)&1023u;
        unsigned hit=pressed&~previous;
        previous=pressed;
        if (state == SAVING) {
            if (SAVE_REPORT->ticket == ticket && SAVE_REPORT->state >= VOICE_SAVE_DONE) {
                state = SAVE_REPORT->state == VOICE_SAVE_DONE ? SAVED : SAVE_ERROR;
                if (state == SAVE_ERROR) ++errors;
                dirty = true;
            } else if (++ticks > 360) {
                ++errors;
                state = SAVE_ERROR;
                dirty = true;
            } else if (SAVE_REPORT->ticket != ticket) {
                command(VOICE_SAVE + (ticket * 32 + length) * 4);
            }
        } else if (state == MENU) {
            if (hit & UP) menu_item = (menu_item + 2) % 3;
            if (hit & DOWN) menu_item = (menu_item + 1) % 3;
            if (hit & (B | SELECT)) state = 0;
            else if (hit & A) {
                if (menu_item == 2) {
                    load_greeting();
                    state = 0;
                } else if (SAVE_REPORT->magic != VOICE_SAVE_MAGIC) {
                    state = SAVE_UNAVAILABLE;
                } else if (menu_item == 1) {
                    state = load_saved_text() ? LOADED : NO_SAVE;
                } else if (stage_text()) {
                    ticket = (SAVE_REPORT->ticket ^ 1) & 1;
                    command(VOICE_SAVE + (ticket * 32 + length) * 4);
                    state = SAVING;
                    ticks = 0;
                } else {
                    ++errors;
                    state = SAVE_ERROR;
                }
            }
            dirty = hit != 0;
        } else if (state==1 || (state==5 && muted)) {
            if (hit&B) { muted=true; state=5; dirty=true; }
            if (REPORT->ticket==ticket && REPORT->state>=VOICE_READY) {
                last_ms=(REPORT->elapsed_us+500)/1000;
                unsigned bytes=REPORT->bytes;
                if (muted) state=0;
                else if (REPORT->state==VOICE_READY && bytes && bytes<=VOICE_PCM_MAX) {
                    R32(0x040000d4)=CART+VOICE_PCM;
                    R32(0x040000d8)=(uintptr_t)AUDIO;
                    R32(0x040000dc)=0x84000000|((bytes+3)/4);
                    if (voice_checksum(AUDIO,bytes)==REPORT->checksum) {
                        count=bytes; start_audio(count); state=2;
                    } else { ++errors; state=4; }
                } else { ++errors; state=4; }
                muted=false;
                dirty=true;
            } else if (++ticks>360) {
                ++errors; state=4; muted=false; dirty=true;
            } else if (REPORT->ticket!=ticket) {
                command(VOICE_GO+(ticket*32+length)*4);
            }
        } else if (state==2) {
            if ((hit&B) || R16(0x04000104)>=count) {
                stop_audio();
                state=0;
                dirty=true;
            }
        } else if (hit) {
            if (hit&LEFT) col=(col+9)%10;
            if (hit&RIGHT) col=(col+1)%10;
            if (hit&UP) row=(row+4)%5;
            if (hit&DOWN) row=(row+1)%5;
            if (hit&R) page^=1;
            if ((hit&B) && length) --length;
            if (hit&L) length=0;

            if ((hit&A) && length<VOICE_MAX_TEXT && keys[page][row][col])
                text[length++]=keys[page][row][col];
            state=0;
            if (hit & SELECT) {
                menu_item = 0;
                state = MENU;
            } else if ((hit&START) && length) {
                if (REPORT->magic!=VOICE_MAGIC) state=3;
                else {
                    unsigned next=(REPORT->ticket^1)&1;
                    if (stage_text()) {
                        ticket=next; state=1; ticks=0;
                        command(VOICE_GO + (ticket * 32 + length) * 4);
                    }
                    else { ++errors; state=4; }
                }
            }
            dirty=true;
        }
        bool redrawn = dirty;
        if (redrawn) { show(state); dirty=false; }
        // The live indicator must continue blinking without any key presses.
        if (redrawn || (frames & 15u) == 0)
            rect(228,40,5,3,(frames & 16u)?ACCENT:LIGHT);
        ++frames;
    }
}

// GCC can lower initializer zeroing to memset even in freestanding builds.
void *memset(void *destination, int value, __SIZE_TYPE__ length_bytes) {
    volatile unsigned char *out = destination;
    while (length_bytes--) *out++ = (unsigned char)value;
    return destination;
}
