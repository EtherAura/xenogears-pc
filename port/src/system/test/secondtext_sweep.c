/* Read and set each room and battle line without starting the game.
 *   secondtext_sweep [--native] GAME.cue SECOND.cue [pack:ID]
 * --native checks filters that need the original letter size.
 *   secondtext_sweep --live GAME.cue SOURCE.cue [pack:ID]
 *   secondtext_sweep --live-retranslation PATCHED.cue PATCHED.cue
 * --live uses the chosen source's sizes and battle growth. For a game
 * with a retranslated battle script in four-pixel units use the last
 * form. Output per page: kind, disc, group, line, size, zero-based page,
 * rewrapped (0/1), before and after counts, extra frame width (units),
 * no room (0/1), paired battle width (units), then both word lists.
 * Run once per disc. SECOND supplies the other edition's text (or the
 * other font for a pack). XG_PACK_DIR selects the folder of packs.
 * A row per entry, including empty and missing ones. Compare two runs
 * with diff. Columns separated by tabs: kind, disc, room or member, line,
 * size, page checksum (including scale), pages, forced breaks, words
 * split inside words, detached punctuation rows, then the words. Instead of the checksum
 * and following columns: skip0 for empty, skipN for SecondReason N.
 * No script is executed. Test even unreachable lines and rooms where
 * the game would refuse to pair different scripts. Use the room table's
 * stored sizes, not later script overrides. A battle without an explicit
 * size uses the event interpreter's defaults (16 wide letters, 8 rows). */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "system/gametext.h"
#include "system/gametext_pages.h"
#include "system/gametext_live.h"
#include "main/game_state.h"

GameState gameState;
u8 dpadButtonMapping[8] = {0, 1, 2, 3, 4, 5, 6, 7};
u16 crossedBoxGlyph[12];
int pcPadDialogSlot(int slot) { return slot; }

static GtSecondSource source;
static int member, packWidth, packHeight;
int gtCurrentDisc(void) { return gtImageDisc(source.runningImage); }
const char* gameTextOtherRegion(void) {
    return !strcmp(gtImageRegion(source.runningImage), "US") ? "JP" : "US";
}

/* Supply tables directly, as there is no active window or battle. */
SecondReason gtSecondSource(const char* id, int disc, int room, int table, int line, GtSecondSource* out) {
    (void)id;
    *out = source;
    if (out->pack) {
        char key[64];
        for (int d = disc; d > 0; d--) {
            if (table == SECOND_ROOM) snprintf(key, sizeof key, "field/%d/%d/%d", d, room, line);
            else snprintf(key, sizeof key, "battle/event/%d/%d/%d", d, member, line);
            out->packText = gtPackFind(out->pack, key, &packWidth, &packHeight);
            if (out->packText || table == SECOND_ROOM) break;
        }
    }
    return SECOND_OK;
}

/* A word is counted once even when it spans three rows. A pack can
 * supply its own alphabet. Never report the font's count as a glyph. */
static int glyphOf(const GtFont* f, const SecondItem* it) {
    if (f) {
        for (int i = 0; i < f->count; i++)
            if (!memcmp(it->rows, f->bits + 22 * i, 22)) return i;
    }
    return -1;
}

static void word(const SecondLine* line, int start) {
    for (int i = start; gtWordPart(line->items, line->count, i); i++) {
        const SecondItem* it = &line->items[i];
        char buf[8] = {0};
        if (it->character) {
            SDL_UCS4ToUTF8(it->character, buf);
            fputs(buf, stdout);
        } else {
            const uint16_t* map;
            int g = source.pack ? glyphOf(gtPackOwnFont(source.pack, &map), it) : -1;
            if (g < 0) g = glyphOf(source.font, it);
            if (g < 0) g = glyphOf(&source.running, it);
            if (g < 0) g = glyphOf(source.otherFont, it);
            if (g < 0) fputs("<unmapped>", stdout);
            else printf("<g:%d>", g);
        }
    }
}

/* Count a word's closing signs stranded at the start of a row separately
 * from a split through its letters. Never count a stand-alone ellipsis. */
static int detached(const SecondLine* line, int i) {
    const SecondItem* s = line->items;
    if (gtWordKind(&s[i]) != GT_SIGN) return 0;
    for (int j = i + 1; j < line->count && gtWordKind(&s[j]) != GT_GAP; j++)
        if (gtWordKind(&s[j]) != GT_SIGN) return 0;
    while (i && gtWordKind(&s[i-1]) == GT_SIGN) i--;
    return gtWordPart(s, line->count, i - 1);
}

static int marked, unmarked, signs;
static int broken(const SecondPages* p, int print) {
    int count = 0, prev = -1, last = -1;
    const SecondLine* line = p->line;
    if (line->unspaced) return 0;
    for (int n = 0; n < p->count; n++) {
        const SecondPage* pg = &p->pages[n];
        for (int k = 0; k < pg->count; k++) {
            const SecondPlace* a = p->places + pg->first + k;
            int i = a->item;
            if (prev + 1 == i && prev >= 0 && (!k || a[-1].row != a->row)) {
                if (!print && detached(line, i)) signs++;
                if (gtWordBreak(line->items, line->count, i)) {
                    if (!print) {
                        if (a[-1].hyphen) marked++;
                        else unmarked++;
                    }
                    int start = gtWordPart(line->items, line->count, prev) ? prev : i;
                    while (gtWordPart(line->items, line->count, start - 1)) start--;
                    if (start != last) {
                        if (print) {
                            putchar('\t');
                            word(line, start);
                        }
                        count++;
                        last = start;
                    }
                }
            }
            prev = i;
        }
    }
    return count;
}

static int entries, shown, cuts, defaults, native;
/* For the live printer, compare the two sets of row numbers in the plan.
 * A page is one wait-delimited part, even when it scrolls. Emit both word
 * lists so a change in which word broke cannot hide in a net total. */
static int live, retranslated;
static int tested, changed, before, after;
static GtLivePlace places[GT_LIVE_MAX];

static int liveWords(const SecondLine* line, int first, int end, int rewrapped, int print, int tally) {
    int last = -1, count = 0;
    if (line->unspaced) return 0;
    for (int i = first + 1; i < end; i++) {
        GtLivePlace* a = &places[i-first];
        if ((rewrapped ? a[-1].row == a->row : a[-1].nativeRow == a->nativeRow) ||
            !gtLiveWordBreak(line->items + first, end - first, i - first)) continue;
        if (tally) {
            if (rewrapped && a[-1].hyphen) marked++;
            else unmarked++;
        }
        int start = gtWordPart(line->items, line->count, i - 1) ? i - 1 : i;
        while (start > first && gtWordPart(line->items, line->count, start - 1)) start--;
        if (start == last) continue;
        if (print) {
            putchar('\t');
            word(line, start);
        }
        last = start;
        count++;
    }
    return count;
}

static int widest(const SecondLine* line, const GtLayout* layout) {
    int width = 0;
    GtPen p = {0};
    for (int i = 0; i < line->count; i++) {
        const SecondItem* it = line->items + i;
        if (it->kind != SECOND_LETTER) p = (GtPen){0};
        else if (layout->proportional) {
            int a, b;
            gtPenGlyph(&p, it->rows, it->width, layout->spacing, layout->space, &a, &b);
        } else p.end += it->width * 4;
        width = SDL_max(width, p.end);
    }
    return (width + 3) / 4;
}

static void liveCheck(int room, int index, int width, int rows, int limit, int most, const SecondLine* line) {
    GtLayout layout = {0};
    if (source.pack) gtPackLayout(source.pack, &layout);
    else if (gtImageAtelierFrench(source.image)) layout = (GtLayout){1, GT_WINDOWS_GROW, 2, 4};
    else if (gtImageJ2cChinese(source.image) || gtImageMegeraRussian(source.image)) layout.windows = GT_WINDOWS_GROW;
    int frame;
    if (room < 0) {
        layout.windows = GT_WINDOWS_NATIVE;
        if (!retranslated) {
            int need = SDL_min(widest(line, &layout), limit / 3 * 3);
            width = SDL_max(width, (need + 2) / 3 * 3);
        }
        frame = width;
        width |= 1;
    } else {
        int disc = width;
        const u8* sizes = gtTableWindowSizes(&source.table);
        if (!source.pack && sizes && index < source.table.count) {
            width = sizes[index*2];
            rows = sizes[index*2 + 1];
        } else if (source.pack && (layout.windows != GT_WINDOWS_NATIVE ||
                   !strcmp(gtPackRegion(source.pack), gameTextOtherRegion()))) {
            if (packWidth >= 0) width = packWidth;
            if (packHeight >= 0) rows = packHeight;
        }
        if (layout.windows == GT_WINDOWS_GROW && width) width = SDL_max(width, widest(line, &layout));
        if (layout.windows == GT_WINDOWS_GROW || layout.windows == GT_WINDOWS_PACK)
            width = SDL_min(width, SDL_max(55, disc));
        frame = width;
        if (layout.windows != GT_WINDOWS_GROW && width) width |= 1;
    }
    if (width <= 0 || width > 256) return;
    shown++;
    int need = gtLiveNeed(line, width, &layout), paired = 0;
    if (room < 0 && need > width && !source.pack && !retranslated &&
        strcmp(gtImageRegion(source.image), gtImageRegion(source.runningImage)))
        paired = gtLiveBattlePair(source.image, member, index);
    int available = need > most ? width : paired >= need && paired <= most ? paired : need;
    int growth = available > width ? available - frame : 0;
    int page = 0;
    for (int first = 0; first < line->count; page++) {
        int end = first;
        while (end < line->count && line->items[end].kind < SECOND_WAIT) end++;
        if (end > first) {
            if (end - first > GT_LIVE_MAX) exit(2);
            int rewrapped = gtLivePlan(line->items + first, end - first, line->unspaced, width, available, &layout, places);
            int old = liveWords(line, first, end, 0, 0, 0);
            int now = liveWords(line, first, end, rewrapped, 0, 1);
            tested++;
            changed += rewrapped;
            before += old;
            after += now;
            printf("%s\t%d\t%d\t%d\t%dx%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\tbefore", room < 0 ? "battle" : "room",
                   gtCurrentDisc(), room < 0 ? member : room, index, width, rows, page, rewrapped, old, now,
                   growth, need > width && need > most, paired);
            liveWords(line, first, end, 0, 1, 0);
            fputs("\tafter", stdout);
            liveWords(line, first, end, rewrapped, 1, 0);
            putchar('\n');
        }
        if (end == line->count || line->items[end].kind != SECOND_WAIT) break;
        first = end + 1;
    }
}

static void check(int room, int i, int width, int rows, int limit, int most) {
    SecondLine line;
    SecondValues vals = {{1, 2, 3, 4}, 0};
    int ok = room >= 0 ? gameTextSecondLine("", gtCurrentDisc(), room, i, &vals, &line)
                       : gameTextSecondTable("", SECOND_BATTLE, i, &vals, &line);
    entries++;
    if (live) {
        if (ok) liveCheck(room, i, width, rows, limit, most, &line);
        return;
    }
    printf("%s\t%d\t%d\t%d\t%dx%d\t", room < 0 ? "battle" : "room", gtCurrentDisc(), room < 0 ? member : room,
           i, width, rows);
    SecondPages pages;
    if (!ok || !(native ? gtPagesMakeChoices(&line, width, rows, 0, &pages)
                        : gtPagesFit(&line, width, rows, 0, &pages))) {
        printf("skip%d\n", line.reason);
        return;
    }
    shown++;
    Uint32 crc = 0;
    for (int n = 0; n < pages.count; n++) {
        BacklogEntry b;
        if (!gtPagesDraw(&pages, n, &b)) exit(2);
        int header[] = {pages.pages[n].small, b.width, b.rows, pages.pages[n].waits};
        crc = SDL_crc32(crc, header, sizeof header);
        for (int y = 0; y < b.rows * BACKLOG_LINE; y++) {
            const u8* row = b.pixels + y * b.stride;
            for (int x = 0; x < b.width; x++) crc = (crc ^ row[x]) * 16777619u;
        }
    }
    int was = signs;
    int words = broken(&pages, 0);
    printf("%08x\t%d\t%d\t%d\t%d", crc, pages.count, pages.cut, words, signs - was);
    if (words) broken(&pages, 1);
    putchar('\n');
    cuts += words;
}

static int u16at(const u8* p) { return p[0] | p[1] << 8; }

/* Battle scripts set five arguments (1A), then show the line with
 * the current portrait (18) or an explicit one (19). Keep the smallest
 * literal size if the same line occurs twice. */
static void battle(void* user, const GtKey* key, const u8* data, int size) {
    (void)user;
    if (key->kind != GT_KIND_BATTLE_EVENT) return;
    member = key->member;
    GtTable t;
    if (!gtImageTableParse(source.runningImage, data, size, &t)) exit(2);
    int bytes;
    u8* src = gtImageTable(source.image, key, &bytes);
    source.table = (GtTable){0};
    gtImageTableParse(source.image, src, bytes, &source.table);
    u8* packed = gtImageMember(source.runningImage, 0x20, 2, member - 1, &bytes);
    if (!packed) exit(2);
    u8* code = gtLzss(packed, bytes + GT_MEMBER_SLACK, &size);
    if (!code) exit(2);
    free(packed);
    for (int i = 0; i < t.count; i++) {
        int width = 0, rows = 0, limit = 58, most = 52;
        for (int j = size >= 0x44 ? 0x44 + u16at(code + 0x40) * 16 : size; j + 16 <= size; j++) {
            const u8* op = code + j;
            if (*op != 0x1A) continue;
            int w = u16at(op + 5) - 0x8000, h = u16at(op + 7) - 0x8000;
            if (w < 0 || w > (retranslated ? 72 : 24) || h < 0 || h > 8) continue;
            if (!w) w = 16;
            if (!h) h = 8;
            int x = u16at(op + 1) & 0x7FFF, flags = u16at(op + 9) & 0x7FFF;
            int portrait = -1;
            op += 11;
            if (*op == 0x1B && j + 18 <= size) { portrait = op[1]; op += 2; }
            if ((*op == 0x18 && u16at(op + 1) == i) || (*op == 0x19 && u16at(op + 2) == i)) {
                int units = retranslated ? w : w * 3;
                if (!width || units < width) {
                    if (*op == 0x19) portrait = op[1];
                    int arg = op[*op == 0x19 ? 4 : 3];
                    if (arg) flags = arg;
                    int face = !(flags & (2 | 8)) && portrait != 0xFF ? 64 : 0;
                    most = SDL_min(63, (320 - 48 - face) / 4);
                    limit = SDL_min(63, (320 - 24 - face - (x == 0x7FFF ? 0 : x)) / 4);
                    width = live ? units : (units | 1);
                    rows = h;
                }
            }
        }
        check(-1, i, width ? width : retranslated ? 16 : 49, rows ? rows : 8, limit, most);
        if (!width) defaults++;
    }
    free(code);
    free(src);
}

/* The ordinary test run has no discs. One word going over three
 * breaks still counts once, and its new marks belong to the drawing. */
static int checkCounter(void) {
    SecondItem items[16];
    for (int i = 0; i < 16; i++) items[i] = (SecondItem){.rows = {0x7C}, .width = 2, .character = 'a'};
    SecondLine line = {.items = items, .count = 16};
    SecondPages pages;
    if (!gtPagesMake(&line, 8, 2, &pages) || broken(&pages, 0) != 1 || unmarked || marked != 4) return 1;
    marked = 0;
    if (!gtPagesFit(&line, 8, 2, 0, &pages) || broken(&pages, 0) != 1 || unmarked || marked != 2) return 1;
    /* A boundary the layout considered a normal wide-letter break.
     * Follow it with a row consisting only of closing punctuation. */
    SecondPlace at[] = {{.item = 0}, {.item = 1, .row = 1}, {.item = 2, .row = 1}, {.item = 3, .row = 2}};
    SecondPage pg = {.count = 4, .rows = 3};
    items[1].width = 3;
    items[1].character = 0;
    items[1].rows[6] = 0x70;
    items[2].character = items[3].character = '!';
    line.count = 4;
    pages = (SecondPages){.line = &line, .places = at, .pages = &pg, .count = 1};
    if (broken(&pages, 0) != 1 || unmarked != 1 || signs != 1) return 1;
    items[1].rows[6] = 0;
    if (broken(&pages, 0) || signs != 3) return 1; /* unmapped stop, no letter */
    puts("secondtext_sweep: word counts passed");
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 1) return checkCounter();
    retranslated = !strcmp(argv[1], "--live-retranslation");
    live = retranslated || !strcmp(argv[1], "--live");
    native = !strcmp(argv[1], "--native");
    if (native || live) { argc--; argv++; }
    if (argc < 3 || argc > 4) {
        fprintf(stderr, "Usage: secondtext_sweep [--native|--live|--live-retranslation] GAME.cue SECOND.cue [pack:ID]\n");
        return 2;
    }
    char why[512] = {0};
    GtImage* game = gtImageOpen(argv[1], why, sizeof why);
    GtImage* image = gtImageOpen(argv[2], why, sizeof why);
    if (!game || !image || gtImageDisc(game) != gtImageDisc(image)) {
        fprintf(stderr, "Need two editions of the same disc. %s\n", why);
        return 2;
    }
    GtPack* pack = argc == 4 && !strncmp(argv[3], "pack:", 5) ? gtPackLoad(argv[3] + 5, why, sizeof why) : NULL;
    if (argc == 4 && !pack) { fprintf(stderr, "%s\n", why); return 2; }
    int size;
    u8* a = gtImageFont(game, &size);
    if (!a || !gtFontParse(a, size, &source.running)) return 2;
    GtFont font;
    u8* b = gtImageFont(image, &size);
    if (!b || !gtFontParse(b, size, &font)) return 2;
    gtImageFontWidths(game, &source.running);
    gtImageFontWidths(image, &font);
    source.runningImage = game;
    source.image = image;
    source.font = &font;
    if (strcmp(gtImageRegion(game), gtImageRegion(image))) {
        source.otherImage = image;
        source.otherFont = &font;
    }
    source.pack = pack;
    if (pack && !strcmp(gtPackRegion(pack), gtImageRegion(game))) {
        source.image = game;
        source.font = &source.running;
    }
    u8 names[GT_PARTY_MEMBERS][GT_PARTY_BYTES];
    gtImagePartyNames(game, names);
    for (int i = 0; i < GT_PARTY_MEMBERS; i++) memcpy(gameState.m0_names[i], names[i], sizeof gameState.m0_names[i]);
    gtImageTables(game, battle, NULL);
    if (!live) fprintf(stderr, "battle: %d entries, %d size fallbacks, %d shown, %d broken words\n", entries, defaults, shown, cuts);
    entries = shown = cuts = 0;
    for (int room = 0; room < 730; room++) {
        u8* data = gtFieldSection(game, room, 7, &size);
        GtTable t;
        if (gtImageTableParse(game, data, size, &t)) {
            const u8* wh = gtTableWindowSizes(&t);
            u8* src = gtFieldSection(source.image, room, 7, &size);
            source.table = (GtTable){0};
            gtImageTableParse(source.image, src, size, &source.table);
            for (int i = 0; i < t.count; i++) {
                check(room, i, wh ? wh[i * 2] + !live : 0, wh ? wh[i * 2 + 1] : 0, 0, 70);
            }
            free(src);
        }
        free(data);
    }
    if (!live) fprintf(stderr, "room: %d entries, %d shown, %d broken words\n", entries, shown, cuts);
    if (live) fprintf(stderr, "live: %d pages, %d rewrapped, %d -> %d broken words, %d size fallbacks\n",
                      tested, changed, before, after, defaults);
    fprintf(stderr, "word breaks: %d with hyphen, %d without\n", marked, unmarked);
    if (!live) fprintf(stderr, "detached punctuation: %d rows\n", signs);
    gtPackFree(pack);
    free(a);
    free(b);
    gtImageClose(game);
    gtImageClose(image);
    return !shown;
}
