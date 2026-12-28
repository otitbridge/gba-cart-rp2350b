// Host test: cc -std=c11 -O2 firmware/tools/check_neon.c -o /tmp/check-neon
#include <assert.h>
#include <stdio.h>
#include "../neon.c"
static uint8_t screen[W*H];

static void tick(unsigned keys) {
    memset(screen,255,sizeof screen);
    neon_frame(screen,keys);
    for (int i=0;i<W*H;i++) assert(screen[i]<192);
    assert(g.me.x>=-5.71f && g.me.x<=5.71f);
    assert(g.me.v>=0 && g.me.v<=2.06f);
    assert(road[1].y>=H);
}
int main(void) {
    for (int i=0;i<240;i++) tick(0);
    assert(!intro && g.mode==DEMO);
    int laps=0;
    for (int i=0;i<6000;i++) {
        float s=g.me.s;
        tick(0);
        if (g.me.s<s) laps++;
        assert(g.mode==DEMO && !intro);
    }
    assert(laps==2);
    tick(START); assert(intro); tick(0); tick(START); assert(!intro);
    tick(A); assert(g.mode==GRID && !g.solo);
    while (g.mode==GRID) tick(A);
    tick(START); assert(g.paused);
    unsigned time=g.time;
    tick(A); assert(g.time==time);
    tick(START); assert(!g.paused);
    for (int i=0;i<60;i++) tick(A);
    tick(A|UP); assert(g.boost && g.charge==60);
    float v=g.me.v;
    tick(B); assert(g.me.v<v);
    tick(A|RIGHT|R); assert(g.slide>0);
    for (int i=0;i<5;i++) tick(A|LEFT|L);
    assert(g.slide<0);
    for (int mode=0;mode<2;mode++) {
        if (mode) {
            tick(0); tick(START); tick(0); tick(B);
            assert(g.solo && g.mode==GRID);
        }
        for (int i=0;i<13000 && g.mode!=FINISH;i++) {
            int side=g.me.x>1?LEFT:g.me.x< -1?RIGHT:0;
            tick(A|side|((i%360==0)?UP:0));
        }
        assert(g.mode==FINISH && g.me.s>=3*LAP);
        assert(g.place>=1 && g.place<=4);
        printf("%s PASS %u frames, position %u\n",mode?"time trial":"race",g.time,g.place);
    }
    tick(0); tick(A); assert(g.mode==GRID && g.solo);
    puts("auto, controls and retry PASS");
}
