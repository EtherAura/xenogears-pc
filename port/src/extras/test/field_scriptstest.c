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
