// NEON VELOCITY — Sunset Circuit. One simulation step per accepted GBA request.
#include "neon.h"
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>

enum { W=240, H=160, LAP=4096, STEP=4, FAR=256, RIVALS=3 };
enum { A=1, B=2, START=8, RIGHT=16, LEFT=32, UP=64, R=256, L=512 };
enum Mode { DEMO, GRID, RUN, FINISH };
typedef struct { float s,x,v; } Racer;
static struct {
    Racer me, bot[RIVALS];
    enum Mode mode;
    bool solo, paused;
    unsigned time, anim, grid, boost, charge, impact, place;
    float zoom;
    float steer, slide;
} g;
static unsigned previous;
static uint8_t *fb;

static int lo(int x,int y) { return x<y?x:y; }
static int hi(int x,int y) { return x>y?x:y; }
static float clamp(float x,float a,float b) { return x<a?a:x>b?b:x; }
// Phase in turns. Parabolic sine with correction; no lookup tables in flash.
static float wave(float t) {
    t -= (int)(t+64.5f)-64;
    float v=8*t*(1-2*(t<0?-t:t));
    return v*(.775f+.225f*(v<0?-v:v));
}
static float heading(float s) {
    float t=s/LAP;
    // Even harmonics give antiparallel tangents half a lap apart.
    return t+.063f*wave(6*t)+.024f*wave(10*t+.25f);
}
static float hill(float s) {
    float t=s/LAP;
    return 13*wave(t*3)+6*wave(t*7+.25f)+2*wave(t*13);
}
static uint32_t hash(unsigned n) {
    n=(n^(n>>16))*0x7feb352dU;
    return n^(n>>15);
}
static void span(int y,int x,int end,int color) {
    if ((unsigned)y>=H) return;
    x=hi(0,x); end=lo(W,end);
    if (end>x) memset(fb+y*W+x,color,end-x);
}
static void box(int x,int y,int w,int h,int color) {
    for (int j=hi(0,y);j<lo(H,y+h);j++) span(j,x,x+w,color);
}
static void pixel(int x,int y,int c) {
    if ((unsigned)x<W && (unsigned)y<H) fb[y*W+x]=c;
}
static void line(int x,int y,int u,int v,int c) {
    int dx=abs(u-x), dy=-abs(v-y), sx=x<u?1:-1, sy=y<v?1:-1;
    int e=dx+dy;
    for (;;) {
        pixel(x,y,c);
        if (x==u && y==v) return;
        int k=e*2;
        if (k>=dy) e+=dy,x+=sx;
        if (k<=dx) e+=dx,y+=sy;
    }
}

// Five-row italic display type. Each hex digit is one row.
static const uint32_t glyph[] = {
    0x69996,0x26227,0xe168f,0xe161e,0x99f11,0xf8e1e,0x68e96,0xf1244,0x69696,0x69716,
    0x69f99,0xe9e9e,0x78887,0xe999e,0xf8e8f,0xf8e88,0x78b97,0x99f99,0x72227,0x11196,
    0x9aca9,0x8888f,0x9ff99,0x9db99,0x69996,0xe9e88,0x699b7,0xe9ea9,0x7861e,0xf2222,
    0x99996,0x99966,0x99ff9,0x99699,0x99622,0xf124f
};
static void label(int x,int y,const char *s,int z,int c) {
    for (;*s;s++,x+=5*z) {
        uint32_t b=(*s>='0' && *s<='9')?glyph[*s-'0']:
                   (*s>='A' && *s<='Z')?glyph[*s-'A'+10]:
                   *s=='/'?0x11248:*s==':'?0x02020:*s=='.'?2:0;
        for (int i=0;i<5*z;i++) {
            int k=(4-i/z)*4;
            for (int j=0;j<4;j++) if (b & (8u<<k>>j))
                span(y+i,x+j*z+(5*z-i)/4,x+(j+1)*z+(5*z-i)/4,c);
        }
    }
}
static void number(int x,int y,int n,int digits,int z,int c) {
    char b[8]={0};
    for (int i=digits-1;i>=0;i--,n/=10) b[i]='0'+n%10;
    label(x,y,b,z,c);
}
static void timer(int x,int y,int z,int c) {
    unsigned cs=g.time*16743u/10000u; // capped race length, 16.743 ms per refresh
    number(x,y,cs/6000,2,z,c);
    label(x+10*z,y,":",z,c);
    number(x+15*z,y,cs/100%60,2,z,c);
    label(x+25*z,y,".",z,c);
    number(x+30*z,y,cs%100,2,z,c);
}

static void skyline(int h,int shift,int sun) {
    for (int y=0;y<h;y++) span(y,0,W,64+y*64/h);
    for (int i=0;i<62;i++) {
        unsigned v=hash(i+537);
        pixel(((v>>8)-shift)&255,h-28-(v%52),i%4?5:7);
    }
    // Striped solar disc with a soft stepped corona.
    for (int j=-34;j<=34;j++) {
        int y=h-22+j;
        if (y<0 || y>=h) continue;
        for (int i=-34;i<=34;i++) {
            int d=i*i+j*j;
            if (d<=784 && !(j>1 && j%5<1+j/12))
                pixel(sun+i,y,j< -14?23:j< -6?22:j<2?21:j<10?54:19);
            else if (d>784 && d<1156 && ((i+j)&1)==0)
                pixel(sun+i,y,lo(127,64+y*64/h+(1156-d)/32));
        }
    }
    for (unsigned i=1;i<=19;i++) {
        unsigned v=hash(53+i);
        int x=((v-shift*2)&511)-75,y=h-4-(v>>16)%43;
        span(y,x,x+12+(v&63),y<h-24?4:37);
        span(y+2,x+15,x+22+(v&15),y<h-24?5:39);
    }
    for (int y=h;y<H;y++) {
        int d=y-h;
        unsigned v=hash(y+g.anim/8);
        span(y,0,W,128+lo(63,d*2/3));
        int m=12+d/3;
        int center=sun+(int)(v%21)-10;
        if ((v&7)>1) span(y,center-m,center+m,(v&1)?38:54);
        if (v&1) span(y,center-m/2,center+m/2,d<30?21:39);
        for (int j=0;j<6;j++) {
            v=hash(v);
            int x=((v-shift*2)&255)-10;
            span(y,x,x+2+(v>>10)%12,j&1?12:5);
        }
    }
    for (int layer=0;layer<2;layer++) {
        int step=layer?12:6, off=shift*(layer+2)+8192;
        for (int k=off/step-2;k<(off+W)/step+2;k++) {
            unsigned v=hash(k%(768*(layer+2)/step)+layer*77);
            int x=k*step-off, w=step-1+(v&3);
            int size=layer?4+(v>>8)%33:3+(v>>8)%18;
            size=lo(size,4+abs(x-sun)/2);
            if (layer && (v&15)<5) continue;
            int y=h-size;
            box(x,y,w,size,layer?1:35);
            box(x,y,w/3,size,layer?3:36);
            if (size<12 || !layer) continue;
            box(x+2,y-3,w-5,3,1);
            box(x+4,y-9,1,7,1);
            pixel(x+4,y-9,18);
            span(y+1,x+1,x+w-1,(v&1)?13:18);
            for (int j=y+4;j<h-1;j+=3)
                for (int i=x+2;i<x+w-1;i+=3)
                    if (hash(v+j*53+i)&1) pixel(i,j,(v&1)?39:12);
            for (int j=h+2;j<h+size;j+=3) span(j,x+1,x+w-2,4);
        }
    }
}

// Projected horizontal sections of the track. Half-width is 7 world units.
typedef struct { float x,y,w,s; } Section;
static Section road[FAR/STEP+1];
static float bend;
static void camera(void) {
    float start=g.me.s-8, yaw=heading(g.me.s+5);
    float eye=hill(start)+3.85f;
    float pitch=(hill(start+25)-hill(start))/25;
    float focal=144-20*g.zoom;
    bend=clamp((heading(g.me.s+28)-yaw)*45,-1,1);
    int horizon=62+(int)(pitch*focal);
    int shift=(int)(yaw*768);
    int sun=120-(int)(92*wave(2*yaw-.12f));
    skyline(horizon,shift,sun);
    float x=-g.me.x*.73f,z=0;
    for (int i=1;i<=FAR/STEP;i++) {
        float s=start+i*STEP;
        float a=heading(s-STEP*.5f)-yaw;
        x+=STEP*wave(a);
        z+=STEP*wave(.25f+a);
        float scale=focal/clamp(z,3,300);
        road[i]=(Section){120+x*scale-g.steer*4,horizon+(eye-hill(s))*scale,7*scale,s};
    }
}
static bool tunnel(int s) { return (s&4095)>=1584 && (s&4095)<1952; }
static int pad(int s) {
    int n=s&1023;
    return n>=332 && n<360?1:n>=800 && n<828?-1:0;
}
static void asphalt(Section a,Section b) {
    int top=hi(0,(int)a.y), bottom=lo(H,(int)b.y);
    if (bottom<=top) return;
    float dy=1/(b.y-a.y);
    for (int y=top;y<bottom;y++) {
        float t=clamp((y+1-a.y)*dy,0,1);
        int x=a.x+(b.x-a.x)*t, w=a.w+(b.w-a.w)*t;
        int s=(int)(a.s+(b.s-a.s)*t)&4095;
        bool dark=tunnel(s);
        int l=x-w,r=x+w;
        int p=hi(1,w/38), q=hi(1,w/10);
        int base=(dark?24:26)+((s>>3)&1);
        if (s>=2512 && s<2550) {
            span(y,l,r,3);
            int mark=(s&7)*w/8;
            span(y,x-mark-3*p,x-mark+3*p,21);
            span(y,x+mark-3*p,x+mark+3*p,21);
        } else if (s<5) {
            for (int i=0;i<16;i++) span(y,l+w*i/8,l+w*(i+1)/8,(i^(s>>1))&1?0:7);
        } else {
            span(y,l,r,base);
            span(y,x-w/4,x+w/4,base+1);
            if (w>22) {
                int lane=w/3;
                for (int side=-1;side<=1;side+=2) {
                    int m=x+lane*side;
                    if ((s&15)<9) span(y,m-p/2,m+p/2+1,dark?13:31);
                    m=x+side*w*3/4;
                    span(y,m-p,m+p,base-1);
                    span(y,m+2*p,m+3*p,base-1);
                }
                if (!(s&31)) span(y,l,r,25);
                // Repeating inset panels and luminous edge reflectors.
                int inset=w*4/5+(s&7)*p/2;
                for (int d=-1;d<=1;d+=2) {
                    int c=x+d*inset;
                    span(y,c-p,c+p,(s&16)?28:29);
                    if ((s&15)<4) {
                        c=x+d*w*7/8;
                        span(y,c-p,c+p,13);
                    }
                }
                int d=pad(s);
                if (d) {
                    int m=x+d*w/2;
                    span(y,m-w/5,m+w/5,42);
                    int offset=(s&7)*w/40;
                    span(y,m-offset-p,m-offset+p+1,44);
                    span(y,m+offset-p,m+offset+p+1,44);
                }
            }
        }
        span(y,l-q,l+q,0);
        span(y,r-q,r+q,0);
        int stripe=(s&8)?7:18;
        span(y,l,l+q,stripe);
        span(y,r-q,r,stripe);
        span(y,l-2*p,l,13);
        span(y,r,r+2*p,13);
    }
}
static void scenery(int i) {
    Section a=road[i+1], b=road[i];
    int s=((int)b.s)&4095;
    int x=b.x, y=b.y, w=b.w;
    if (tunnel(s)) {
        int top=y-w, outer=(int)a.y-(int)a.w;
        // The illuminated ceiling and walls expand around the exit.
        box(x-w,top,2*w,outer-top+1,(s&8)?2:1);
        for (int d=-1;d<=1;d+=2) {
            int edge=x+d*w, inner=(int)(a.x+d*a.w);
            box(lo(edge,inner),top,abs(edge-inner)+1,w,(s&8)?9:1);
            box(edge,top,hi(1,w/35),w,(s&16)?13:47);
            line(edge,top,inner,outer,46);
        }
        if ((s&15)<4) box(x-w,top,w*2,hi(1,w/32),13);
    }
    asphalt(a,b);
    for (int d=-1;d<=1;d+=2) {
        int u=a.x+d*a.w*1.08f, v=a.y-a.w*.077f;
        int l=b.x+d*b.w*1.08f, k=b.y-b.w*.077f;
        if ((u<0 && l<0)||(u>=W && l>=W)) continue;
        if ((s&15)<4) box(l-1,k,hi(2,w/40),w/10+1,0);
        line(u,v+1,l,k+1,1);
        line(u,v,l,k,(s&32)?47:13);
        if ((s&63)<4 && !tunnel(s)) {
            int h=w*2/3;
            box(l-w/43,k-h,hi(1,w/22),h,0);
            box(l-w/64,k-h,hi(1,w/35),h*3/4,13);
            line(l,k-h,l-d*w/5,k-h-w/10,7);
            if (d*bend<-.32f && w>10) {
                int size=w/7;
                box(l-size,k-size*3,2*size,2*size,0);
                for (int j=0;j<size;j++) {
                    int m=l+d*(j-size/2);
                    span(k-3*size+j,m-1,m+2,21);
                    span(k-size-j,m-1,m+2,21);
                }
            }
        }
    }
    if ((s&511)<4) {
        int h=w*4/5;
        for (int d=-1;d<=1;d+=2) {
            int u=x+d*w;
            box(u-w/16,y-h,w/8+1,h,0);
            box(u-w/30,y-h,w/16+1,h,(s<4)?21:18);
            line(u,y-h/2,u-d*w/3,y-h,13);
        }
        box(x-w,y-h-w/6,w*2,w/5+1,0);
        box(x-w,y-h-w/6,w*2,hi(1,w/28),18);
        span(y-h,x-w,x+w,13);
        if (w>36) {
            int z=hi(1,w/46);
            label(x-17*z,y-h-w/8,s<4?"FINISH":"VELOCITY",z,7);
        }
    }
}

// Rear view of a twin-engine hydrofoil. The fins bank independently of the shadow.
static void ship(int x,int y,int w,int paint,int bank,bool thrust,int lift) {
    if (x+w<0 || x-w>=W || y<0 || y-w>H) return;
    if (w<5) {
        box(x-w,y-3,w*2,3,paint);
        pixel(x-w/2,y-1,21);pixel(x+w/2,y-1,21);
        return;
    }
    for (int j=-w/7;j<=w/7;j++) {
        int a=w-abs(j)*2;
        span(y+j,x-a,x+a,0);
    }
    y-=lift+w/3+(int)(wave(g.anim*.024f)*w*.035f);
    for (int d=-1;d<=1;d+=2) {
        int e=x+d*w*3/5, v=y+d*bank;
        int flame=thrust?w: w/4;
        flame+=hash(g.anim+d)%hi(1,w/5);
        for (int j=0;j<flame;j++) {
            int r=(flame-j)*w/(flame*5);
            int m=e+d*j/4;
            span(v+j,m-r,m+r+1,thrust?15:18);
            span(v+j,m-r/2,m+r/2+1,thrust?14:21);
        }
        for (int j=0;j<w;j++) {
            int m=x+d*j, k=y+d*bank*j/w;
            int top=k-w/6-j/5;
            if (j>w*3/4) top-=2*(j-3*w/4);
            int bottom=k+w/8-hi(0,j-w*2/3);
            box(m,top,1,bottom-top,0);
            box(m,top,1,hi(1,(bottom-top)/2),paint);
            pixel(m,top,j>w*3/4?7:31);
            if (j>w/3 && j<w*4/5) pixel(m,k-w/10,19);
        }
        int r=hi(1,w/6);
        box(e-r-1,v-r,2*r+3,r+3,0);
        box(e-r,v-r+1,2*r+1,r+1,thrust?13:18);
        span(v,e-r+1,e+r,7);
    }
    for (int j=0;j<w*3/4;j++) {
        int m=y-w*3/5+j;
        int r=lo(w/3,w/9+j/2);
        if (j>w/2) r-=j-w/2;
        span(m,x-r,x+r+1,paint);
        span(m,x-r,x,31);
        if (j<w/3) span(m,x-r+2,x+r-1,j<w/8?13:9);
        if (j>w*2/5) {
            span(m,x-r,x+r+1,0);
            if (j<w*3/5) span(m,x-r/2,x+r/2+1,10);
        }
    }
    if (w>=16) {
        for (int d=-1;d<=1;d+=2) {
            int v=y+d*bank;
            int u=x+d*w*3/5;
            line(x+d*w/3,y-w/3,u,v-w/2,12);
            line(u,v-w/2,u+d*w/4,v-w*3/4,7);
            line(u,v-w/2+1,u+d*w/4,v-w*3/4+1,13);
            line(u-d*4,v-w/4,u+d*5,v-w/4,53);
            line(u-d*3,v-w/4+1,u+d*4,v-w/4+1,23);
            line(u-d*5,v+3,x+d*w/4,y+4,11);
        }
        box(x-3,y-1,7,3,1);
        span(y,x-2,x+3,13);
    }
    span(y-w/7,x-w/4,x+w/4,18);
    span(y-w/7-1,x-w/5,x+w/5,7);
}

static void scene(void) {
    camera();
    int index[RIVALS];
    float f[RIVALS];
    for (int n=0;n<RIVALS;n++) {
        float d=g.bot[n].s-g.me.s;
        while (d< -LAP/2) d+=LAP;
        while (d>LAP/2) d-=LAP;
        float t=(d+8)/STEP;
        index[n]=g.solo?0:(int)t;
        f[n]=t-index[n];
    }
    for (int i=FAR/STEP-1;i>=1;i--) {
        scenery(i);
        for (int n=0;n<RIVALS;n++) if (index[n]==i) {
            Section a=road[i], b=road[i+1];
            float scale=(a.w+(b.w-a.w)*f[n])/7;
            int x=a.x+(b.x-a.x)*f[n]+g.bot[n].x*scale;
            int y=a.y+(b.y-a.y)*f[n];
            ship(x,y,hi(2,scale*1.45f),n==0?40:n==1?44:47,0,false,0);
        }
    }
    if (g.boost) for (int j=0;j<25;j++) {
        unsigned v=hash(g.anim*91+j);
        int x=(v&1)?(v>>8)%40:239-(int)((v>>8)%40),y=(v>>16)%160;
        line(x,y,x+(120-x)/5,y+(62-y)/5,j%3?13:7);
    }
    int sector=(int)g.me.s & (LAP-1);
    float air=clamp((sector-2550)/110.f,0,1);
    int lift=104*air*(1-air);
    ship(road[2].x+g.me.x*road[2].w/7,road[2].y,29,7,g.steer*5,g.boost,lift);
    // Roll the entire scene with the bend, before drawing fixed HUD elements.
    int roll=(int)(bend*6+g.steer*2);
    for (int x=0;x<W && roll;x++) {
        int d=(120-x)*roll/120;
        if (!d) continue;
        int y=d>0?H-1:0, step=d>0?-1:1;
        for (int n=0;n<H;n++,y+=step)
            fb[y*W+x]=fb[hi(0,lo(H-1,y-d))*W+x];
    }
    if (g.impact) for (int j=0;j<25;j++) {
        unsigned v=hash(g.anim*33+j);
        int x=(g.me.x>0?180:60)+(int)(v%65)-32, y=94+(v>>8)%62;
        line(x,y,x-6,y+3,j&1?21:7);
    }
}

static void reset(enum Mode mode,bool solo) {
    memset(&g,0,sizeof g);
    g.mode=mode; g.solo=solo;
    g.grid=150;
    g.charge=100;
    g.me.s=mode==DEMO?48:0;
    for (int j=0;j<RIVALS;j++) {
        g.bot[j].s=g.me.s+11+13*j;
        g.bot[j].x=(j-1)*4;
    }
}
static void update(unsigned keys) {
    unsigned hit=keys&~previous;
    previous=keys;
    if (g.mode==DEMO && (hit&(A|B))) reset(GRID,(hit&B)!=0);
    if (g.mode==FINISH) {
        if (hit&START) reset(DEMO,false);
        else if (hit&A) reset(GRID,g.solo);
        return;
    }
    if (g.mode==RUN && (hit&START)) g.paused=!g.paused;
    if (g.paused) {
        if (hit&B) reset(DEMO,false);
        return;
    }
    g.anim++;
    if (g.mode==GRID) {
        if (!--g.grid) g.mode=RUN;
        return;
    }
    Racer *p=&g.me;
    if (g.impact) g.impact--;
    if (g.boost) g.boost--;
    if (g.mode==DEMO) {
        p->x=2.5f*wave(g.anim*.002f);
        p->v=1.42f;
        g.steer=.5f*wave(g.anim*.002f+.25f);
        if ((g.anim%480)==145) g.boost=80;
        if (g.boost) p->v=1.94f;
    } else {
        if (g.time<240000) g.time++;
        if ((hit&UP) && !g.boost && g.charge>=40) g.boost=65,g.charge-=40;
        if (g.charge<100 && !(g.anim%12)) g.charge++;
        if (pad((int)p->s)*p->x>2 && g.boost<32) g.boost=32;
        float target=(keys&B)?0:g.boost?2.05f:(keys&A)?1.47f:.36f;
        p->v+=clamp(target-p->v,(keys&B)?-.043f:-.014f,g.boost?.045f:.012f);
        int turn=!!(keys&RIGHT)-!!(keys&LEFT);
        g.steer+=.23f*(turn-g.steer);
        float strafe=!!(keys&R)-!!(keys&L);
        g.slide+=.22f*(.16f*g.steer+.21f*strafe-.044f*bend*p->v*p->v-g.slide);
        p->x+=g.slide;
        if (p->x>5.7f || p->x< -5.7f) {
            p->x=clamp(p->x,-5.6f,5.6f);
            g.slide*=-.6f;
            if (!g.impact) p->v*=.73f;
            g.impact=15; g.boost=0;
        }
    }
    g.zoom+=.14f*((g.boost?1.f:0.f)-g.zoom);
    p->s+=p->v;
    g.place=1;
    for (int j=0;j<RIVALS && !g.solo;j++) {
        Racer *b=&g.bot[j];
        b->x=(j-1)*3.65f+1.4f*wave(g.anim*.0016f+j*.33f);
        b->v=clamp(b->v+.011f,0,1.24f+j*.055f+.095f*wave(g.anim*.001f+j*.4f));
        if (g.mode==DEMO) {
            float phase=g.anim/480.f+j*.31f;
            b->s=p->s+23+21*wave(phase);
            b->x=(j==1?4.6f:-4.6f);
            if (j==2) b->x=0,b->s+=10;
        } else b->s+=b->v;
        float ds=b->s-p->s,dx=p->x-b->x;
        if (ds>0) g.place++;
        if (g.mode==RUN && ((int)p->s%LAP<2550 || (int)p->s%LAP>2660) && ds>0 && ds<2.5f && dx>-2.35f && dx<2.35f && !g.impact) {
            g.slide=dx>0?.44f:-.44f;
            p->v*=.86f;
            g.impact=12;
        }
    }
    if (g.mode==DEMO && p->s>=LAP) {
        p->s-=LAP;
        for (int j=0;j<RIVALS;j++) g.bot[j].s-=LAP;
        g.anim%=480;
    }
    if (g.mode==RUN && p->s>=3*LAP) g.mode=FINISH;
}

static unsigned intro;
static void hud(void) {
    if (g.mode==DEMO) {
        if (!intro) return;
        for (int y=0;y<41;y++) {
            int dx=(41-y)/3;
            span(y+4,22+dx,207+dx,0);
            span(y+4,15+dx,19+dx,18);
            span(y+4,210+dx,214+dx,13);
        }
        label(32,8,"NEON",3,13);
        label(95,8,"VELOCITY",3,7);
        label(32,27,"SUNSET CIRCUIT",1,21);
        label(141,27,"RP2350B",1,14);
        box(38,33,160,1,3);
        label(91,37,"AUTO PILOT",1,14);
        box(24,140,192,14,0);
        label(31,144,"A  RACE",1,13);
        label(81,144,"B  TIME TRIAL",1,7);
        label(158,144,"START  FILM",1,21);
        return;
    }
    box(3,3,49,15,0);
    label(7,8,"LAP",1,13);
    number(26,6,lo(3,1+(int)g.me.s/LAP),1,2,7);
    label(37,8,"/3",1,31);
    box(90,3,60,12,0);
    timer(100,6,1,7);
    if (!g.solo) {
        box(189,3,48,15,0);
        label(193,8,"POS",1,21);
        number(211,6,g.place,1,2,7);
        label(222,8,"/4",1,31);
    }
    box(4,139,64,17,0);
    label(8,142,"BOOST",1,13);
    for (int i=0;i<10;i++) box(8+6*i,150,5,3,g.charge>=10u*(i+1)?(g.boost?21:13):3);
    box(172,139,64,17,0);
    number(175,142,(int)(g.me.v*215),3,2,g.boost?21:7);
    label(209,147,"KM/H",1,13);
    if (g.mode==GRID || (g.time<40 && g.mode==RUN)) {
        box(99,47,42,24,0);
        if (g.grid) number(114,51,1+(g.grid-1)/50,1,3,21);
        else label(105,51,"GO",3,44);
    }
    if (g.paused || g.mode==FINISH) {
        box(41,47,158,56,0);
        box(41,47,158,2,18);
        if (g.paused) {
            label(90,59,"PAUSED",2,7);
            label(59,83,"START RESUME    B TITLE",1,13);
        } else {
            label(56,55,"FINISH",2,21);
            if (!g.solo) {
                label(142,58,"POS",1,13);
                number(163,55,g.place,1,2,7);
            }
            timer(80,71,2,7);
            label(63,91,"A RETRY    START TITLE",1,13);
        }
    }
}
void neon_frame(uint8_t *pixels,unsigned buttons) {
    static bool initialized;
    if (!initialized) {
        initialized=true;
        reset(DEMO,false);
        intro=240;
    }
    fb=pixels;
    enum Mode before=g.mode;
    if (before==DEMO && (buttons&~previous&START)) intro=intro?0:240;
    update(buttons);
    if (before!=DEMO && g.mode==DEMO) intro=240;
    scene();
    hud();
    if (intro) intro--;
}
