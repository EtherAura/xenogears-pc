#include "gallery.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int checks, failures;
#include "test/check.h"
int main(void) {
    uint8_t code[] = {0x02,0,0,0,0,0,12,0,0x05,13,0,0,0,0x0D};
    uint16_t roots[1][32] = {{0}};
    XgFieldScript s = {code,sizeof(code),1,roots};
    uint8_t* marks = xgFieldScriptWalk(&s);
    CHECK(marks && marks[0]==8 && marks[8]==3 && marks[11]==1 && marks[12]==1 && marks[13]==1); free(marks);
    CHECK(xgFieldOpLength(code,sizeof(code),0)==8);
    CHECK(!xgFieldOpLength(code,7,0) && !xgFieldOpLength(NULL,14,0));
    CHECK(!xgFieldOpLength(code,14,-1) && !xgFieldOpLength(code,14,14) && !xgFieldOpLength(code,0,0));
    uint8_t event[] = {0xFE,0x77,1,0,0,0,0,0,0,0,0,0};
    CHECK(xgFieldOpLength(event,sizeof(event),0)==12);
    for(int i=0;i<12;i++) CHECK(!xgFieldOpLength(event,i,0));
    event[2]=0; CHECK(xgFieldOpLength(event,sizeof(event),0)==3);
    uint8_t walk[] = {0x10,0,0,0,0,0,0,0,0};
    CHECK(xgFieldOpLength(walk,9,0)==9 && !xgFieldOpLength(walk,8,0));
    walk[1]=1; CHECK(xgFieldOpLength(walk,2,0)==2);
    /* tools/test_field_script_lengths.py checks every length against the handlers; these had others once. */
    static const struct { uint8_t code[3]; uint8_t length; } lengths[] = {
        {{0x52},2},{{0xFC},5},{{0xD4},5},{{0xFE,0xCA,0},3},{{0xFE,0xCA,1},3},{{0xFE,0xCA,2},0}};
    for(int i=0;i<6;i++) {
        uint8_t one[16]={0}; memcpy(one,lengths[i].code,3);
        EXPECTF(xgFieldOpLength(one,sizeof(one),0)==lengths[i].length,"length of %02X %02X %02X",one[0],one[1],one[2]);
    }
    uint8_t invalid[] = {0xD1,0xFE,0xFF};
    CHECK(!xgFieldOpLength(invalid,3,0) && !xgFieldOpLength(invalid,3,1));
    CHECK(!xgFieldScriptWalk(NULL)); s.actors=257; CHECK(!xgFieldScriptWalk(&s)); s.actors=1;
    s.codeSize=-1; CHECK(!xgFieldScriptWalk(&s)); s.codeSize=sizeof(code);
    for(int i=0;i<32;i++) roots[0][i]=0xffff;
    marks=xgFieldScriptWalk(&s); CHECK(marks); for(int i=0;i<(int)sizeof(code);i++) CHECK(!marks[i]); free(marks);
    /* Ops that jump to or call the address at `at`: the walk goes there too. */
    static const struct { uint8_t ext,op,at,length; } branches[] = {
        {0,0x0A,2,4},{0,0xCC,2,4},{0,0xC9,2,4},{0,0x8A,2,4},{0,0x89,4,6},{1,0x05,5,7},{1,0x06,5,7}};
    uint16_t start[1][32] = {{0}};
    for(int i=0;i<7;i++) {
        uint8_t script[32] = {0};
        script[0]=branches[i].ext ? 0xFE : branches[i].op;
        if(branches[i].ext) script[1]=branches[i].op;
        script[branches[i].at]=20; script[20]=0x0D;
        XgFieldScript b = {script,sizeof(script),1,start};
        marks=xgFieldScriptWalk(&b);
        EXPECTF(marks && marks[0]==branches[i].length && marks[20]==1, "%s op %02X", branches[i].ext ? "extended" : "primary", branches[i].op);
        free(marks);
    }
    /* Nothing is read on after the ops that end a routine or all of them. */
    static const uint8_t last[] = {0x00,0x04,0x0C,0x0D,0x5B,0x92};
    for(int i=0;i<6;i++) {
        uint8_t script[4] = {last[i],0x0F,0x0F,0x0D};
        XgFieldScript b = {script,sizeof(script),1,start};
        marks=xgFieldScriptWalk(&b);
        EXPECTF(marks && marks[0]==1 && !marks[1], "after op %02X", last[i]); free(marks);
    }
    /* A script that starts with its arrival table (0xFF, 7-byte records): the routines the actor does not have are at
     * 0, and the table is not read as code. Its first record here would jump into the middle of the code. */
    uint8_t arrive[] = {0xFF, 0x01,11,0,0,0,0,0, 0x52,0, 0x35,0,0,0,0,0, 0x0D};
    uint16_t entries[1][32] = {{8}};
    XgFieldScript t = {arrive,sizeof(arrive),1,entries};
    marks=xgFieldScriptWalk(&t);
    for(int i=0;marks && i<(int)sizeof(arrive);i++)
        EXPECTF(marks[i]==(i==8 ? 2 : i==10 ? 6 : i==16 ? 1 : 0), "arrival table: %d marked at %d", marks[i], i);
    CHECK(marks); free(marks);
    /* The whole table: how many ops hold an address, and the sum of its offsets. */
    int count[2]={0}, sum[2]={0};
    for(int ext=0;ext<2;ext++) for(int op=0;op<256;op++) {
        int at=xgFieldJumpOffset(op,ext); count[ext]+=at!=0; sum[ext]+=at;
    }
    EXPECT(count[0]==22 && sum[0]==59);
    EXPECT(count[1]==11 && sum[1]==49);
    /* An address at the end of the code is not followed; a cut op is no instruction. */
    uint8_t edge[32] = {0x0A,0,32};
    XgFieldScript e = {edge,sizeof(edge),1,start};
    marks=xgFieldScriptWalk(&e);
    int marked=0; for(int i=0;marks && i<=(int)sizeof(edge);i++) marked+=marks[i]!=0;
    EXPECT(marks && marked==2 && marks[0]==4 && marks[4]==1); free(marks);
    e.codeSize=3; marks=xgFieldScriptWalk(&e);
    EXPECT(marks && !marks[0] && !marks[1] && !marks[2]); free(marks);
    if(failures) return 1;
    printf("Field scripts: %d checks passed\n",checks);
    return 0;
}
