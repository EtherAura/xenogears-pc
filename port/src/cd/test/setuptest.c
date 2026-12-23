/* The setup screen's discovery (cd/setup.c) on synthetic images in scratch
 * folders: images in a folder and in the folders in it (three levels down),
 * .cue before .bin, a sheet naming its file in another case, region and disc
 * order, the starting/other pick, the BIOS search by name and size, and the
 * unattended rule. */
#include "cd/setup.h"
#include "cd/cd.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#include <direct.h>
#define chdir _chdir
#else
#include <unistd.h>
#endif

static int checks;
#include "test/check.h"

/* The interface's translations (ui/l10n.cpp) are not linked here: the search's
 * line for an image it left out (cd/verify.h cdExplainRefusedImage) in English,
 * but for the not-Xenogears reason: a stand-in translation, so the setup
 * screen's line (cdSetupSkipLine) is seen to take the interface's text. */
#define FOREIGN_TRANSLATED "%s [translated: not Xenogears]"
const char* l10nText(const char* english);
const char* l10nText(const char* english) {
    if (strstr(english, "it is not Xenogears")) return FOREIGN_TRANSLATED;
    return english;
}

/* A minimal raw image that cdVerifyImage accepts (as verifytest.c's). */
static uint8_t image[80 * 2352];
static uint8_t* sector(int i) {
    return image + i * 2352 + 24;
}
static void put32(uint8_t* p, unsigned n) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(n >> (8 * i));
}
static void fixture(int disc, int jp) {
    memset(image, 0, sizeof image);
    for (int i = 0; i < 80; i++) image[i * 2352 + 15] = 2;
    memcpy(sector(23), disc == 1 ? "DS01_XENOGEARS" : "DS02_XENOGEARS", 14);
    uint8_t* p = sector(16);
    p[0] = 1;
    memcpy(p + 1, "CD001", 5);
    put32(p + 158, 44);
    put32(p + 166, 2048);
    p = sector(44);
    p[0] = 46;
    put32(p + 2, 43);
    put32(p + 10, 100);
    p[32] = 12;
    memcpy(p + 33, "SYSTEM.CNF;1", 12);
    const char* boot = jp ? disc == 1 ? "SLPS_011.60" : "SLPS_011.61" : disc == 1 ? "SLUS_006.64" : "SLUS_006.69";
    snprintf((char*)sector(43), 2048, "BOOT = cdrom:\\%s;1\r\n", boot);
    p = sector(24);
    p[0] = 45;
    put32(p + 3, 2048);
    memset(p + 7, 255, 3);
    p = sector(40);
    memset(p, 255, 120);
    p[0] = 1;
    p[1] = 0;
    p[120] = (uint8_t)disc;
}
static int save(const char* path, size_t size) {
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(image, 1, size, f) == size;
    return fclose(f) == 0 && ok;
}
static int text(const char* path, const char* body) {
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    fputs(body, f);
    return fclose(f) == 0;
}
/* A BIOS image's stand-in: `size` zero bytes (512 KB: one the search takes). */
static int zeros(const char* path, size_t size) {
    static const uint8_t zero[0x80000];
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(zero, 1, size, f) == size;
    return fclose(f) == 0 && ok;
}

/* The drive's functions swap.c would want (not used here). */
int cdChangeDisc(const char* p) { (void)p; return 1; }
int cdInsertDisc(const char* p) { (void)p; return 1; }

int main(int argc, char** argv) {
    char root[1024], dir[1024], path[1024], out[4096];
    const char* given = argc > 1 ? argv[1] : "build/pc/setup-fixtures";
    if (given[0] == '/' || (given[0] && given[1] == ':')) {
        snprintf(root, sizeof root, "%s", given);
    } else {
        char* cwd = SDL_GetCurrentDirectory();
        snprintf(root, sizeof root, "%s%s", cwd ? cwd : "", given);
        SDL_free(cwd);
    }
    /* root/images/us1/US 1.cue + .bin, root/images/us2/u2.bin (no cue: the .bin),
     * root/images/jp1.cue + .bin, root/images/notes.cue (not an image),
     * root/images/deep/deeper/x.bin (JP Disc 2, two levels down), root/images/deep/deeper/deepest/more/y.bin
     * (four levels down: too deep), root/other/case/c.cue naming "C.BIN" for c.bin,
     * root/bios/{SCPH5501.BIN 512 KB, bios.bin small} */
    snprintf(path, sizeof path, "%s/bios/SCPH5501.BIN", root);
    SDL_RemovePath(path); /* (from an earlier run: made below, after the check without it) */
    snprintf(dir, sizeof dir, "%s/images/us1", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/images/us2", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/images/deep/deeper/deepest/more", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/other/case", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/bios", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/empty", root); CHECK(SDL_CreateDirectory(dir));
    fixture(1, 0);
    snprintf(path, sizeof path, "%s/images/us1/US 1.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/images/us1/US 1.cue", root);
    CHECK(text(path, "FILE \"US 1.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));
    fixture(2, 0);
    snprintf(path, sizeof path, "%s/images/us2/u2.bin", root); CHECK(save(path, sizeof image));
    fixture(1, 1);
    snprintf(path, sizeof path, "%s/images/jp1.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/images/jp1.cue", root);
    CHECK(text(path, "FILE \"jp1.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));
    snprintf(path, sizeof path, "%s/images/notes.cue", root); CHECK(text(path, "not a sheet\n"));
    fixture(2, 1);
    snprintf(path, sizeof path, "%s/images/deep/deeper/x.bin", root); CHECK(save(path, sizeof image));
    fixture(1, 0);
    snprintf(path, sizeof path, "%s/images/deep/deeper/deepest/more/y.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/other/case/c.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/other/case/c.cue", root);
    CHECK(text(path, "FILE \"C.BIN\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));

    CdSetupImage found[8];
    snprintf(dir, sizeof dir, "%s/images", root);
    int n = cdSetupFindImages(dir, found, 8);
    CHECK(n == 4); /* jp1.cue, us1/US 1.cue, us2/u2.bin, deep/deeper/x.bin: not notes.cue, not .../more/y.bin */
    CHECK(!strcmp(found[0].info.region, "US") && found[0].info.disc == 1 && strstr(found[0].path, "us1/US 1.cue"));
    CHECK(!strcmp(found[1].info.region, "US") && found[1].info.disc == 2 && strstr(found[1].path, "us2/u2.bin"));
    CHECK(!strcmp(found[2].info.region, "JP") && found[2].info.disc == 1 && strstr(found[2].path, "jp1.cue"));
    CHECK(!strcmp(found[3].info.region, "JP") && found[3].info.disc == 2 && strstr(found[3].path, "deeper/x.bin"));
    int first, other;
    CHECK(cdSetupPick(found, n, "US", &first, &other) && first == 0 && other == 1);
    CHECK(cdSetupPick(found, n, "JP", &first, &other) && first == 2 && other == 3);
    CHECK(cdSetupPick(found, n, NULL, &first, &other) && first == 0 && other == 1);
    CHECK(cdSetupPick(found + 1, 1, "US", &first, &other) && first == 0 && other == -1); /* Disc 2 alone */
    CHECK(!cdSetupPick(found + 2, 1, "US", &first, &other));
    CHECK(cdSetupFindImages(dir, found, 1) == 1);
    snprintf(dir, sizeof dir, "%s/other", root); /* a sheet made where names ignore case, two levels down */
    CHECK(cdSetupFindImages(dir, found, 8) == 1 && strstr(found[0].path, "case/c.cue"));
    snprintf(dir, sizeof dir, "%s/empty", root);
    CHECK(cdSetupFindImages(dir, found, 8) == 0);
    CHECK(cdSetupFindImages("/no/such/folder", found, 8) == 0);

    /* What the search left out, for the setup screen: root/leftout/{other.iso (2048-byte sectors, no disc in them),
     * foreign.img (raw length, not a disc), zero.bin (not a disc: a .bin is never named)}. */
    snprintf(dir, sizeof dir, "%s/leftout", root); CHECK(SDL_CreateDirectory(dir));
    memset(image, 0, sizeof image);
    snprintf(path, sizeof path, "%s/leftout/other.iso", root); CHECK(save(path, 80 * 2048));
    snprintf(path, sizeof path, "%s/leftout/foreign.img", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/leftout/zero.bin", root); CHECK(save(path, sizeof image));
    const CdSetupSkip* skip = NULL;
    int more = -1;
    CHECK(cdSetupFindImages(dir, found, 8) == 0);
    int skips = cdSetupSkipped(&skip, &more);
    CHECK(skips == 2 && more == 0 && skip != NULL);
    int iso = 0, img = 0, bin = 0;
    for (int i = 0; skip && i < skips; i++) {
        if (strstr(skip[i].path, "other.iso")) iso += skip[i].kind == CD_REFUSED_FOREIGN ? 1 : 100;
        if (strstr(skip[i].path, "foreign.img")) img += skip[i].kind == CD_REFUSED_FOREIGN ? 1 : 100;
        if (strstr(skip[i].path, "zero.bin")) bin++;
    }
    CHECK(iso == 1 && img == 1 && bin == 0); /* each once, with its kind */
    CHECK(cdRefusedImageText(CD_REFUSED_COOKED) && strstr(cdRefusedImageText(CD_REFUSED_COOKED), "2048-byte"));
    CHECK(cdRefusedImageText(CD_REFUSED_OTHER) == NULL);
    /* The setup screen's line for each: the file's name (not its folder) in the interface's text; a .chd/.pbp's
     * as "NAME: why"; a Windows path's name after its last backslash; cut short, still NUL-terminated. */
    char line[512];
    for (int i = 0; skip && i < skips; i++) {
        if (!strstr(skip[i].path, "foreign.img")) continue;
        memset(line, 'x', sizeof line);
        cdSetupSkipLine(skip[i].path, skip[i].kind, skip[i].why, line, sizeof line);
        CHECK(!strcmp(line, "foreign.img [translated: not Xenogears]"));
        CHECK(!strstr(line, "leftout"));
    }
    cdSetupSkipLine("/games/xg/disc.chd", CD_REFUSED_OTHER, "unsupported codec", line, sizeof line);
    CHECK(!strcmp(line, "disc.chd: unsupported codec"));
    cdSetupSkipLine("C:\\Games\\xg/sub\\Disc 1.pbp", CD_REFUSED_OTHER, "not a PS1 disc", line, sizeof line);
    CHECK(!strcmp(line, "Disc 1.pbp: not a PS1 disc"));
    cdSetupSkipLine("D:\\iso\\cooked.iso", CD_REFUSED_FOREIGN, "", line, sizeof line);
    CHECK(!strcmp(line, "cooked.iso [translated: not Xenogears]"));
    char tiny[6];
    memset(tiny, 'x', sizeof tiny);
    cdSetupSkipLine("/games/xg/disc.chd", CD_REFUSED_OTHER, "unsupported codec", tiny, sizeof tiny);
    CHECK(!strcmp(tiny, "disc."));
    memset(tiny, 'x', sizeof tiny);
    cdSetupSkipLine("/a/b.chd", CD_REFUSED_OTHER, "why", tiny, 1);
    CHECK(tiny[0] == '\0' && tiny[1] == 'x');
    /* The search for text images leaves the list as it is; a search of a clean folder empties it. */
    cdSetupFindTextImages(dir, found, 8);
    CHECK(cdSetupSkipped(&skip, &more) == 2);
    snprintf(dir, sizeof dir, "%s/empty", root);
    CHECK(cdSetupFindImages(dir, found, 8) == 0);
    CHECK(cdSetupSkipped(&skip, &more) == 0 && more == 0);

    /* The list keeps at most CD_SETUP_SKIP_MAX and counts the rest in `more`: root/many/skipNN.img, two more
     * zero-filled raw-length images (not a disc) than the list holds; a search of a clean folder after it resets
     * `more` to 0. */
    enum { MANY = CD_SETUP_SKIP_MAX + 2 };
    snprintf(dir, sizeof dir, "%s/many", root); CHECK(SDL_CreateDirectory(dir));
    memset(image, 0, sizeof image);
    for (int i = 0; i < MANY; i++) {
        snprintf(path, sizeof path, "%s/many/skip%02d.img", root, i); CHECK(save(path, sizeof image));
    }
    more = -1;
    CHECK(cdSetupFindImages(dir, found, 8) == 0);
    skips = cdSetupSkipped(&skip, &more);
    CHECK(skips == CD_SETUP_SKIP_MAX && more == MANY - CD_SETUP_SKIP_MAX && skip != NULL);
    int listed = 0;
    for (int i = 0; skip && i < skips; i++)
        if (strstr(skip[i].path, "/many/skip") && skip[i].kind == CD_REFUSED_FOREIGN) listed++;
    CHECK(listed == CD_SETUP_SKIP_MAX);
    snprintf(dir, sizeof dir, "%s/empty", root);
    CHECK(cdSetupFindImages(dir, found, 8) == 0);
    more = -1;
    CHECK(cdSetupSkipped(&skip, &more) == 0 && more == 0);
    for (int i = 0; i < MANY; i++) {
        snprintf(path, sizeof path, "%s/many/skip%02d.img", root, i); CHECK(SDL_RemovePath(path));
    }
    snprintf(dir, sizeof dir, "%s/many", root); CHECK(SDL_RemovePath(dir));

    /* A cooked Xenogears .iso (each raw sector's 2048 bytes of user data, one after another: CD001 at sector 16,
     * the identity at sector 23) the search left out is listed as cooked in a folder without sheets:
     * root/cooking/cooked/disc.iso, cut after sector 23 (no SYSTEM.CNF, no file table: refused; a whole one is a disc the
     * reader takes). */
    static uint8_t cooked[80 * 2048];
    fixture(1, 0);
    for (int i = 0; i < 80; i++) memcpy(cooked + i * 2048, sector(i), 2048);
    /* (two levels below root: the discovery near root/empty below must not find good.cue) */
    snprintf(dir, sizeof dir, "%s/cooking/cooked", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/cooking/cookedcue", root); CHECK(SDL_CreateDirectory(dir));
    /* root/cooking/cookedcue/{good.cue + good.bin (a raw disc), disc.iso (cooked), cooked.cue naming disc.iso} */
    snprintf(path, sizeof path, "%s/cooking/cookedcue/good.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/cooking/cookedcue/good.cue", root);
    CHECK(text(path, "FILE \"good.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));
    snprintf(path, sizeof path, "%s/cooking/cookedcue/cooked.cue", root);
    CHECK(text(path, "FILE \"disc.iso\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));
    memcpy(image, cooked, sizeof cooked);
    CdImageInfo refused;
    char refusedWhy[256];
    snprintf(path, sizeof path, "%s/cooking/cooked/disc.iso", root); CHECK(save(path, 24 * 2048));
    CHECK(!cdVerifyImage(path, &refused, refusedWhy, sizeof refusedWhy) && cdRefusedImageKind(path) == CD_REFUSED_COOKED);
    snprintf(path, sizeof path, "%s/cooking/cookedcue/disc.iso", root); CHECK(save(path, sizeof cooked));
    CHECK(cdRefusedImageKind(path) == CD_REFUSED_COOKED); /* (the image is one the verifier calls cooked) */
    snprintf(path, sizeof path, "%s/cooking/cookedcue/cooked.cue", root);
    CHECK(!cdVerifyImage(path, &refused, refusedWhy, sizeof refusedWhy) && cdRefusedImageKind(path) == CD_REFUSED_COOKED);
    snprintf(dir, sizeof dir, "%s/cooking/cooked", root);
    CHECK(cdSetupFindImages(dir, found, 8) == 0);
    skips = cdSetupSkipped(&skip, &more);
    CHECK(skips == 1 && more == 0 && skip != NULL);
    int cookedIso = 0;
    for (int i = 0; skip && i < skips; i++)
        if (strstr(skip[i].path, "cooked/disc.iso")) cookedIso += skip[i].kind == CD_REFUSED_COOKED ? 1 : 100;
    CHECK(cookedIso == 1); /* once, as cooked */
    /* Beside a cue sheet the search takes sheets alone: the valid one is found, and neither the .iso nor the sheet
     * naming it (refused, cooked) is listed. */
    snprintf(dir, sizeof dir, "%s/cooking/cookedcue", root);
    CHECK(cdSetupFindImages(dir, found, 8) == 1 && strstr(found[0].path, "cookedcue/good.cue"));
    skips = cdSetupSkipped(&skip, &more);
    int besideIso = 0, besideCue = 0;
    for (int i = 0; skip && i < skips; i++) {
        if (strstr(skip[i].path, "cookedcue/disc.iso")) besideIso++;
        if (strstr(skip[i].path, "cookedcue/cooked.cue")) besideCue++;
    }
    CHECK(skips == 0 && more == 0 && besideIso == 0 && besideCue == 0);

    /* A .chd or .pbp its reader refused is listed as other, with the reader's reason, in a folder without sheets
     * and beside a cue sheet alike: root/containers/sheetless/bad.chd and root/containers/withcue/{good.cue +
     * good.bin (a raw disc), bad.pbp}, the bad ones zero-filled (no container magic: one disc, refused). */
    snprintf(dir, sizeof dir, "%s/containers/sheetless", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/containers/withcue", root); CHECK(SDL_CreateDirectory(dir));
    fixture(1, 0);
    snprintf(path, sizeof path, "%s/containers/withcue/good.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/containers/withcue/good.cue", root);
    CHECK(text(path, "FILE \"good.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));
    memset(image, 0, sizeof image);
    snprintf(path, sizeof path, "%s/containers/sheetless/bad.chd", root); CHECK(save(path, 4096));
    snprintf(path, sizeof path, "%s/containers/withcue/bad.pbp", root); CHECK(save(path, 4096));
    snprintf(dir, sizeof dir, "%s/containers/sheetless", root);
    more = -1;
    CHECK(cdSetupFindImages(dir, found, 8) == 0);
    skips = cdSetupSkipped(&skip, &more);
    CHECK(skips == 1 && more == 0 && skip != NULL);
    int badChd = 0;
    for (int i = 0; skip && i < skips; i++)
        if (strstr(skip[i].path, "sheetless/bad.chd"))
            badChd += skip[i].kind == CD_REFUSED_OTHER && skip[i].why[0] != 0 ? 1 : 100;
    CHECK(badChd == 1); /* once, as other, with a reason */
    snprintf(dir, sizeof dir, "%s/containers/withcue", root);
    more = -1;
    CHECK(cdSetupFindImages(dir, found, 8) == 1 && strstr(found[0].path, "withcue/good.cue"));
    skips = cdSetupSkipped(&skip, &more);
    CHECK(skips == 1 && more == 0 && skip != NULL);
    int badPbp = 0;
    for (int i = 0; skip && i < skips; i++)
        if (strstr(skip[i].path, "withcue/bad.pbp"))
            badPbp += skip[i].kind == CD_REFUSED_OTHER && skip[i].why[0] != 0 ? 1 : 100;
    CHECK(badPbp == 1); /* once, as other, with a reason, while the sheet beside it is found */

    /* The search opens at most SEARCH_FOLDERS (400) folders: root/capped/{a/dNNN (250 empty folders), b/dNNN (160
     * empty folders), z/z.bin (a valid US Disc 1)}. A folder lists at most 256 names, so the empty ones are split
     * between a and b. In name order (any case) the search opens root/capped (1), a (2), a's 250 (3-252), b (253),
     * b's 160 (254-413), then z would be the 414th: past 400, so z.bin is not found. 414 folders in all, under 1000,
     * so a cap raised to 1000 (or none) finds it. Depth: capped 3, a/b/z 2, dNNN 1. The control, root/capctl/{a, b
     * (empty), z/z.bin}, is the same image one level down beside few folders: found. */
    enum { CAP_A = 250, CAP_B = 160 };
    snprintf(dir, sizeof dir, "%s/capped/z", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/capctl/a", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/capctl/b", root); CHECK(SDL_CreateDirectory(dir));
    snprintf(dir, sizeof dir, "%s/capctl/z", root); CHECK(SDL_CreateDirectory(dir));
    for (int i = 0; i < CAP_A + CAP_B; i++) {
        snprintf(dir, sizeof dir, "%s/capped/%s/d%03d", root, i < CAP_A ? "a" : "b", i < CAP_A ? i : i - CAP_A);
        CHECK(SDL_CreateDirectory(dir));
    }
    fixture(1, 0);
    snprintf(path, sizeof path, "%s/capped/z/z.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/capctl/z/z.bin", root); CHECK(save(path, sizeof image));
    snprintf(dir, sizeof dir, "%s/capped", root);
    CHECK(cdSetupFindImages(dir, found, 8) == 0); /* z is the 414th folder: not opened */
    snprintf(dir, sizeof dir, "%s/capctl", root);
    CHECK(cdSetupFindImages(dir, found, 8) == 1 && strstr(found[0].path, "capctl/z/z.bin"));
    snprintf(path, sizeof path, "%s/capped/z/z.bin", root); CHECK(SDL_RemovePath(path));
    snprintf(path, sizeof path, "%s/capctl/z/z.bin", root); CHECK(SDL_RemovePath(path));
    for (int i = 0; i < CAP_A + CAP_B; i++) {
        snprintf(dir, sizeof dir, "%s/capped/%s/d%03d", root, i < CAP_A ? "a" : "b", i < CAP_A ? i : i - CAP_A);
        CHECK(SDL_RemovePath(dir));
    }
    const char* capDirs[] = {"capped/a", "capped/b", "capped/z", "capped", "capctl/a", "capctl/b", "capctl/z", "capctl"};
    for (size_t i = 0; i < sizeof capDirs / sizeof capDirs[0]; i++) {
        snprintf(dir, sizeof dir, "%s/%s", root, capDirs[i]); CHECK(SDL_RemovePath(dir));
    }

    /* Hidden names (a leading dot) are left out of the search, files and folders alike: root/hidden/{visible.bin
     * (a valid US Disc 1), .hidden.bin (a valid US Disc 2), .cache/{c.cue + c.bin} (a valid JP Disc 1)}. Only
     * visible.bin is found. Removed afterwards: root's folders are searched by the discovery below. */
    snprintf(dir, sizeof dir, "%s/hidden/.cache", root); CHECK(SDL_CreateDirectory(dir));
    fixture(1, 0);
    snprintf(path, sizeof path, "%s/hidden/visible.bin", root); CHECK(save(path, sizeof image));
    fixture(2, 0);
    snprintf(path, sizeof path, "%s/hidden/.hidden.bin", root); CHECK(save(path, sizeof image));
    fixture(1, 1);
    snprintf(path, sizeof path, "%s/hidden/.cache/c.bin", root); CHECK(save(path, sizeof image));
    snprintf(path, sizeof path, "%s/hidden/.cache/c.cue", root);
    CHECK(text(path, "FILE \"c.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"));
    snprintf(dir, sizeof dir, "%s/hidden", root);
    int hiddenFound = cdSetupFindImages(dir, found, 8);
    CHECK(hiddenFound == 1);
    CHECK(hiddenFound >= 1 && strstr(found[0].path, "hidden/visible.bin") != NULL);
    const char* hiddenPaths[] = {"hidden/.cache/c.cue", "hidden/.cache/c.bin", "hidden/.cache", "hidden/.hidden.bin",
                                 "hidden/visible.bin", "hidden"};
    for (size_t i = 0; i < sizeof hiddenPaths / sizeof hiddenPaths[0]; i++) {
        snprintf(path, sizeof path, "%s/%s", root, hiddenPaths[i]); CHECK(SDL_RemovePath(path));
    }

    /* Discovery near a path: its folder, the one above it, the folders in them. */
    snprintf(path, sizeof path, "%s/images/us1/gone.cue", root);
    const char* near[] = {path};
    CHECK(cdSetupDiscover("US", near, 1, out) && strstr(out, "us1/US 1.cue"));
    CHECK(cdSetupDiscover("JP", near, 1, out) && strstr(out, "jp1.cue"));
    /* (the current folder is searched too: an empty one) */
    snprintf(dir, sizeof dir, "%s/empty", root);
    CHECK(chdir(dir) == 0);
    snprintf(path, sizeof path, "%s/empty/gone.cue", root);
    /* the folder above (root) and the folders in it (root/images): not root/images/us1 */
    CHECK(cdSetupDiscover("JP", near, 1, out) && strstr(out, "jp1.cue"));
    CHECK(!cdSetupDiscover("US", near, 1, out));

    /* BIOS: by name (any case), 512 KB only; a file given is taken as it is. */
    memset(image, 0, sizeof image);
    snprintf(path, sizeof path, "%s/bios/bios.bin", root); CHECK(save(path, 1000));
    snprintf(dir, sizeof dir, "%s/bios", root);
    CHECK(!cdSetupFindBios(dir, out, sizeof out));
    FILE* f;
    snprintf(path, sizeof path, "%s/bios/SCPH5501.BIN", root);
    f = fopen(path, "wb"); CHECK(f != NULL);
    for (int i = 0; i < 0x80000 / 1024; i++) fwrite(image, 1, 1024, f);
    CHECK(fclose(f) == 0);
    CHECK(cdSetupFindBios(dir, out, sizeof out) && strstr(out, "SCPH5501.BIN"));
    CHECK(cdSetupIsBios(path) && cdSetupFindBios(path, out, sizeof out) && !strcmp(out, path));
    snprintf(path, sizeof path, "%s/bios/bios.bin", root);
    CHECK(!cdSetupIsBios(path) && !cdSetupIsBios("") && !cdSetupIsBios(NULL));
    CHECK(!cdSetupFindBios("/no/such/folder", out, sizeof out));

    /* A BIOS is found among any number of files, by the order of the usual names and not the folder's:
     * root/fullbios/{a000.txt to a299.txt, scph7001.bin, SCPH5501.BIN, scph1001.bin, z000.txt to z299.txt}, made in
     * that order. A folder is listed in the order its files were made, in reverse or by hash: in the first two, 300
     * names (more than a Listing's 256) come before the BIOS files, and the one to be found is between the others.
     * SCPH5501, 7001, 1001 is their order in both builds' lists. Removed afterwards: root's folders are searched by
     * cdSetupFirst below. */
    enum { FULL = 300 };
    snprintf(dir, sizeof dir, "%s/fullbios", root); CHECK(SDL_CreateDirectory(dir));
    for (int i = 0; i < FULL; i++) {
        snprintf(path, sizeof path, "%s/fullbios/a%03d.txt", root, i); CHECK(text(path, ""));
    }
    char best[1024], next[1024], last[1024];
    snprintf(next, sizeof next, "%s/fullbios/scph7001.bin", root); CHECK(zeros(next, 0));
    snprintf(best, sizeof best, "%s/fullbios/SCPH5501.BIN", root); CHECK(zeros(best, 0x80000));
    snprintf(last, sizeof last, "%s/fullbios/scph1001.bin", root); CHECK(zeros(last, 0));
    for (int i = 0; i < FULL; i++) {
        snprintf(path, sizeof path, "%s/fullbios/z%03d.txt", root, i); CHECK(text(path, ""));
    }
    CHECK(cdSetupFindBios(dir, out, sizeof out) && !strcmp(out, best)); /* the only one of 512 KB */
    CHECK(zeros(next, 0x80000) && zeros(last, 0x80000));
    CHECK(cdSetupFindBios(dir, out, sizeof out) && !strcmp(out, best)); /* all three valid: the first name */
    CHECK(zeros(best, 0x80000 - 1));
    CHECK(cdSetupFindBios(dir, out, sizeof out) && !strcmp(out, next)); /* one byte short: the next name */
    CHECK(SDL_RemovePath(best) && SDL_RemovePath(next) && SDL_RemovePath(last));
    for (int i = 0; i < FULL; i++) {
        snprintf(path, sizeof path, "%s/fullbios/a%03d.txt", root, i); CHECK(SDL_RemovePath(path));
        snprintf(path, sizeof path, "%s/fullbios/z%03d.txt", root, i); CHECK(SDL_RemovePath(path));
    }
    CHECK(SDL_RemovePath(dir));

    /* Unattended runs never wait for the setup screen. */
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_HEADLESS", "1", true);
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_UI_SCRIPT");
    CHECK(!cdSetupInteractive());
    CHECK(cdSetupFirst(NULL, "/no/such/image.cue", "US", out) == 0);
    snprintf(path, sizeof path, "%s/images/us1/US 1.cue", root);
    CHECK(cdSetupFirst(NULL, path, "US", out) == CD_SETUP_OK);
    CHECK(cdSetupFirst(NULL, path, "JP", out) == 0); /* the wrong release */
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_UI_SCRIPT", "x", true);
    CHECK(cdSetupInteractive());
    snprintf(path, sizeof path, "%s/images/us1/gone.cue", root);
    CHECK(cdSetupFirst(NULL, path, "US", out) == CD_SETUP_FOUND && strstr(out, "us1/US 1.cue"));
    snprintf(path, sizeof path, "%s/nowhere/gone.cue", root);
    CHECK(cdSetupFirst(NULL, path, "JP", out) == CD_SETUP_FOUND); /* root/images is a folder in root */
    CHECK(cdSetupFirst(NULL, "/no/such/x/image.cue", "US", out) == CD_SETUP_NONE && out[0] == 0);
    printf("disc setup: %d checks passed\n", checks);
    return 0;
}
