/* Synthetic glyph planes and VM events: no disc or renderer. */
#include "observe.h"
#include "pc_observe.h"
#include "pc_photo.h"
#include "sandbox.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int inside, checks;
static int drawing;
int pcPhotoDrawing(void) { return drawing; }
XgSandbox* xgSandboxCurrent(void) { return inside ? (XgSandbox*)1 : NULL; }
uint32_t hwVSyncCount(void) { return 1234; }
uint16_t fontPalettes[32] = {0, 0x7fff, 0x42};
#include "test/check.h"
/* The list of the lines read, and what keeps a window off it. */
static int signs, scene, online, match = -1, noted;
static const unsigned char* hashed;
static int hashedSize, hashedLead;
static uint8_t* heapEnd;
static uint8_t font[14];
static int fontLoaded;
uint8_t* rawFieldDialogBundle;
uint8_t* pcHeapBlockEnd(const void* p) { return p == rawFieldDialogBundle ? heapEnd : NULL; }
uint8_t* getFontData(void) { return fontLoaded ? font : NULL; }
int portSceneReplayActive(void) { return scene; }
int netplayActive(void) { return online; }
int pcMinigameMatch(int* terms) { (void)terms; return match; }
int readLinesOn(void) { return signs; }
uint64_t readLinesHash(const unsigned char* text, int size, int lead) { hashed=text; hashedSize=size; hashedLead=lead; return 77; }
void readLinesNote(uint64_t line) { if (line==77) noted++; }
/* Whether opening a window with that line notes it. */
static int notes(int dialog) {
    static int window;
    int before=noted;
    pcObserveWindow(&window,1,2,dialog);
    return noted-before;
}
static int linesRead(void) {
    /* 3 texts (the number is the last one's), their offsets (the last two go back), their windows' sizes, the texts */
    static uint8_t table[] = {2,0,0,0, 18,0, 16,0, 20,0, 20,3,20,3,20,3, 0x20,0, 0x21,0, 0x22,0};
    const int size = sizeof(table);
    font[4]=0xFE;
    CHECK(!notes(0)); signs=1; CHECK(!notes(0)); /* no room, no font */
    rawFieldDialogBundle=table; heapEnd=table+size; CHECK(!notes(0));
    fontLoaded=1;
    CHECK(notes(0)==1 && hashed==table+18 && hashedSize==size-18 && hashedLead==0xFE);
    font[4]=0xF8; font[5]=1;
    CHECK(notes(1)==1 && hashed==table+16 && hashedSize==size-16 && hashedLead==0x1F8);
    CHECK(notes(2)==1 && hashed==table+20 && hashedSize==2);
    CHECK(!notes(3) && !notes(-1) && !notes(0x7FFFFFFF) && !notes(-0x7FFFFFFF-1)); /* not in the table */
    signs=0; CHECK(!notes(0)); signs=1;
    inside=1; CHECK(!notes(0)); inside=0;
    drawing=1; CHECK(!notes(0)); drawing=0;
    scene=1; CHECK(!notes(0)); scene=0;
    online=1; CHECK(!notes(0)); online=0;
    match=0; CHECK(!notes(0)); match=4; CHECK(!notes(0)); match=-1;
    CHECK(notes(0)==1);
    /* a table that is no table: offsets into its header or past its end, a number past its size, no block */
    table[4]=9; CHECK(!notes(0)); table[4]=(uint8_t)size; CHECK(!notes(0)); table[4]=0xFF; table[5]=0xFF; CHECK(!notes(0));
    table[4]=18; table[5]=0; CHECK(notes(0)==1);
    table[3]=0x80; CHECK(!notes(0)); table[3]=0; table[0]=9; CHECK(!notes(0)); table[0]=2;
    table[0]=table[1]=0xFF; CHECK(!notes(0)); table[0]=2; table[1]=0; CHECK(notes(0)==1); /* FFFF: a room without texts */
    heapEnd=table+5; CHECK(!notes(0)); heapEnd=NULL; CHECK(!notes(0));
    signs=0;
    return 0;
}
int main(void) {
    if (linesRead()) return 1;
    XgTrace t;
    XgHistory h;
    uint16_t pixels[13*16];
    int window;
    memset(pixels,0,sizeof(pixels));
    xgTraceEnable(0); pcObserveOp(120,1,2,3,4,0xFE,0x77); CHECK(!xgTraceCount());
    xgTraceEnable(1); inside=1; pcObserveOp(1,2,3,4,5,6,-1); inside=0; CHECK(!xgTraceCount());
    for(int i=0;i<XG_TRACE_CAPACITY+20;i++) pcObserveOp(120,1,2,3,i,0xFE,0x77);
    CHECK(xgTraceCount()==XG_TRACE_CAPACITY); CHECK(xgTraceGet(0,&t) && t.pc==20 && t.vblank==1234 && t.ext==0x77);
    CHECK(xgTraceGet(XG_TRACE_CAPACITY-1,&t) && t.pc==XG_TRACE_CAPACITY+19);
    CHECK(!xgTraceGet(-1,&t) && !xgTraceGet(XG_TRACE_CAPACITY,&t) && !xgTraceGet(0,NULL));
    xgTraceClear(); CHECK(!xgTraceCount()); pcObserveOp(1,2,3,4,7,8,-1); CHECK(xgTraceGet(0,&t) && t.pc==7);
    xgHistoryClear(); xgHistoryEnable(1);
    pcObserveLine(&window,pixels,16,0,2,0,0); CHECK(!xgHistoryCount());
    inside=1; pcObserveWindow(&window,1,2,3); inside=0;
    pcObserveLine(&window,pixels,16,0,2,0,0); CHECK(!xgHistoryCount());
    pcObserveWindow(&window,612,7,10); pcObserveText(&window);
    pixels[0]=0x0021; pixels[2]=0x1111; pcObserveLine(&window,pixels,16,0,2,0,0);
    CHECK(xgHistoryGet(0,&h) && h.field==612 && h.actor==7 && h.dialog==10 && h.lines==1);
    CHECK(h.pixels[0]==1 && h.pixels[1]==2 && h.body==0x7fff && h.outline==0x42);
    CHECK(h.width==8 && h.pixels[8]==0); /* pixels beyond the visible sprite are stale */
    /* A picture neither extends this entry nor starts the next one. */
    drawing=1;
    pcObserveOp(612,7,1,2,3,4,-1);
    pcObserveLine(&window,pixels,16,0,2,1,1);
    pcObserveWindow(&window,123,2,3);
    pcObserveText(&window);
    drawing=0;
    CHECK(xgTraceCount()==1 && xgHistoryCount()==1 && xgHistoryGet(0,&h) && h.lines==1);
    pixels[0]=0x0084; pcObserveLine(&window,pixels,16,0,2,1,1);
    CHECK(xgHistoryCount()==1);
    CHECK(xgHistoryGet(0,&h) && h.lines==2 && h.pixels[512*14]==1 && h.pixels[512*14+1]==2);
    CHECK(h.pixels[0]==1 && h.pixels[1]==2); /* previous even line survives */
    pcObserveLine(&window,pixels,16,2,2,1,1); CHECK(xgHistoryGet(0,&h) && h.lines==2);
    pcObserveLine(&window,pixels,16,0,2,1,1); CHECK(xgHistoryGet(0,&h) && h.lines==3); /* pagination/reused physical line */
    inside=1; pcObserveText(&window); pcObserveLine(&window,pixels,16,0,2,0,0); inside=0; CHECK(xgHistoryCount()==1);
    xgHistoryEnable(0); pcObserveText(&window); pcObserveLine(&window,pixels,16,0,2,0,0); CHECK(xgHistoryCount()==1);
    xgHistoryEnable(1);
    for(int i=0;i<XG_HISTORY_CAPACITY+2;i++) { pcObserveWindow(&window,120,2,i); pcObserveText(&window); pcObserveLine(&window,pixels,16,0,2,0,0); }
    CHECK(xgHistoryCount()==XG_HISTORY_CAPACITY); CHECK(xgHistoryGet(0,&h) && h.dialog==2);
    CHECK(xgHistoryGet(XG_HISTORY_CAPACITY-1,&h) && h.dialog==XG_HISTORY_CAPACITY+1);
    for(int i=0;i<XG_HISTORY_LINES+2;i++) pcObserveLine(&window,pixels,16,0,2,i&1,0);
    CHECK(xgHistoryGet(XG_HISTORY_CAPACITY-1,&h) && h.truncated && h.lines==XG_HISTORY_LINES);
    CHECK(!xgHistoryGet(-1,&h) && !xgHistoryGet(64,&h) && !xgHistoryGet(0,NULL));
    xgHistoryClear(); CHECK(!xgHistoryCount());
    pcObserveLine(&window,pixels,16,0,2,0,0); CHECK(xgHistoryGet(0,&h) && h.lines==1);
    pcObserveLine(&window,pixels,0,0,2,0,0); pcObserveLine(&window,pixels,129,0,2,0,0); pcObserveLine(&window,pixels,16,-1,2,0,0);
    xgHistoryClear();
    printf("Observation: %d checks passed\n",checks);
    return 0;
}
