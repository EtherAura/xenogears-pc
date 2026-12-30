/* The wide picture's saved numbers (wide.c) from a hostile state (system/test/statehostile.h): the frame buffers and
 * captures it keeps, the picture on show, the treatments of the game's packets, the memory of its own packets.
 *
 * A field is played with margins, with extra lines and with both, up to where the game has its next ordering table
 * filled. After each load that picture is shown, the table is drawn and the game goes on, on a renderer that looks at
 * what it is given (hostilegpu.h). The head's pointers are any numbers too: a converted state brings it as bytes. */
#include "../wide.c"

#include "system/test/statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

#include "hostilegpu.h"

enum { MARGINS, LINES, BOTH, SITUATIONS };

static const RECT front = {0, 0, 320, 224}, back = {0, 256, 320, 224}, kept = {704, 256, 320, 224};
static uint16_t pixels[WIDE_W * WIDE_SLOT_H]; /* the game's: a capture read back */
static OTag* extra;                           /* a packet of the wide picture's own memory */

/* The ordering table of the game's next frame. tell: its packets' treatments with it (else the state has them). */
static void pending(int tell) {
    gpuOrderingTable();
    gpuScene(60, 40);
    void* left = GPU_PACKET(0x62405060, gpuXy(4, 8), gpuXy(60, 20));
    void* right = GPU_PACKET(0x62405060, gpuXy(250, 8), gpuXy(60, 20));
    void* sky = GPU_PACKET(0x28402010, gpuXy(0, 0), gpuXy(319, 0), gpuXy(0, 100), gpuXy(319, 100));
    void* screen = GPU_PACKET(0x2D808080, gpuXy(100, 100), 0x0000, gpuXy(164, 100), GPU_PAGE15 << 16 | 0x0040,
                              gpuXy(100, 140), 0x2800, gpuXy(164, 140), 0x2840);
    void* face = GPU_PACKET(0x2A806040, gpuXy(80, 90), gpuXy(120, 91), gpuXy(81, 130), gpuXy(122, 133));
    void* below = GPU_PACKET(0x62102030, gpuXy(10, 226), gpuXy(40, 20));
    void* glow = GPU_PACKET(0x62102030, gpuXy(-60, 20), gpuXy(440, 60));
    void* figure = GPU_PACKET(0x2C808080, gpuXy(200, 60), GPU_CLUT4 << 16, gpuXy(232, 60), GPU_PAGE4 << 16 | 32,
                              gpuXy(200, 108), 48 << 8, gpuXy(232, 108), 48 << 8 | 32);
    if (tell) {
        pcWidePrim(left, -pcWideView, 0);
        pcWidePrim(right, pcWideView, 0);
        pcTextureClass(right, PC_TEX_HUD);
        pcWidePrim(sky, 0, PC_WIDE_EXTEND);
        pcWidePrimTex2D(screen, 0, PC_WIDE_HANDLED, 16, 4);
        pcGeometryPrim(face, PC_GEOMETRY_ONLY);
        pcGeometryBlend(face, 1);
        pcWidePrim(below, 0, PC_WIDE_ONLY | PC_WIDE_BELOW);
        pcWideFlags(glow, PC_WIDE_SCENE_EFFECT);
        pcTextureClass(figure, PC_TEX_SPRITE);
        extra = pcWideAlloc(sizeof(OTag) + 3 * 4);
        pcWideOnly(extra);
    }
    if (extra != NULL) {
        const uint32_t tile[] = {0x60112233, gpuXy(-40, 50), gpuXy(30, 70)};
        *extra = OT_LEN(3) | OT_LINK_MASK;
        memcpy(extra + 1, tile, sizeof tile);
        *gpuLast = (*gpuLast & ~OT_LINK_MASK) | OT_LINK(extra);
    }
}

static void play(void) {
    presentSetAspectText(situation == MARGINS ? "16:9" : situation == LINES ? "4:3" : "21:9");
    presentSetExpandedVertical(situation != MARGINS);
    presentSetFill(situation == BOTH); /* zoom */
    gpuStart();
    pcWideSetMode(PC_WIDE_FIELD);
    for (int i = 0; i < 4; i++) {
        pcWideNarrowBackdrop(0);
        gpuFrame(i);
        gpuEnvironments(i + 1);
        pending(1);
        DrawOTag((OTag*)gpuPackets);
        gpuVBlank();
    }
    /* Two clean frames so the displayed buffer is wide (gpuFrame drew an unhandled capture). */
    for (int f = 0; f < 2; f++) {
        gpuEnvironments(f);
        pending(1);
        DrawOTag((OTag*)gpuPackets);
        gpuVBlank();
    }
    pcWideCapture(&front, 704, 0);
    pcWideCaptureVram(&kept);
    gpuEnvironments(0);
    pending(1);
}

static void ranges(void) {
    EXPECT(wd.kind >= 0 && wd.kind < PC_WIDE_KINDS && wd.arena >= 0 && wd.arena < ARENAS);
    EXPECT(wd.disp.x >= 0 && wd.disp.x < VRAM_W && wd.disp.y >= 0 && wd.disp.y < VRAM_H && wd.disp.w >= 0 && wd.disp.h >= 0);
    EXPECT(wd.disp.w <= 696 && wd.disp.h <= 592 && wd.disp.clocks >= 0 && wd.disp.clocks <= 10);
    EXPECT(wd.disp.tvLine >= -3 && wd.disp.tvLine <= 291 && wd.m >= 0 && 2 * wd.m <= WIDE_W - 320);
    EXPECT(pcWideView >= 0 && pcWideView <= wd.m && pcVerticalCull >= 0 && pcVerticalCull <= 32);
    for (int i = 0; i < MAX_FBS; i++) EXPECT(fbSound(&wd.fb[i]));
    for (int k = 0; k < WIDE_SLOTS; k++) EXPECT(!wd.slot[k].used || slotSound(&wd.slot[k], k));
    EXPECT(viewSound(&wd.view) && wd.count >= 0 && wd.count <= PACKETS / 2);
    for (int i = 0; i < wd.count; i++) EXPECT(packetSound(&wd.val[wd.used[i]]));
    for (int a = 0; a < ARENAS; a++) EXPECT(wd.arenaUsed[a] <= ARENA_BYTES && wd.arenaUsed[a] % 16 == 0);
}

/* What the game's own code does with the wide picture beside its drawing. */
static void ask(void) {
    int m = 0, top = 0, bottom = 0, shifted = 0, columns = 0, lines = 0;
    VRect rect;
    WideView view;
    for (int x = -pcWideView; x < 320 + pcWideView; x += 16) columns++;
    for (int y = -pcVerticalCull; y < 224 + pcVerticalCull; y += 16) lines++;
    EXPECT(columns >= 20 && columns <= WIDE_W / 16 && lines >= 14 && lines <= 18);
    for (int k = PC_FIELD_COMPASS_SCREEN_EDGE; k <= PC_FIELD_COMPASS_OFF; k++) pcFieldCompassViewOffset((PcFieldCompassAnchor)k);
    pcWideFrameLines(0, 0, &top, &bottom);
    pcWideCaptureZoom(704, 256);
    if (pcWideCaptureLines(704, 256, &top, &bottom)) EXPECT(top >= 0 && bottom >= 0 && top + bottom <= WIDE_SLOT_H);
    if (wideEffectRect((VRect){704, 256, 1023, 479}, &rect, &shifted)) gpuInsideRect(1, rect);
    if (wideTransitionCaptureRect(&rect)) gpuInsideRect(1, rect);
    if (wideFrameView((VRect){0, 0, 319, 223}, &view) == 1) gpuInside(1, view.x, view.y, view.w, view.h);
    if (pcWideCaptureReadFrame(&kept, pixels, sizeof pixels / sizeof pixels[0], &m, &top, &bottom)) {
        pcWideCaptureLoadFrame(&kept, pixels, m, top, bottom, 1);
    }
    pcWideCaptureRead(&kept, pixels, sizeof pixels / sizeof pixels[0]);
    pcWideCapture(&front, 640, 0);
    pcWideCaptureMask(&back, 704, 256);
    EXPECT(pcWideCaptureMargin(720, 300) >= 0);
    if (pcWideFrameKeep(&front)) pcWideFramePutBack();
}

/* The game goes on. */
static void run(void) {
    gpuScale = seed & 1 ? 2 : 0;
    gpuGeometry = gpuScale;
    gpuKeeps = (int)(seed >> 1 & 1);
    gvkPresent(gpuDisplay(), 0); /* the state's picture, shown again */
    dumpVBlank(gpuDisplay(), 0);
    wideFrameHalf(16, 9);
    wideViewCover();
    ask();
    uint8_t* mine = pcWideAlloc(40);
    if (mine != NULL) {
        EXPECT((uintptr_t)mine % 16 == 0 && mine >= wd.arenaMem[0] && mine + 48 <= wd.arenaMem[0] + sizeof wd.arenaMem);
        memset(mine, 1, 40);
        pcWidePrim(mine, 0, PC_WIDE_ONLY);
    }
    pending(0);
    pcGeometryAlloc(gpuPackets + 16, 32);
    pcWideStash(1);
    pcWideStash(0);
    DrawOTag((OTag*)gpuPackets);
    pcWideBlock(PC_WIDE_BLOCK_EFFECT, 0);
    gpuVBlank();
    pcWideSetMode(PC_WIDE_FIELD);
    gpuFrame(0);
    ask();
    gpuFrame(1);
}

/* The state's own numbers, whatever they are now: loaded, looked at, and the game goes on. */
static void taken(int in) {
    if (!in) return;
    ranges();
    run();
}

/* A number a state may have in the place of a small one: near the ends of what a picture has room for, or any. */
static uint32_t other(void) {
    static const int near[] = {-1, -2, -5, -16, -513, 33, 257, 321, 513, 640, 641, 1025, 2049};
    uint32_t v = (uint32_t)hostileNumber();
    return hostileBelow(2) ? v : hostileBelow(2) ? (uint32_t)near[hostileBelow(sizeof near / sizeof near[0])] : v % 2100;
}

/* Every number of the head on its own (but the places of shifted 2D past the first two of a list, which nothing uses). */
static void eachOfTheHead(void) {
    const size_t masks = offsetof(WideFb, mask[2]), after = offsetof(WideFb, mask[WIDE_MASKS]);
    for (size_t at = 0; at + 4 <= offsetof(__typeof__(wd), key); at += 4) {
        size_t fb = at - offsetof(__typeof__(wd), fb), view = at - offsetof(__typeof__(wd), view);
        if (fb < sizeof wd.fb && fb % sizeof(WideFb) >= masks && fb % sizeof(WideFb) < after) continue;
        if (view >= offsetof(WideView, mask[2]) && view < offsetof(WideView, mask[WIDE_MASKS])) continue;
        for (int k = 0; k < 2; k++) {
            seed++;
            hostileState = seed * UINT64_C(0xD1342543DE82EF95);
            uint32_t v = other();
            taken(stateWith(wideStateIo, STATE_WIDE_HEAD, at, &v, 4));
        }
    }
}

static int isFigure(const void* packet) {
    const WidePacket* p = widePacket(packet);
    return p != NULL && p->figure;
}

/* Marking figures never costs another packet its slot (wideFigurePrim): however many figures a picture has, what the
 * game places after them is placed. */
static void figureRoom(void) {
    static OTag figures[PACKETS / 2], others[FIGURE_RESERVE], box;
    const int most = PACKETS / 2, room = most - FIGURE_RESERVE;
    situation = MARGINS;
    play();
    widePacketsDone();
    EXPECT(wideActive() && wd.kind == PC_WIDE_FIELD && wd.count == 0);
    /* As many figures as the table takes packets, then a text box. */
    for (int i = 0; i < most; i++) wideFigurePrim(&figures[i]);
    pcWidePrim(&box, 40, PC_WIDE_HANDLED);
    const WidePacket* p = widePacket(&box);
    EXPECT(p != NULL && p->dx == 40 && p->flags == PC_WIDE_HANDLED && !p->figure);
    /* Up to the reserve each figure is marked, and has nothing but the mark. A new one past it has no slot. */
    int marked = 0, plain = 0;
    for (int i = 0; i < room; i++) {
        const WidePacket* f = widePacket(&figures[i]);
        marked += isFigure(&figures[i]);
        plain += f != NULL && f->dx == 0 && f->flags == 0 && !f->classified && f->geometry == 0;
    }
    EXPECTF(marked == room && plain == room, "%d marked and %d plain of %d", marked, plain, room);
    int past = 0;
    for (int i = room; i < most; i++) past += widePacket(&figures[i]) != NULL;
    EXPECTF(past == 0 && wd.count == room + 1, "%d past the reserve, %d in all", past, wd.count);
    /* A packet that has a slot is marked past it too, and keeps its place. */
    wideFigurePrim(&box);
    wideFigurePrim(&figures[0]);
    p = widePacket(&box);
    EXPECT(isFigure(&box) && p->dx == 40 && p->flags == PC_WIDE_HANDLED);
    EXPECT(isFigure(&figures[0]) && wd.count == room + 1);
    /* Every other caller has the whole table, and no more than that. */
    int placed = 0;
    for (int i = 0; i < FIGURE_RESERVE; i++) pcWidePrim(&others[i], i + 1, 0);
    for (int i = 0; i < FIGURE_RESERVE; i++) {
        p = widePacket(&others[i]);
        placed += p != NULL && p->dx == i + 1;
    }
    EXPECTF(placed == FIGURE_RESERVE - 1 && wd.count == most, "%d placed, %d in all", placed, wd.count);
    EXPECT(widePacket(&others[FIGURE_RESERVE - 1]) == NULL);
    wideFigurePrim(&others[0]);
    EXPECT(isFigure(&others[0]) && widePacket(&others[0])->dx == 1);
    /* The next picture's figures are marked again. */
    widePacketsDone();
    EXPECT(wd.count == 0 && !isFigure(&figures[0]));
    wideFigurePrim(&figures[most - 1]);
    EXPECT(isFigure(&figures[most - 1]) && wd.count == 1);
    widePacketsDone();
    gpuShutdown();
}

/* A fine turn portrait has the same treatment as a HUD quad shifted right.
 * Its cached fractions, like GTE corners, belong to this draw alone. */
static void turnPortrait(void) {
    OTag box = 0, hostBox = 0;
    uint8_t px[4 * 4 * 4] = {0};
    situation = MARGINS;
    play();
    widePacketsDone();
    pcWideSetMode(PC_WIDE_BATTLE);
    pcTurnBoxPrim(&box, 0, 1, 2, 0);
    const WidePacket* p = widePacket(&box);
    EXPECT(p && p->dx == pcWideView && !p->flags && p->classified && p->texClass == PC_TEX_BATTLE_PORTRAIT);
    EXPECT(p && p->geometry == PC_GEOMETRY_ONLY && p->turnBox);
    EXPECT(p && !p->turnLeft && p->turnTop == 1 && p->turnRight == 2 && !p->turnBottom);
    pcSkipHiPrim(&box);
    pcHostImagePrim(&hostBox, px, 4, 4, 1, PC_TEX_TEXT, pcWideView, 0, 42);
    const WidePacket* hp = widePacket(&hostBox);
    EXPECT(hp && hp->classified && hp->texClass == PC_TEX_BATTLE_TEXT && hp->geometry == PC_GEOMETRY_ONLY &&
           hp->hostImage == 1 && wideHostImage(hp->hostImage) != NULL && wideHostImage(hp->hostImage)->rev == 42);
    hostileTake(wideStateIo);
    EXPECT(hostileLoad(wideStateIo, 0));
    p = widePacket(&box);
    EXPECT(p && p->geometry == PC_GEOMETRY_ONLY && !p->turnBox && !p->skipHi);
    hp = widePacket(&hostBox);
    EXPECT(hp && hp->geometry == PC_GEOMETRY_ONLY && !hp->hostImage && wideHostImage(1) == NULL);
    gpuShutdown();
}

int main(void) {
    for (situation = 0; situation < SITUATIONS; situation++) {
        play();
        seed = (uint64_t)situation * 1000000;
        hostileTake(wideStateIo); /* the target's rows with it, three times two megabytes */
        for (int i = 0; i < 6; i++, seed++) taken(hostileLoad(wideStateIo, i ? seed : 0));
        gpuShutdown();
        play();
        EXPECT(stateSame(wideStateIo));
        EXPECT(wideActive() && wideSlotsLive && wd.count >= 9 && wd.view.wide && wd.arenaUsed[wd.arena] != 0);
        /* Partial wide.rows (0 < rows < STATE_WIDE_ROWS) and oversize rows must be refused. */
        statePut("wide.rows", 0, &(uint64_t){STATE_WIDE_ROWS + STATE_WIDE_STRIP}, NULL, 8);
        EXPECT(!hostileLoad(wideStateIo, 0));
        statePut("wide.rows", 0, &(uint64_t){STATE_WIDE_STRIP}, NULL, 8);
        for (int k = 1; k < STATE_WIDE_ROWS / STATE_WIDE_STRIP; k++) {
            free(hostileSaved[--hostileCount].data);
            hostileSaved[hostileCount].data = NULL;
        }
        EXPECT(!hostileLoad(wideStateIo, 0));
        statePut("wide.rows", 0, &(uint64_t){0}, NULL, 8);
        free(hostileSaved[--hostileCount].data);
        hostileSaved[hostileCount].data = NULL; /* without them from here on */
        eachOfTheHead();
        for (int i = 0; i < 400; i++, seed++) taken(hostileLoad(wideStateIo, seed));
        gpuShutdown();
    }
    figureRoom();
    turnPortrait();
    printf("widehostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
