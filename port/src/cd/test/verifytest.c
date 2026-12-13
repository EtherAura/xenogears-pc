#include "cd/cd_internal.h"
#include "system/settings.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static int checks, driveCalls;
#include "test/check.h"
int cdChangeDisc(const char* p) {
    (void)p;
    driveCalls++;
    return 1;
}
int cdInsertDisc(const char* p) {
    (void)p;
    driveCalls++;
    return 1;
}
double hwNow(void) {
    return 0;
}
void hwScheduleAt(double when, void (*callback)(void*), void* arg) {
    (void)when;
    callback(arg); /* the next safe point: at once */
}
void hwEventHandler(void (*fn)(void*)) { (void)fn; } /* (swap.c's HW_EVENT_HANDLER) */
static uint8_t image[80 * 2352];
static uint8_t* sector(int i) {
    return image + i * 2352 + 24;
}
/* Byte `at` of the file table (sectors 24 to 39, 2048 bytes each). */
static uint8_t* tableByte(int at) {
    return sector(24 + at / 2048) + at % 2048;
}
static void put32(uint8_t* p, unsigned n) {
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(n >> (8 * i));
}
static void fixture(int disc, int jp) {
    memset(image, 0, sizeof image);
    for (int i = 0; i < 80; i++)
        image[i * 2352 + 15] = 2;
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
static int save(const char* path) {
    FILE* f = fopen(path, "wb");
    if (!f)
        return 0;
    int ok = fwrite(image, 1, sizeof image, f) == sizeof image;
    return fclose(f) == 0 && ok;
}
static int textIndex(const char* path, CdImageInfo* info, char* why, size_t size) {
    uint8_t table[CD_FILE_TABLE_BYTES], dirs[CD_DIRECTORY_BYTES];
    CdDisc* disc = discOpen(path);
    if (!disc) return 0;
    int ok = cdReadImageIndex(disc, 1, info, table, dirs, why, size);
    discClose(disc);
    return ok;
}
/* A probe thread's failed open (movievideo.c compareMovies): its own error
 * text, the missing file's. */
static int SDLCALL openMissing(void* path) {
    CdDisc* d = discOpen(path);
    if (d != NULL) {
        discClose(d);
    }
    return d == NULL && strstr(discLastError(), "missing.bin") != NULL;
}

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : "build/pc/discverify-fixtures";
    CHECK(SDL_CreateDirectory(dir));
    char paths[4][1024], bad[1024], cue[1024], why[1024];
    CdImageInfo info[2];
    for (int i = 0; i < 4; i++) {
        snprintf(paths[i], sizeof paths[i], "%s/%s%d.bin", dir, i < 2 ? "us" : "jp", 1 + (i & 1));
        fixture(1 + (i & 1), i >= 2);
        CHECK(save(paths[i]));
        CHECK(cdVerifyImage(paths[i], &info[0], why, sizeof why));
        CHECK(info[0].disc == 1 + (i & 1) && info[0].entries == 1 && info[0].sectors == 80);
        CHECK(!strcmp(info[0].region, i < 2 ? "US" : "JP"));
        CHECK(!strcmp(info[0].exe, info[0].boot)); /* the release boots the game's executable */
        CHECK(!info[0].release); /* not the release's file table */
    }
    /* The tables the game executable embeds (cdReadExeTables, cd/boot.c): none without the file in the ISO root,
     * then its +0x804 and +0x8804, read through the root's record for the boot file. */
    {
        uint8_t table[CD_FILE_TABLE_BYTES], dirs[CD_EXE_DIRECTORY_BYTES];
        fixture(1, 0);
        CHECK(save(paths[0]));
        CdDisc* d = discOpen(paths[0]);
        CHECK(d != NULL && !cdReadExeTables(d, table, dirs));
        discClose(d);
        uint8_t* rec = sector(44) + 46;
        rec[0] = 48;
        put32(rec + 2, 50);
        put32(rec + 10, 0x8884);
        rec[32] = 13;
        memcpy(rec + 33, "SLUS_006.64;1", 13);
        for (int o = 0x804; o < 0x8884; o++) sector(50 + o / 2048)[o % 2048] = (uint8_t)(o * 7 + 3);
        CHECK(save(paths[0]));
        d = discOpen(paths[0]);
        CHECK(d != NULL && cdReadExeTables(d, table, dirs));
        discClose(d);
        int same = 1;
        for (int o = 0; o < CD_FILE_TABLE_BYTES; o++) same &= table[o] == (uint8_t)((o + 0x804) * 7 + 3);
        for (int o = 0; o < CD_EXE_DIRECTORY_BYTES; o++) same &= dirs[o] == (uint8_t)((o + 0x8804) * 7 + 3);
        CHECK(same);
        fixture(1, 0);
        CHECK(save(paths[0]));
    }
    /* The same disc as a cooked .iso (each sector's 2048 bytes of user data) and as a MODE2/2336 image, alone and
     * in cue sheets, reads as the raw one (disc.c). In the cooked one a movie's audio sector, beside a picture's,
     * gets audio's subheader and the mark of its lost sound groups, a picture's sector a picture's. */
    {
        static const uint8_t audio[4] = {1, 1, 0x64, 0x01}, picture[4] = {1, 1, 0x42, 0x80};
        fixture(1, 0);
        for (int i = 60; i < 69; i++) {
            uint8_t* raw = image + i * 2352;
            memcpy(raw + 16, i == 67 ? audio : picture, 4);
            memcpy(raw + 20, i == 67 ? audio : picture, 4);
            for (int k = 0; k < 2048; k++) sector(i)[k] = (uint8_t)(k * 13 + i);
            if (i == 67) {
                for (int g = 0; g < 18; g++)
                    for (int k = 0; k < 16; k++) raw[24 + g * 128 + k] = (uint8_t)(0x12 + (k & 3));
            } else {
                memcpy(sector(i), "\x60\x01\x01\x80", 4);
            }
        }
        CHECK(save(paths[0]));
        char cooked[1024], m2336[1024], sheet[1024];
        snprintf(cooked, sizeof cooked, "%s/us1 cooked.iso", dir);
        snprintf(m2336, sizeof m2336, "%s/us1 2336.img", dir);
        FILE* c = fopen(cooked, "wb");
        FILE* m = fopen(m2336, "wb");
        for (int i = 0; c && m && i < 80; i++) {
            fwrite(image + i * 2352 + 24, 1, 2048, c);
            fwrite(image + i * 2352 + 16, 1, 2336, m);
        }
        CHECK(c && m && fclose(c) == 0 && fclose(m) == 0);
        const char* sheets[2][2] = {{"us1 cooked.cue", "FILE \"us1 cooked.iso\" BINARY\n TRACK 01 MODE1/2048\n"},
                                    {"us1 2336.cue", "FILE \"us1 2336.img\" BINARY\n TRACK 01 MODE2/2336\n"}};
        const char* images[4] = {cooked, m2336, sheet, sheet};
        for (int k = 0; k < 4; k++) {
            if (k >= 2) {
                snprintf(sheet, sizeof sheet, "%s/%s", dir, sheets[k - 2][0]);
                FILE* f = fopen(sheet, "w");
                CHECK(f && fprintf(f, "%s  INDEX 01 00:00:00\n", sheets[k - 2][1]) > 0 && fclose(f) == 0);
            }
            CHECK(cdVerifyImage(images[k], &info[0], why, sizeof why) && info[0].disc == 1 && info[0].entries == 1 &&
                  info[0].sectors == 80 && !strcmp(info[0].region, "US"));
            CdDisc* d = discOpen(images[k]);
            int cookedOne = k == 0 || k == 2, same = d != NULL && discCooked(d) == cookedOne;
            uint8_t raw[2352];
            for (int i = 0; same && i < 80; i++) {
                const uint8_t* want = image + i * 2352;
                same = discRead(d, i, raw) && raw[15] == 2 && !memcmp(raw + 24, want + 24, 2048);
                if (same && (!cookedOne || (i >= 60 && i < 69))) same = !memcmp(raw + 16, want + 16, 8);
                if (same && cookedOne)
                    same = !memcmp(raw + 24 + 18 * 128, CD_XA_LOST_MARK, sizeof CD_XA_LOST_MARK - 1) == (i == 67);
                if (same && !cookedOne) same = !memcmp(raw + 16, want + 16, 2336);
            }
            CHECK(same);
            discClose(d);
        }
        /* A sheet's track type must fit its file. */
        FILE* f = fopen(sheet, "w");
        CHECK(f && fprintf(f, "FILE \"us1 cooked.iso\" BINARY\n TRACK 01 MODE2/2336\n  INDEX 01 00:00:00\n") > 0 &&
              fclose(f) == 0);
        CHECK(discOpen(sheet) == NULL && strstr(discLastError(), "2336-byte sectors"));
        fixture(1, 0);
        CHECK(save(paths[0]));
    }
    CHECK(cdVerifyPair(paths[0], paths[1], "US", info, why, sizeof why));
    CHECK(cdVerifyPair(paths[1], paths[0], "US", info, why, sizeof why));
    CHECK(cdVerifyPair(paths[2], paths[3], "JP", info, why, sizeof why));
    CHECK(cdVerifyPair(paths[0], NULL, "US", info, why, sizeof why));
    CHECK(!cdVerifyPair(paths[2], NULL, "US", info, why, sizeof why) && strstr(why, "requires US"));
    CHECK(!cdVerifyPair(paths[0], paths[0], NULL, info, why, sizeof why) && strstr(why, "same disc"));
    CHECK(!cdVerifyPair(paths[0], paths[3], NULL, info, why, sizeof why) && strstr(why, "different regions"));
    CHECK(!cdVerifyImage("", &info[0], why, sizeof why));
    snprintf(bad, sizeof bad, "%s/bad.bin", dir);
    snprintf(cue, sizeof cue, "%s/bad.cue", dir);
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why));
    FILE* f = fopen(cue, "wb");
    CHECK(f != NULL);
    fprintf(f, "FILE \"missing.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n");
    CHECK(fclose(f) == 0);
    CHECK(!cdVerifyImage(cue, &info[0], why, sizeof why) && strstr(why, "missing.bin"));
    f = fopen(cue, "wb"); CHECK(f != NULL);
    fprintf(f, "FILE \"us1.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 999999999999999999999:00:00\n");
    CHECK(fclose(f) == 0);
    CHECK(!cdVerifyImage(cue, &info[0], why, sizeof why) && strstr(why, "bad INDEX"));
    f = fopen(cue, "wb"); CHECK(f != NULL);
    fprintf(f, "FILE \"us1.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:99:00\n");
    CHECK(fclose(f) == 0);
    CHECK(!cdVerifyImage(cue, &info[0], why, sizeof why) && strstr(why, "bad INDEX"));
    /* A bad PREGAP or POSTGAP, or one before any TRACK, names the sheet's line. */
    f = fopen(cue, "wb"); CHECK(f != NULL);
    fprintf(f, "FILE \"us1.bin\" BINARY\nTRACK 01 MODE2/2352\nPREGAP 00:99:00\nINDEX 01 00:00:00\n");
    CHECK(fclose(f) == 0);
    CHECK(!cdVerifyImage(cue, &info[0], why, sizeof why) && strstr(why, "bad PREGAP") && strstr(why, "bad.cue:3:"));
    f = fopen(cue, "wb"); CHECK(f != NULL);
    fprintf(f, "FILE \"us1.bin\" BINARY\nTRACK 01 MODE2/2352\nPOSTGAP xx\nINDEX 01 00:00:00\n");
    CHECK(fclose(f) == 0);
    CHECK(!cdVerifyImage(cue, &info[0], why, sizeof why) && strstr(why, "bad POSTGAP") && strstr(why, "bad.cue:3:"));
    f = fopen(cue, "wb"); CHECK(f != NULL);
    fprintf(f, "FILE \"us1.bin\" BINARY\nREM before any track\nPREGAP 00:00:02\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n");
    CHECK(fclose(f) == 0);
    CHECK(discOpen(cue) == NULL && strstr(discLastError(), "bad PREGAP") && strstr(discLastError(), "bad.cue:3:"));
    /* Sheets the parser refuses, over one 301056-byte file: 128 raw sectors or 147 cooked ones. */
    char mixed[1024];
    snprintf(mixed, sizeof mixed, "%s/mixed.bin", dir);
    f = fopen(mixed, "wb");
    static const uint8_t zeros[2352];
    int wrote = f != NULL;
    for (int i = 0; wrote && i < 128; i++) wrote = fwrite(zeros, 1, sizeof zeros, f) == sizeof zeros;
    CHECK(f && fclose(f) == 0 && wrote);
    static const char* const refused[][2] = {
        {"FILE \"mixed.bin\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:00:00\n", "only BINARY files"},
        {"TRACK 01 MODE2/2352\nFILE \"mixed.bin\" BINARY\nINDEX 01 00:00:00\n", "bad TRACK"},
        {"FILE \"mixed.bin\" BINARY\nTRACK 01 MODE1/2340\nINDEX 01 00:00:00\n", "track type MODE1/2340 not supported"},
        {"FILE \"mixed.bin\" BINARY\nTRACK 01 CDG\nINDEX 01 00:00:00\n", "track type CDG not supported"},
        {"FILE \"mixed.bin\" BINARY\n", "has no tracks"},
        {"FILE \"mixed.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 00 00:00:00\n", "track 1 has no INDEX 01"},
        {"FILE \"mixed.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\nTRACK 02 MODE1/2048\nINDEX 01 00:01:00\n",
         "holds tracks of 2352- and 2048-byte sectors"}};
    for (size_t k = 0; k < sizeof refused / sizeof refused[0]; k++) {
        f = fopen(cue, "wb"); CHECK(f != NULL);
        CHECK(f && fprintf(f, "%s", refused[k][0]) > 0 && fclose(f) == 0);
        CHECK(discOpen(cue) == NULL && strstr(discLastError(), refused[k][1]));
    }
    fixture(1, 0);
    image[23 * 2352 + 15] = 1;
    CHECK(save(bad));
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why) && strstr(why, "identity"));
    fixture(1, 0);
    sector(44)[0] = 4;
    CHECK(save(bad));
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why) && strstr(why, "SYSTEM.CNF"));
    fixture(1, 0);
    sector(44)[32] = 200;
    CHECK(save(bad));
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why));
    fixture(1, 0);
    put32(sector(24) + 3, 0x7FFFFFFF);
    CHECK(save(bad));
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why) && strstr(why, "beyond"));
    /* A regular file in slot 280 must still fit, even on a text source. */
    fixture(1, 0);
    memset(sector(24) + 7, 0, 7);
    uint8_t* entry = sector(24) + 280 * 7;
    entry[0] = 79;
    put32(entry + 3, 2048);
    memset(entry + 7, 255, 3);
    CHECK(save(bad) && textIndex(bad, &info[0], why, sizeof why) && !info[0].atelierFrench);
    f = fopen(bad, "wb");
    CHECK(f && fwrite(image, 2352, 79, f) == 79 && fclose(f) == 0);
    CHECK(!textIndex(bad, &info[0], why, sizeof why) && strstr(why, "beyond"));
    /* A mod's code in the entries the release leaves empty (280 to 381; a Perfect Works release no table names
     * yet): read past the image by the dozen it is masked and the disc plays unnamed; a few past the image are
     * files of an image cut short. */
    for (int many = 40; many >= 8; many -= 32) {
        fixture(1, 0);
        memset(sector(24) + 7, 0, 7);
        for (int i = 0; i < many; i++) {
            static const uint8_t code[7] = {0x00, 0xa4, 0xaf, 0x0e, 0x00, 0x40, 0x10}; /* past the image */
            for (int k = 0; k < 7; k++) *tableByte((283 + i) * 7 + k) = code[k];
        }
        for (int k = 0; k < 3; k++) *tableByte((283 + many) * 7 + k) = 255;
        CHECK(save(bad));
        if (many > 8) {
            CHECK(cdVerifyImage(bad, &info[0], why, sizeof why) && info[0].mod == NULL && !info[0].perfectWorks);
        } else {
            CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why) && strstr(why, "beyond"));
        }
    }
    fixture(1, 0);
    sector(40)[120] = 2;
    CHECK(save(bad));
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why) && strstr(why, "mismatch"));
    fixture(1, 0);
    memset(sector(40), 255, 120);
    CHECK(save(bad));
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why));
    fixture(1, 0);
    sector(40)[0] = 2;
    CHECK(save(bad));
    CHECK(!cdVerifyImage(bad, &info[0], why, sizeof why) && strstr(why, "directory"));
    CHECK(cdImageSibling("/Disc 1/x Disc 1.cue", bad, sizeof bad) && !strcmp(bad, "/Disc 2/x Disc 2.cue"));
    CHECK(!cdImageSibling("x.cue", bad, sizeof bad));
    CHECK(!cdImageSibling("Disc 1.cue", bad, 2));
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_SETTINGS", "none", true);
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_DISC2", paths[1], true);
    cdSwapInit(paths[0]);
    CHECK(!strcmp(cdSwapPath(1), paths[1]));
    CHECK(!cdSwapSetOther(paths[0]) && !strcmp(cdSwapPath(1), paths[1]));
    CHECK(!cdSwapSetOther(paths[3]) && !strcmp(cdSwapPath(1), paths[1]));
    CHECK(settingsOverride("disc2") != NULL); /* rejection did not change settings */
    /* The other disc by what is on it, whatever its name: the image's folder, the one above and the
     * folders in that; a folder without sheets offers its raw images; another release's is passed over. */
    char named[2][1100], first[1200], second[1200], other[1200];
    snprintf(named[0], sizeof named[0], "%s/named/one", dir);
    snprintf(named[1], sizeof named[1], "%s/named/two", dir);
    CHECK(SDL_CreateDirectory(named[0]) && SDL_CreateDirectory(named[1]));
    snprintf(first, sizeof first, "%s/Xenogears CD1.bin", named[0]);
    fixture(1, 0);
    CHECK(save(first));
    snprintf(first, sizeof first, "%s/Xenogears CD1.cue", named[0]);
    f = fopen(first, "wb");
    CHECK(f != NULL);
    fprintf(f, "FILE \"Xenogears CD1.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n");
    CHECK(fclose(f) == 0);
    snprintf(other, sizeof other, "%s/SLPS_011.61.bin", named[1]); /* first in name order: Japanese */
    fixture(2, 1);
    CHECK(save(other));
    snprintf(second, sizeof second, "%s/SLUS_006.69.bin", named[1]);
    fixture(2, 0);
    CHECK(save(second));
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_DISC2", "", true);
    cdSwapInit(first);
    CHECK(cdSwapPath(1) != NULL && !strcmp(cdSwapPath(1), second) && cdSwapOtherNumber() == 2);
    /* The game waits for it (a Stop, then Getstat polls): in at the 4th poll, the drive's disc 1 then the other. */
    cdSwapNoteCommand(CDC_STOP);
    for (int i = 0; i < 3; i++) cdSwapNoteCommand(CDC_NOP);
    CHECK(cdSwapWanted() && driveCalls == 0);
    cdSwapNoteCommand(CDC_NOP);
    CHECK(driveCalls == 1 && !strcmp(cdSwapPath(0), second) && !strcmp(cdSwapPath(1), first));
    CHECK(cdSwapOtherNumber() == 1 && !cdSwapTakeMissing() && !cdSwapWanted());
    /* No other disc: an image named as its pair but of another release is not it, nor one-disc use's
     * blocker; the game's wait asks the player, once; one chosen then goes in at the next poll. */
    char automatic[2][1100];
    snprintf(automatic[0], sizeof automatic[0], "%s/alone/x/Disc 1.bin", dir);
    snprintf(automatic[1], sizeof automatic[1], "%s/alone/x/Disc 2.bin", dir);
    snprintf(other, sizeof other, "%s/alone/x", dir);
    CHECK(SDL_CreateDirectory(other));
    fixture(1, 0);
    CHECK(save(automatic[0]));
    fixture(2, 1);
    CHECK(save(automatic[1]));
    driveCalls = 0;
    cdSwapInit(automatic[0]);
    CHECK(cdSwapPath(1) == NULL);
    CHECK(cdSwapSetOther("")); /* invalid automatically found images do not block one-disc use */
    CHECK(cdSwapPath(1) == NULL && cdSwapOtherNumber() == 2);
    cdSwapNoteCommand(CDC_STOP);
    for (int i = 0; i < 3; i++) cdSwapNoteCommand(CDC_NOP);
    CHECK(!cdSwapTakeMissing());
    cdSwapNoteCommand(CDC_NOP);
    CHECK(cdSwapTakeMissing() && !cdSwapTakeMissing());
    for (int i = 0; i < 8; i++) cdSwapNoteCommand(CDC_NOP); /* asked once a wait */
    CHECK(!cdSwapTakeMissing() && driveCalls == 0);
    CHECK(!cdSwapSetOther(automatic[1]) && cdSwapPath(1) == NULL);
    CHECK(cdSwapSetOther(paths[1]) && driveCalls == 0);
    cdSwapNoteCommand(CDC_NOP);
    CHECK(driveCalls == 1 && !strcmp(cdSwapPath(0), paths[1]) && !strcmp(cdSwapPath(1), automatic[0]));
    /* A new wait with the disc wrong again: the other one goes in again (no question). */
    cdSwapNoteCommand(CDC_STOP);
    for (int i = 0; i < 4; i++) cdSwapNoteCommand(CDC_NOP);
    CHECK(driveCalls == 2 && !strcmp(cdSwapPath(0), automatic[0]) && !cdSwapTakeMissing());
    driveCalls = 0;
    /* The other release's discs beside the game's (cd/regional.c's Japanese
     * audio, system/gametext.c): the image's folder, the one above and the
     * folders in that, whatever the build tree. */
    static const char* const besideNames[4] = {"beside", "beside/USA (Disc 1)", "beside/Japan (Disc 1)",
                                               "beside/Japan (Disc 2)"};
    char beside[4][1200], found[1300];
    for (int i = 0; i < 4; i++) {
        snprintf(beside[i], sizeof beside[i], "%s/%s", dir, besideNames[i]);
        CHECK(SDL_CreateDirectory(beside[i]));
        if (i == 0) continue;
        snprintf(found, sizeof found, "%s/game.bin", beside[i]);
        fixture(i == 3 ? 2 : 1, i >= 2);
        CHECK(save(found));
        snprintf(found, sizeof found, "%s/game.cue", beside[i]);
        f = fopen(found, "wb");
        CHECK(f != NULL);
        fprintf(f, "FILE \"game.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n");
        CHECK(fclose(f) == 0);
    }
    char game[1300], want[1300];
    snprintf(game, sizeof game, "%s/game.cue", beside[1]);
    for (int d = 1; d <= 2; d++) {
        snprintf(want, sizeof want, "%s/game.cue", beside[1 + d]);
        CHECK(cdFindImageBeside(game, "JP", d, found, sizeof found) && !strcmp(found, want));
    }
    CHECK(cdFindImageBeside(game, "US", 1, found, sizeof found) && !strcmp(found, game));
    CHECK(!cdFindImageBeside(game, "US", 2, found, sizeof found));
    /* The release's own disc only: a table not the release's is no use as one (system/wordpictures.c). */
    CHECK(!cdFindReleaseBeside(game, "US", 1, found, sizeof found));
    CHECK(!cdFindImageBeside("", "JP", 1, found, sizeof found) && !cdFindImageBeside(NULL, "JP", 1, found, sizeof found));
    /* An image picked as an open file (Android: /proc/self/fd/N) has no folder to search: walking
     * /proc/self (its root is /) never ended (xg-upqh). */
    CHECK(!cdFindImageBeside("/proc/self/fd/0", "JP", 1, found, sizeof found));
    /* Optional compatibility check with player-provided Atelier 1.1 images, Perfect Works 0.11.4 full presets
     * given as pw:<path> (xg-g0ra.7), 737's Chinese J2C 1.21 images as j2c:<path>, Megera's Russian discs as
     * ru:<path> and Atelier's undub of the US discs as undub:<path>: read as text sources and named, and game discs
     * too, whose data plays on the port's code (xg-mrj.4.9). The release's own discs as release:<path>, and any
     * other disc as other:<path> (a mod no table names: Perfect Works' story preset), which is not the release. */
    for (int i = 2; i < argc; i++) {
        if (!strncmp(argv[i], "release:", 8) || !strncmp(argv[i], "other:", 6)) {
            int release = argv[i][0] == 'r';
            CHECK(cdVerifyImage(argv[i] + (release ? 8 : 6), &info[0], why, sizeof why) && info[0].release == release);
            continue;
        }
        if (!strncmp(argv[i], "ru:", 3)) {
            CHECK(textIndex(argv[i] + 3, &info[0], why, sizeof why) && info[0].megeraRussian &&
                  !strcmp(info[0].region, "US") && !info[0].atelierFrench && !info[0].perfectWorks);
            /* Its executable keeps the file table the game reads through (the sectors' is the release's) */
            CHECK(cdVerifyImage(argv[i] + 3, &info[0], why, sizeof why) && info[0].megeraRussian &&
                  !strcmp(info[0].exe, "XENOGEAR.EXE") && info[0].mod != NULL && !info[0].modPlays &&
                  info[0].language != NULL && !strcmp(info[0].language, "ru") && !info[0].release);
            uint8_t* table = malloc(CD_FILE_TABLE_BYTES);
            uint8_t* index = malloc(CD_FILE_TABLE_BYTES + CD_DIRECTORY_BYTES);
            uint8_t dirs[CD_EXE_DIRECTORY_BYTES];
            CdDisc* d = discOpen(argv[i] + 3);
            CHECK(d != NULL && table != NULL && index != NULL && cdReadExeTables(d, table, dirs) &&
                  cdReadImageIndex(d, 0, &info[1], index, index + CD_FILE_TABLE_BYTES, why, sizeof why) &&
                  !memcmp(table, index, CD_FILE_TABLE_BYTES));
            uint8_t sector[CD_RAW_SECTOR];
            CHECK(d != NULL && discRead(d, 24, sector) && memcmp(sector + 24, table, 2048));
            if (d) discClose(d);
            free(table);
            free(index);
            continue;
        }
        int pw = !strncmp(argv[i], "pw:", 3), j2c = !strncmp(argv[i], "j2c:", 4), undub = !strncmp(argv[i], "undub:", 6);
        const char* path = argv[i] + (pw ? 3 : j2c ? 4 : undub ? 6 : 0);
        CHECK(textIndex(path, &info[0], why, sizeof why) &&
              (pw      ? info[0].perfectWorks && !info[0].atelierFrench
               : j2c   ? info[0].j2cChinese && !info[0].perfectWorks && !info[0].atelierFrench
               : undub ? info[0].mod != NULL && strstr(info[0].mod, "undub") && !info[0].atelierFrench &&
                             !info[0].perfectWorks
                       : info[0].atelierFrench));
        CHECK(info[0].mod != NULL && !info[0].release);
        CHECK(cdVerifyImage(path, &info[0], why, sizeof why) && info[0].mod != NULL &&
              (pw ? info[0].perfectWorks : j2c ? info[0].j2cChinese : undub ? !info[0].atelierFrench
                                                                             : info[0].atelierFrench));
        /* The language a translation's discs set the game's text and captions to (gametext.h gameTextFollowDisc) */
        const char* language = pw ? NULL : j2c ? "zh-Hans" : undub ? "en" : "fr";
        CHECK(language ? info[0].language != NULL && !strcmp(info[0].language, language) : info[0].language == NULL);
        if (j2c) {
            /* Disc 1 boots the patch's menu, which loads the game from OMEGA___.__; both discs' executables point
             * the font (01/06) at the patch's own, their sectors at the release's (xg-fnkw). */
            CHECK(!strcmp(info[0].exe, info[0].disc == 1 ? "OMEGA___.__" : "SLPS_011.61"));
            uint8_t* table = malloc(CD_FILE_TABLE_BYTES);
            uint8_t* index = malloc(CD_FILE_TABLE_BYTES + CD_DIRECTORY_BYTES);
            uint8_t dirs[CD_EXE_DIRECTORY_BYTES];
            CdDisc* d = discOpen(path);
            CHECK(d != NULL && table != NULL && index != NULL && cdReadExeTables(d, table, dirs));
            CHECK(cdReadImageIndex(d, 0, &info[1], index, index + CD_FILE_TABLE_BYTES, why, sizeof why));
            unsigned font = (unsigned)(dirs[2] | dirs[3] << 8) - 1 + 6 - 1;
            CHECK(!memcmp(dirs, index + CD_FILE_TABLE_BYTES, 0x7A) && memcmp(table + 7 * font, index + 7 * font, 7));
            discClose(d);
            free(table);
            free(index);
        }
    }

    /* discLastError is each thread's own (xg-89ft.38): a probe thread's failed
     * open leaves this thread's text as its own open left it. */
    char missing[1100];
    snprintf(missing, sizeof missing, "%s/missing.cue", dir);
    f = fopen(missing, "wb");
    CHECK(f != NULL);
    fprintf(f, "FILE \"missing.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 00:00:00\n");
    CHECK(fclose(f) == 0);
    CHECK(discOpen("") == NULL && strstr(discLastError(), "Choose") != NULL);
    SDL_Thread* probe = SDL_CreateThread(openMissing, "probe", missing);
    int probed = 0;
    CHECK(probe != NULL);
    SDL_WaitThread(probe, &probed);
    CHECK(probed == 1 && strstr(discLastError(), "Choose") != NULL);
    printf("Disc verification: %d checks passed\n", checks);
    return 0;
}
