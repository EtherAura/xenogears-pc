/*
 * The shader presets' reader (slangp.c) without a device, on small shaders and
 * presets written here: the text the changed parameters are saved as
 * ("name=value;...", present_shader_params), files that start with a UTF-8
 * byte order mark, and presets that name another (#reference).
 *
 * A long text: 200 changed parameters, saved by slangParamsText and applied to
 * the shader loaded again, all have their values, also where one of the text's
 * items lies across its 4096th byte.
 *
 * Fine steps: both the shader loaded again and the menu's strtof get the
 * exact floats back, with more than six digits only where needed.
 *
 * What an item gives: its parameter's value, held to the minimum and maximum,
 * spaces around the name passed over. An item without '=', an empty one, a name
 * the shader does not have and one longer than any parameter's change nothing;
 * nor does a text that is empty or not there.
 *
 * A byte order mark: a preset, the shader it names and an included file read as
 * they do without it, their first line too. Only one mark, whole, is passed
 * over: a preset of the mark alone, an empty one, one of the mark's first two
 * bytes and one with two marks have no "shaders".
 *
 * A #reference: the preset's own keys stand over the referenced file's, above
 * the line or below it, and a second referenced file's over the first's. Its
 * path may be quoted, with a comment after it, or not; a file that is not there
 * is refused by name.
 *
 * A #reference, shader0, #include and texture each give a path relative to the
 * file that names it. Either slash gives the same stages, parameter from the
 * include and text from the texture file. A missing include is refused.
 *
 * A preset's values: quoted or not, with a # comment after them or without; a #
 * inside the quotes is the value's.
 *
 * Refused, each with its own error, no pass and no stage left: a pass or a
 * texture over the limit (the limit itself loads), a pass without its shaderN, a
 * texture without a file, a shader without #version or a fragment stage, an
 * #include without quotes, of a missing file and of the file itself.
 *
 * A long textures list: as many as the limit, each with a name as long as a name
 * can be, load whole, every name and path; shorter names do where the list's
 * 1024th byte is in a name or a ';'. One texture more is refused there too.
 *
 * A pass's and a texture's own keys (filter, wrap, scale, mipmap, framebuffer):
 * each sets its field alone, and without it the field has its default. A scale
 * key for one axis stands over the one for both, and a scale without a
 * scale_type is passed over. The keys of pass 1 are not pass 10's, nor those of
 * a texture another's whose name begins with its name.
 *
 * Line numbers: after an #include, a stage's lines have the shader's own name
 * and numbers, by the last #line before them. LF, CRLF and CR in either file
 * give the same stages and parameters, even mixed.
 *
 * #pragma parameter: a step left out is 0, a line of two numbers is passed over,
 * a parameter two passes declare is one.
 *
 * #pragma format and #pragma name: the value alone, without the spaces or the
 * comment after it; a format line of a comment alone gives none. A preset's
 * aliasN stands over the shader's name.
 *
 * Block comments: a #pragma or an #include inside one is text, taken by nobody
 * and left in its own stage. A comment that opens on a line the reader removes
 * and ends on the next is still a whole comment, and the lines keep their
 * numbers. Its start opens none in a description or after two slashes, and
 * inside a comment only its end counts.
 *
 * Spaces and tabs after a directive's #: such a #pragma or #include is read as
 * one without them, and is text inside a block comment too. A word that only
 * starts as a known one is another: its #pragma is text, and a stage of such a
 * name is refused. What is no letter, digit or _ ends the word, a quote or a
 * comment's slash too.
 *
 * A stage's main(): any white space between void and main, a line break too,
 * and before the bracket. Another function before it does not hide it, and one
 * whose name only starts with main is not it: a stage with that alone is refused.
 *
 * A short buffer: slangParamsText ends it after the last whole item that fits,
 * even with a nine-digit value. With no room it writes nothing.
 *
 * A size uniform's name gives its texture's (slangSizeTexture), a numbered one's
 * with the number before "Size" or after it. Another name gives none, nor does a
 * buffer too short for the texture's, which stays as it was.
 *
 * The port's recommended looks as files for other programs (tools/shader_presets.py), all 27: a copy of each in a
 * folder beside a small collection's crt/, where the preset it references is one of the test's own, loads, and every
 * parameter has the value the table in ui/shaders.cpp gives that look, not the shader's. One the look does not name
 * keeps the shader's.
 *
 *   slangptest   (its files, slangptest.slang, -other.slang, .slangp, -base.slangp, -second.slangp and .inc, and the
 *                 directory slangptest-sub with presets, shaders, an include and a texture marker in subdirectories,
 *                 go in the current directory, removed again)
 */

#include <SDL3/SDL.h>
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/shaderchain.h"

static int checks, failures;
#include "test/check.h"

#define SCRATCH "slangptest.slang"
#define PRESET "slangptest.slangp"
#define BASE "slangptest-base.slangp"
#define SECOND "slangptest-second.slangp"
#define MISSING "slangptest-missing.slangp" /* never written */
#define INCLUDED "slangptest.inc"
#define NOT_INCLUDED "slangptest-missing.inc" /* never written */
#define OTHER "slangptest-other.slang"        /* a second pass's shader */
#define SUB "slangptest-sub"
#define SUB_BASE SUB "/slangptest-base.slangp"
#define SUB_SHADER "slangptest-inner.slang" /* in SUB only */
#ifdef SDL_PLATFORM_LINUX
#define COLLECTION SUB "/my\\presets" /* a backslash in the directory the user chose */
#else
#define COLLECTION SUB "/presets"
#endif
#define NESTED COLLECTION "/base"

#define MARK "\xEF\xBB\xBF" /* the byte order mark, in UTF-8 */
#define STAGES "#pragma stage vertex\nvoid main() {\n}\n#pragma stage fragment\nvoid main() {\n}\n"

static SlangPreset preset; /* (large: not on the stack) */

/* The shader: two empty stages and these parameters, each 0.5 at first, 0 to 1 */
static int writeShader(char (*names)[SLANG_NAME], int count) {
    FILE* f = fopen(SCRATCH, "wb");
    int written = f != NULL;
    if (f != NULL) {
        fputs("#version 450\n", f);
        for (int i = 0; i < count; i++) {
            fprintf(f, "#pragma parameter %s \"Parameter %d\" 0.5 0.0 1.0 0.125\n", names[i], i);
        }
        fputs("#pragma stage vertex\nvoid main() {\n}\n#pragma stage fragment\nvoid main() {\n}\n", f);
        written = !ferror(f);
        written = fclose(f) == 0 && written;
    }
    EXPECTF(written, "cannot write %s", SCRATCH);
    return written;
}

/* The shader loaded anew, its `count` parameters at their defaults, and the text applied */
static int apply(const char* text, int count, const char* what) {
    slangFree(&preset);
    int ok = slangLoad(&preset, SCRATCH);
    EXPECTF(ok, "%s: refused: %s", what, preset.error);
    if (ok) {
        ok = preset.params == count;
        EXPECTF(ok, "%s: %d parameters, want %d", what, preset.params, count);
    }
    if (ok) {
        slangApplyParams(&preset, text);
    }
    return ok;
}

enum { MANY = 200 };

/* MANY parameters changed, the first three to `first` and the others to 0.125: a
 * text of `length` bytes, and from it every value again. */
static void savedAndApplied(const float first[3], size_t length, const char* what) {
    static char text[16384];
    float want[MANY];
    if (!apply(NULL, MANY, what)) {
        return;
    }
    for (int i = 0; i < MANY; i++) {
        want[i] = i < 3 ? first[i] : 0.125f;
        preset.param[i].value = want[i];
    }
    slangParamsText(&preset, text, sizeof(text));
    EXPECTF(strlen(text) == length, "%s: a text of %zu bytes, want %zu", what, strlen(text), length);
    if (!apply(text, MANY, what)) {
        return;
    }
    int wrong = 0, at = 0;
    for (int i = 0; i < MANY; i++) {
        if (preset.param[i].value != want[i] && wrong++ == 0) {
            at = i;
        }
    }
    EXPECTF(wrong == 0, "%s: %d of %d values wrong, the first %s: %g, want %g", what, wrong, MANY,
            preset.param[at].name, (double)preset.param[at].value, (double)want[at]);
    printf("slangptest: %s: %zu bytes, %d of %d values wrong\n", what, strlen(text), wrong, MANY);
}

static void longTexts(void) {
    static char names[MANY][SLANG_NAME];
    for (int i = 0; i < MANY; i++) {
        snprintf(names[i], sizeof(names[i]), "MASK_STRENGTH_%03d", i);
    }
    if (writeShader(names, MANY)) {
        savedAndApplied((const float[]){0.125f, 0.125f, 0.125f}, 4799, "200 parameters, byte 4096 in a name");
        savedAndApplied((const float[]){1.0f, 0.25f, 0.25f}, 4793, "200 parameters, byte 4096 in a value");
    }
}

/* The text applied to the shader of items(): its three parameters' values */
static void gives(const char* text, float tint, float x, float longest, const char* what) {
    if (apply(text, 3, what)) {
        const SlangParam* p = preset.param;
        EXPECTF(p[0].value == tint && p[1].value == x && p[2].value == longest, "%s: %g, %g, %g, want %g, %g, %g", what,
                (double)p[0].value, (double)p[1].value, (double)p[2].value, (double)tint, (double)x, (double)longest);
    }
}

static void items(void) {
    char names[3][SLANG_NAME] = {"TINT", "X"}; /* and one as long as a name can be */
    char text[2 * SLANG_NAME];
    memset(names[2], 'N', SLANG_NAME - 1);
    names[2][SLANG_NAME - 1] = '\0';
    if (!writeShader(names, 3)) {
        return;
    }
    int before = failures;
    gives(NULL, 0.5f, 0.5f, 0.5f, "no text");
    gives("", 0.5f, 0.5f, 0.5f, "an empty text");
    gives("NOPE=3;;X;TINT=9", 1.0f, 0.5f, 0.5f, "an unknown name, an empty item, one without '=', a value over the maximum");
    gives("TINT=-9;X=0.25;", 0.0f, 0.25f, 0.5f, "a value under the minimum, a ';' at the end");
    gives(" TINT = 0.25 ;\tX\t=0.75", 0.25f, 0.75f, 0.5f, "spaces around the names");
    snprintf(text, sizeof(text), "%s=0.25;X=0.75", names[2]);
    gives(text, 0.5f, 0.75f, 0.25f, "the longest name");
    snprintf(text, sizeof(text), "%sN=0.25;X=0.75", names[2]);
    gives(text, 0.5f, 0.75f, 0.5f, "a name one longer, the same up to there");
    printf("slangptest: items: %d checks failed\n", failures - before);
}

static void writeText(const char* path, const char* text) {
    FILE* f = fopen(path, "wb");
    int written = f != NULL;
    if (f != NULL) {
        fputs(text, f);
        written = !ferror(f);
        written = fclose(f) == 0 && written;
    }
    EXPECTF(written, "cannot write %s", path);
}

static void fineValues(void) {
    static const struct {
        float tint, bias;
        const char* text;
    } pairs[] = {
        {1.000004f, (float)(1.0 / 3.0), "TINT=1.000004;BIAS=0.33333334"},
        {0.1234567f, -1.2345678f, "TINT=0.1234567;BIAS=-1.2345678"},
        {0.25f, -0.100000024f, "TINT=0.25;BIAS=-0.100000024"},
        {0.25f, 0.1f, "TINT=0.25;BIAS=0.1"},
    };
    int before = failures;
    char text[64];
    writeText(SCRATCH, "#version 450\n"
                       "#pragma parameter TINT \"Tint\" 1 0 2 0.000001\n"
                       "#pragma parameter BIAS \"Bias\" 0 -2 2 0.000001\n" STAGES);
    if (!apply(NULL, 2, "fine steps")) {
        return;
    }
    for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
        const char* want = pairs[i].text;
        preset.param[0].value = pairs[i].tint;
        preset.param[1].value = pairs[i].bias;
        slangParamsText(&preset, text, sizeof(text));
        EXPECTF(strcmp(text, want) == 0, "'%s', want '%s'", text, want);
        const char* tint = strchr(text, '=');
        const char* bias = tint != NULL ? strchr(tint + 1, '=') : NULL;
        EXPECTF(tint != NULL && strtof(tint + 1, NULL) == pairs[i].tint, "strtof: TINT in '%s', want '%s'", text, want);
        EXPECTF(bias != NULL && strtof(bias + 1, NULL) == pairs[i].bias, "strtof: BIAS in '%s', want '%s'", text, want);

        /* A byte short of both items and the end: only TINT fits. */
        char out[64];
        size_t cap = strlen(want), first = strcspn(want, ";");
        memset(out, '!', sizeof(out));
        slangParamsText(&preset, out, cap);
        EXPECTF(memcmp(out, want, first) == 0 && out[first] == '\0' && out[cap] == '!',
                "one byte short for '%s', want only TINT", want);

        if (!apply(text, 2, want)) {
            return;
        }
        EXPECTF(preset.param[0].value == pairs[i].tint, "%s: TINT read back as %.9g", want,
                (double)preset.param[0].value);
        EXPECTF(preset.param[1].value == pairs[i].bias, "%s: BIAS read back as %.9g", want,
                (double)preset.param[1].value);
    }
    text[0] = '!';
    slangParamsText(&preset, text, 0);
    EXPECT(text[0] == '!');

    /* Leave a non-finite value in the form %g gives it on this system. */
    char want[64];
    preset.param[0].value = INFINITY;
    preset.param[1].value = NAN;
    snprintf(want, sizeof(want), "TINT=%g;BIAS=%g", (double)INFINITY, (double)NAN);
    slangParamsText(&preset, text, sizeof(text));
    EXPECTF(strcmp(text, want) == 0, "'%s', want '%s'", text, want);
    printf("slangptest: fine steps: %d checks failed\n", failures - before);
}

static int loads(const char* path, const char* what) {
    slangFree(&preset);
    int ok = slangLoad(&preset, path);
    EXPECTF(ok, "%s: refused: %s", what, preset.error);
    return ok;
}

/* A preset of this text is refused: it has no "shaders" */
static void noShaders(const char* text, const char* what) {
    writeText(PRESET, text);
    slangFree(&preset);
    int ok = slangLoad(&preset, PRESET);
    EXPECTF(!ok && strstr(preset.error, "\"shaders\" is missing") != NULL, "%s: %s", what,
            ok ? "loaded" : preset.error);
}

static void byteOrderMarks(void) {
    static const char* const own[] = {PRESET, BASE, INCLUDED};
    int before = failures;
    const char* what = "a mark before 'shaders = 1'";
    writeText(SCRATCH, "#version 450\n" STAGES);
    writeText(PRESET, MARK "shaders = 1\nshader0 = " SCRATCH "\n");
    if (loads(PRESET, what)) {
        EXPECTF(preset.passes == 1, "%s: %d passes, want 1", what, preset.passes);
    }

    what = "a mark before #reference";
    writeText(BASE, "shaders = 1\nshader0 = " SCRATCH "\nalias0 = REFERENCED\n");
    writeText(PRESET, MARK "#reference \"" BASE "\"\n");
    if (loads(PRESET, what)) {
        EXPECTF(preset.passes == 1 && strcmp(preset.pass[0].alias, "REFERENCED") == 0,
                "%s: %d passes, the first '%s', want 1, 'REFERENCED'", what, preset.passes, preset.pass[0].alias);
    }

    what = "a mark before an included file's #pragma parameter";
    writeText(INCLUDED, MARK "#pragma parameter TINT \"Tint\" 0.5 0.0 1.0 0.125\n");
    writeText(SCRATCH, "#version 450\n#include \"" INCLUDED "\"\n" STAGES);
    if (loads(SCRATCH, what)) {
        EXPECTF(preset.params == 1 && strcmp(preset.param[0].name, "TINT") == 0,
                "%s: %d parameters, the first '%s', want 1, 'TINT'", what, preset.params, preset.param[0].name);
        EXPECTF(strstr(preset.pass[0].vertex, MARK) == NULL, "%s: the vertex stage holds the mark", what);
        EXPECTF(strstr(preset.pass[0].fragment, MARK) == NULL, "%s: the fragment stage holds the mark", what);
    }

    what = "a mark before #version";
    writeText(SCRATCH, MARK "#version 450\n" STAGES);
    if (loads(SCRATCH, what)) {
        EXPECTF(strncmp(preset.pass[0].vertex, "#version", 8) == 0, "%s: the vertex stage does not start with it",
                what);
        EXPECTF(strncmp(preset.pass[0].fragment, "#version", 8) == 0, "%s: the fragment stage does not start with it",
                what);
    }

    noShaders(MARK, "a preset of the mark alone");
    noShaders("", "an empty preset");
    noShaders("\xEF\xBB", "a preset of the mark's first two bytes");
    noShaders(MARK MARK "shaders = 1\nshader0 = " SCRATCH "\n", "a preset with two marks");

    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++) {
        EXPECTF(remove(own[i]) == 0, "cannot remove %s", own[i]);
    }
    printf("slangptest: byte order marks: %d checks failed\n", failures - before);
}

/* A preset of this text loads, its shader's one parameter, TINT, at `want` */
static void tint(const char* text, float want, const char* what) {
    writeText(PRESET, text);
    if (loads(PRESET, what)) {
        EXPECTF(preset.params == 1 && preset.param[0].value == want, "%s: %d parameters, TINT %g, want 1, %g", what,
                preset.params, (double)preset.param[0].value, (double)want);
    }
}

/* A preset of this text loads, its shader read from `want` */
static void shaderPath(const char* text, const char* want, const char* what) {
    writeText(PRESET, text);
    if (loads(PRESET, what)) {
        EXPECTF(strcmp(preset.pass[0].path, want) == 0, "%s: '%s', want '%s'", what, preset.pass[0].path, want);
    }
}

static void references(void) {
    static const char* const own[] = {PRESET, BASE, SECOND};
    int before = failures;
    writeText(SCRATCH, "#version 450\n#pragma parameter TINT \"Tint\" 0.25 0.0 1.0 0.125\n" STAGES);
    writeText(BASE, "shaders = 1\nshader0 = " SCRATCH "\nTINT = 0.5\n");
    writeText(SECOND, "TINT = 0.75\n");

    tint("TINT = 0.75\n#reference \"" BASE "\"\n", 0.75f, "a key above the #reference");
    tint("#reference \"" BASE "\" # the base\n", 0.5f, "a comment after the #reference's quoted path");
    tint("#reference \"" BASE "\"\nTINT = 0.75\n", 0.75f, "a key below the #reference");
    tint("#reference \"" BASE "\"\n#reference \"" SECOND "\"\n", 0.75f, "two #reference lines, both with the key");
    tint("#reference " BASE "\n", 0.5f, "a #reference without quotes");

    const char* what = "a #reference to a missing file";
    writeText(PRESET, "TINT = 0.75\n#reference \"" MISSING "\"\n");
    slangFree(&preset);
    int ok = slangLoad(&preset, PRESET);
    EXPECTF(!ok && strstr(preset.error, MISSING) != NULL, "%s: %s", what, ok ? "loaded" : preset.error);

    /* "./" tells the referenced file's directory from the preset's own, "" */
    shaderPath("#reference \"./" BASE "\"\n", "./" SCRATCH, "the referenced file's shader");
    shaderPath("#reference \"./" BASE "\"\nshader0 = " SCRATCH "\n", SCRATCH, "the preset's own shader");

    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++) {
        EXPECTF(remove(own[i]) == 0, "cannot remove %s", own[i]);
    }
    printf("slangptest: references: %d checks failed\n", failures - before);
}

/* The top preset names the base, the base its pass and texture, the pass its include. */
static void writeNested(char reference, char shader, char texture, const char* include) {
    char text[256];
    snprintf(text, sizeof(text), "#reference \"base%cbase.slangp\"\n", reference);
    writeText(COLLECTION "/top.slangp", text);
    snprintf(text, sizeof(text), "shaders = 1\nshader0 = \"pass%cone.slang\"\n"
                                 "textures = MASK\nMASK = \"lut%cmask.txt\"\n", shader, texture);
    writeText(NESTED "/base.slangp", text);
    snprintf(text, sizeof(text), "#version 450\n#include \"%s\"\n" STAGES, include);
    writeText(NESTED "/pass/one.slang", text);
}

/* Both stages, including their #line paths, must match the first pair byte for byte. */
static void relativePaths(void) {
    static const struct {
        const char* what;
        char reference, shader, texture;
        const char* include;
    } paths[] = {
        {"forward slashes", '/', '/', '/', "../inc/tint.inc"},
        {"a backslash in #reference", '\\', '/', '/', "../inc/tint.inc"},
        {"a backslash in shader0", '/', '\\', '/', "../inc/tint.inc"},
        {"backslashes in #include", '/', '/', '/', "..\\inc\\tint.inc"},
        {"a backslash in the texture", '/', '/', '\\', "../inc/tint.inc"},
        {"both slashes in #include", '/', '/', '/', "..\\inc/tint.inc"},
        {"backslashes throughout", '\\', '\\', '\\', "..\\inc\\tint.inc"},
    };
    static const char marker[] = "texture from the base preset";
    writeText(NESTED "/inc/tint.inc", "#pragma parameter TINT \"Tint\" 0.25 0.0 1.0 0.125\n");
    writeText(NESTED "/lut/mask.txt", marker);
    char* vertex = NULL;
    char* fragment = NULL;
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        const char* what = paths[i].what;
        writeNested(paths[i].reference, paths[i].shader, paths[i].texture, paths[i].include);
        if (!loads(COLLECTION "/top.slangp", what)) {
            continue;
        }
        EXPECTF(preset.passes == 1, "%s: %d passes, want 1", what, preset.passes);
        if (i == 0) {
            vertex = SDL_strdup(preset.pass[0].vertex);
            fragment = SDL_strdup(preset.pass[0].fragment);
        } else {
            EXPECTF(vertex != NULL && strcmp(preset.pass[0].vertex, vertex) == 0, "%s: vertex stage differs", what);
            EXPECTF(fragment != NULL && strcmp(preset.pass[0].fragment, fragment) == 0,
                    "%s: fragment stage differs", what);
        }
        const SlangParam* p = &preset.param[0];
        EXPECTF(preset.params == 1 && strcmp(p->name, "TINT") == 0 && p->value == 0.25f,
                "%s: %d parameters, the first %s %g, want 1, TINT 0.25", what, preset.params, p->name,
                (double)p->value);
        const char* path = preset.texture[0].path;
        EXPECTF(preset.textures == 1 && strcmp(path, NESTED "/lut/mask.txt") == 0,
                "%s: %d textures, the first '%s', want 1, '%s'", what, preset.textures, path, NESTED "/lut/mask.txt");
        size_t size;
        char* data = SDL_LoadFile(path, &size);
        EXPECTF(data != NULL && size == sizeof(marker) - 1 && memcmp(data, marker, size) == 0,
                "%s: cannot read the marker from %s", what, path);
        SDL_free(data);
    }
    SDL_free(vertex);
    SDL_free(fragment);

    writeNested('/', '/', '/', "..\\inc\\missing.inc");
    slangFree(&preset);
    int ok = slangLoad(&preset, COLLECTION "/top.slangp");
    EXPECTF(!ok && strstr(preset.error, "cannot read ") != NULL && strstr(preset.error, "missing.inc") != NULL,
            "backslashes in a missing #include: %s", ok ? "loaded" : preset.error);
}

static void pathTooLong(const char* path, const char* what) {
    slangFree(&preset);
    int ok = slangLoad(&preset, path);
    EXPECTF(!ok && strstr(preset.error, "too long") && strstr(preset.error, "1023 bytes"),
            "%s: %s%s", what, ok ? "loaded " : "", ok ? preset.pass[0].alias : preset.error);
    EXPECTF(preset.passes == 0 && !preset.pass[0].vertex && !preset.pass[0].fragment,
            "%s: %d passes left, want 0", what, preset.passes);
}

/* The first 1023 bytes alone name a different, working shader. */
static void longPaths(void) {
    char path[1024] = SUB, longer[1040], text[1200];
    size_t n = strlen(path);
    for (int i = 0; i < 4; i++) {
        path[n++] = '/';
        memset(path + n, 'd', 240);
        n += 240;
    }
    int directory = SDL_CreateDirectory(path);
    path[n++] = '/';
    memset(path + n, 's', sizeof(path) - n - sizeof(".slang"));
    memcpy(path + sizeof(path) - sizeof(".slang"), ".slang", sizeof(".slang"));
    snprintf(longer, sizeof(longer), "%s.alt.slang", path);
    EXPECT(strlen(path) == 1023 && strlen(longer) == 1033);
    static const char first[] = "#version 450\n#pragma name Short\n" STAGES;
    static const char second[] = "#version 450\n#pragma name Long\n" STAGES;
    int made = directory && SDL_SaveFile(path, first, sizeof(first) - 1);
    if (!made || !SDL_SaveFile(longer, second, sizeof(second) - 1)) {
#if defined(_WIN32) || defined(__APPLE__)
        printf("slangptest: SKIP creating long shader files: %s\n", SDL_GetError());
#else
        EXPECTF(0, "cannot create long shader files: %s", SDL_GetError());
#endif
    }
    if (made) {
        snprintf(text, sizeof(text), "shaders = 1\nshader0 = %s\n", path + sizeof(SUB));
        writeText(SUB_BASE, text);
        if (loads(SUB_BASE, "1023-byte shader0")) {
            EXPECT(strcmp(preset.pass[0].path, path) == 0 && strcmp(preset.pass[0].alias, "Short") == 0);
        }
        loads(path, "1023-byte single shader");
    }

    /* The relative name fits. Joining it to the preset's directory does not. */
    const char* rel = longer + sizeof(SUB);
    snprintf(text, sizeof(text), "shaders = 1\nshader0 = %s\n", rel);
    writeText(SUB_BASE, text);
    pathTooLong(SUB_BASE, "1033-byte shader0");
    snprintf(text, sizeof(text), "#reference \"%sp\"\n", rel);
    writeText(SUB_BASE, text);
    pathTooLong(SUB_BASE, "long #reference");
    snprintf(text, sizeof(text), "shaders = 1\nshader0 = " SUB_SHADER "\ntextures = MASK\nMASK = %s\n", rel);
    writeText(SUB_BASE, text);
    pathTooLong(SUB_BASE, "long texture after a loaded pass");
    snprintf(text, sizeof(text), "#version 450\n#include \"%s\"\n" STAGES, rel);
    writeText(SUB "/" SUB_SHADER, text);
    pathTooLong(SUB "/" SUB_SHADER, "long joined #include");
    snprintf(text, sizeof(text), "#version 450\n#include \"%s\"\n" STAGES, longer);
    writeText(SCRATCH, text);
    pathTooLong(SCRATCH, "long #include name");
    pathTooLong(longer, "1033-byte single shader");
    snprintf(text, sizeof(text), "%sp", longer);
    pathTooLong(text, "1034-byte preset");

    if (SDL_GetPathInfo(longer, NULL)) EXPECT(SDL_RemovePath(longer));
    while (strchr(path, '/')) {
        if (SDL_GetPathInfo(path, NULL)) EXPECT(SDL_RemovePath(path));
        *strrchr(path, '/') = '\0';
    }
}

/* A #reference to a file in another directory, whose shader is there too */
static void subdirectory(void) {
    static const char* const dirs[] = {COLLECTION, NESTED, NESTED "/pass", NESTED "/inc", NESTED "/lut"};
    static const char* const own[] = {PRESET, SUB_BASE, SUB "/" SUB_SHADER, COLLECTION "/top.slangp",
                                     NESTED "/base.slangp", NESTED "/pass/one.slang", NESTED "/inc/tint.inc",
                                     NESTED "/lut/mask.txt"};
    int before = failures;
    EXPECTF(SDL_CreateDirectory(SUB), "cannot make %s: %s", SUB, SDL_GetError());
    writeText(SUB "/" SUB_SHADER, "#version 450\n#pragma parameter TINT \"Tint\" 0.25 0.0 1.0 0.125\n" STAGES);
    writeText(SUB_BASE, "shaders = 1\nshader0 = " SUB_SHADER "\nTINT = 0.5\n");

    shaderPath("#reference \"" SUB_BASE "\"\n", SUB "/" SUB_SHADER, "a subdirectory's preset: its shader0");
    tint("#reference \"" SUB_BASE "\"\n", 0.5f, "a subdirectory's preset: its key");
    tint("#reference \"" SUB_BASE "\"\nTINT = 0.75\n", 0.75f, "a subdirectory's preset: a key below the #reference");

    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        EXPECTF(SDL_CreateDirectory(dirs[i]), "cannot make %s: %s", dirs[i], SDL_GetError());
    }
    relativePaths();
    longPaths();
    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++) {
        EXPECTF(remove(own[i]) == 0, "cannot remove %s", own[i]);
    }
    for (size_t i = sizeof(dirs) / sizeof(dirs[0]); i-- > 0;) {
        EXPECTF(SDL_RemovePath(dirs[i]), "cannot remove %s: %s", dirs[i], SDL_GetError());
    }
    EXPECTF(SDL_RemovePath(SUB), "cannot remove %s: %s", SUB, SDL_GetError());
    printf("slangptest: subdirectory: %d checks failed\n", failures - before);
}

/* A preset with this line for alias0 loads, its first pass's alias `want` */
static void alias(const char* line, const char* want, const char* what) {
    char text[256];
    snprintf(text, sizeof(text), "shaders = 1\nshader0 = " SCRATCH "\n%s\n", line);
    writeText(PRESET, text);
    if (loads(PRESET, what)) {
        EXPECTF(strcmp(preset.pass[0].alias, want) == 0, "%s: '%s', want '%s'", what, preset.pass[0].alias, want);
    }
}

static void values(void) {
    int before = failures;
    writeText(SCRATCH, "#version 450\n" STAGES);
    alias("alias0 = \"TWO WORDS\"", "TWO WORDS", "a value in quotes");
    alias("alias0 = \"TWO WORDS\" # a comment", "TWO WORDS", "a comment after a value in quotes");
    alias("alias0 = TWO WORDS # a comment", "TWO WORDS", "a comment after a value without quotes");
    alias("alias0 = \"A # B\"", "A # B", "a # inside the quotes");
    alias("alias0 = \"A # B\" # a comment", "A # B", "a # inside the quotes and a comment after them");
    shaderPath("shaders = \"1\" # one\nshader0 = \"" SCRATCH "\" # the shader\n", SCRATCH,
               "a comment after a shader's path in quotes");
    shaderPath("shaders = 1 # one\nshader0 = " SCRATCH " # the shader\n", SCRATCH,
               "a comment after a shader's path without quotes");
    EXPECTF(remove(PRESET) == 0, "cannot remove %s", PRESET);
    printf("slangptest: values: %d checks failed\n", failures - before);
}

/* A preset of this text is refused with `error`, no pass and no stage left */
static void refused(const char* text, const char* error, const char* what) {
    writeText(PRESET, text);
    slangFree(&preset);
    int ok = slangLoad(&preset, PRESET);
    EXPECTF(!ok, "%s: loaded", what);
    EXPECTF(strstr(preset.error, error) != NULL, "%s: the error '%s', want '%s'", what, preset.error, error);
    EXPECTF(preset.passes == 0, "%s: %d passes left, want 0", what, preset.passes);
    int left = 0;
    for (int i = 0; i < SLANG_MAX_PASSES; i++) {
        left += (preset.pass[i].vertex != NULL) + (preset.pass[i].fragment != NULL);
    }
    EXPECTF(left == 0, "%s: %d stages left, want 0", what, left);
}

/* The same, its second pass a shader of this text, its first one that loads */
static void refusedShader(const char* shader, const char* error, const char* what) {
    writeText(OTHER, shader);
    refused("shaders = 2\nshader0 = " SCRATCH "\nshader1 = " OTHER "\n", error, what);
}

static void add(char* text, size_t cap, const char* fmt, ...) {
    size_t n = strlen(text);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text + n, cap - n, fmt, ap);
    va_end(ap);
}

/* A preset of so many passes and textures, each with its file's key */
static const char* sized(int passes, int textures) {
    static char text[8192];
    text[0] = '\0';
    add(text, sizeof(text), "shaders = %d\n", passes);
    for (int i = 0; i < passes; i++) {
        add(text, sizeof(text), "shader%d = " SCRATCH "\n", i);
    }
    add(text, sizeof(text), "textures = \"");
    for (int i = 0; i < textures; i++) {
        add(text, sizeof(text), "%sT%d", i > 0 ? ";" : "", i);
    }
    add(text, sizeof(text), "\"\n");
    for (int i = 0; i < textures; i++) {
        add(text, sizeof(text), "T%d = slangptest.png\n", i); /* (not opened) */
    }
    return text;
}

static void refusals(void) {
    static const char* const own[] = {PRESET, OTHER, INCLUDED};
    int before = failures;
    char error[128];
    writeText(SCRATCH, "#version 450\n" STAGES);
    writeText(INCLUDED, "#define ONE 1\n");

    const char* what = "as many passes and textures as the limits";
    writeText(PRESET, sized(SLANG_MAX_PASSES, SLANG_MAX_TEXTURES));
    if (loads(PRESET, what)) {
        EXPECTF(preset.passes == SLANG_MAX_PASSES && preset.textures == SLANG_MAX_TEXTURES,
                "%s: %d and %d, want %d and %d", what, preset.passes, preset.textures, SLANG_MAX_PASSES,
                SLANG_MAX_TEXTURES);
    }
    snprintf(error, sizeof(error), PRESET ": \"shaders\" is %d (1 to %d passes)", SLANG_MAX_PASSES + 1,
             SLANG_MAX_PASSES);
    refused(sized(SLANG_MAX_PASSES + 1, 0), error, "a pass over the limit");
    refused("shaders = 2\nshader0 = " SCRATCH "\n", PRESET ": no shader1", "a missing shader1");
    snprintf(error, sizeof(error), PRESET ": more than %d textures", SLANG_MAX_TEXTURES);
    refused(sized(1, SLANG_MAX_TEXTURES + 1), error, "a texture over the limit");
    refused("shaders = 1\nshader0 = " SCRATCH "\ntextures = \"MASK;GLOW\"\nMASK = slangptest.png\n",
            PRESET ": texture GLOW has no file", "a texture without a file");

    refusedShader(STAGES, OTHER ": no #version", "a shader without #version");
    refusedShader("#version 450\n#pragma stage vertex\nvoid main() {\n}\n",
                  OTHER ": no #pragma stage vertex and fragment", "a shader without a fragment stage");
    refusedShader("#version 450\n#include " INCLUDED "\n" STAGES, OTHER ": #include without a quoted file name",
                  "an #include without quotes");
    refusedShader("#version 450\n#include \"" NOT_INCLUDED "\"\n" STAGES, "cannot read " NOT_INCLUDED,
                  "an #include of a missing file");
    refusedShader("#version 450\n#include \"" OTHER "\"\n" STAGES, OTHER ": #include nested too deeply",
                  "a file that includes itself");

    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++) {
        EXPECTF(remove(own[i]) == 0, "cannot remove %s", own[i]);
    }
    printf("slangptest: refusals: %d checks failed\n", failures - before);
}

/* Texture i's name, of `length` characters, and its file's (not opened) */
static void textureNames(int i, int length, char name[SLANG_NAME], char file[SLANG_NAME]) {
    snprintf(name, SLANG_NAME, "T%0*d", length - 1, i);
    snprintf(file, SLANG_NAME, "slangptest-%d.png", i);
}

/* A preset of one pass and so many textures, each with a name of `length` characters */
static const char* longList(int textures, int length) {
    static char text[16384];
    char name[SLANG_NAME], file[SLANG_NAME];
    text[0] = '\0';
    add(text, sizeof(text), "shaders = 1\nshader0 = " SCRATCH "\ntextures = \"");
    for (int i = 0; i < textures; i++) {
        textureNames(i, length, name, file);
        add(text, sizeof(text), "%s%s", i > 0 ? ";" : "", name);
    }
    add(text, sizeof(text), "\"\n");
    for (int i = 0; i < textures; i++) {
        textureNames(i, length, name, file);
        add(text, sizeof(text), "%s = %s\n", name, file);
    }
    return text;
}

/* Such a preset loads, with every texture's name and path whole */
static void wholeList(int textures, int length, const char* what) {
    char name[SLANG_NAME], file[SLANG_NAME];
    writeText(PRESET, longList(textures, length));
    if (!loads(PRESET, what)) {
        return;
    }
    EXPECTF(preset.textures == textures, "%s: %d textures, want %d", what, preset.textures, textures);
    int wrong = 0, at = 0;
    for (int i = 0; i < textures; i++) {
        textureNames(i, length, name, file);
        if ((strcmp(preset.texture[i].name, name) != 0 || strcmp(preset.texture[i].path, file) != 0) && wrong++ == 0) {
            at = i;
        }
    }
    textureNames(at, length, name, file);
    EXPECTF(wrong == 0, "%s: %d of %d wrong, the first '%s' from '%s', want '%s' from '%s'", what, wrong, textures,
            preset.texture[at].name, preset.texture[at].path, name, file);
}

static void longLists(void) {
    int before = failures;
    char error[128];
    writeText(SCRATCH, "#version 450\n" STAGES);
    wholeList(SLANG_MAX_TEXTURES, SLANG_NAME - 1, "as many textures as the limit, the longest names");
    wholeList(64, 16, "64 textures, byte 1024 of the list in a name");
    wholeList(33, 31, "33 textures, byte 1024 of the list a ';'");
    snprintf(error, sizeof(error), PRESET ": more than %d textures", SLANG_MAX_TEXTURES);
    refused(longList(SLANG_MAX_TEXTURES + 1, 15), error, "a texture over the limit, byte 1024 of the list a ';'");
    wholeList(64, 15, "64 textures, a list of 1023 bytes");
    EXPECTF(remove(PRESET) == 0, "cannot remove %s", PRESET);
    printf("slangptest: long lists: %d checks failed\n", failures - before);
}

/* A pass without keys of its own */
static const SlangPass plain = {.filter = -1,
                                .wrap = SLANG_WRAP_BORDER,
                                .scaleType = {SLANG_SCALE_SOURCE, SLANG_SCALE_SOURCE},
                                .scale = {1.0f, 1.0f}};
static SlangPass wanted; /* what a loaded pass is compared with */

/* All that a pass's own keys set, as text (%.9g: no two floats alike) */
static void passText(const SlangPass* pass, char* text, size_t cap) {
    snprintf(text, cap,
             "filter %d, wrap %d, mipmap %d, float %d, srgb %d, frame count %d, scale set %d, x type %d %.9g, "
             "y type %d %.9g",
             pass->filter, pass->wrap, pass->mipmap, pass->floatFb, pass->srgbFb, pass->frameCountMod, pass->scaleSet,
             pass->scaleType[0], (double)pass->scale[0], pass->scaleType[1], (double)pass->scale[1]);
}

/* Pass i of the loaded preset has the fields of `wanted`, all of them */
static void passIsWanted(int i, const char* what) {
    char got[256], want[256];
    passText(&preset.pass[i], got, sizeof(got));
    passText(&wanted, want, sizeof(want));
    EXPECTF(strcmp(got, want) == 0, "%s: pass %d: %s, want %s", what, i, got, want);
}

/* A preset of one pass with these keys loads, its pass as `wanted` */
static void passGives(const char* keys, const char* what) {
    char text[512];
    snprintf(text, sizeof(text), "shaders = 1\nshader0 = " SCRATCH "\n%s\n", keys);
    writeText(PRESET, text);
    if (loads(PRESET, what)) {
        passIsWanted(0, what);
    }
}

/* This line alone gives the pass `value` in `field`, one of wanted's, and leaves the others */
static void oneKey(const char* line, int* field, int value) {
    wanted = plain;
    *field = value;
    passGives(line, line);
}

static void wantScale(int typeX, float x, int typeY, float y) {
    wanted.scaleSet = 1;
    wanted.scaleType[0] = typeX;
    wanted.scaleType[1] = typeY;
    wanted.scale[0] = x;
    wanted.scale[1] = y;
}

/* These keys alone give the pass this scale */
static void scaled(const char* keys, int typeX, float x, int typeY, float y, const char* what) {
    wanted = plain;
    wantScale(typeX, x, typeY, y);
    passGives(keys, what);
}

/* A preset of 11 passes, the keys shared out between a and b, each key to one of
 * them: both have their own values, and the other nine the defaults */
static void passNumbers(int a, int b) {
    enum { PASSES = 11 };
    char text[2048] = "", what[64];
    snprintf(what, sizeof(what), "keys for the passes %d and %d", a, b);
    add(text, sizeof(text), "%s", sized(PASSES, 0));
    add(text, sizeof(text), "filter_linear%d = true\nwrap_mode%d = repeat\nmipmap_input%d = true\n", a, a, a);
    add(text, sizeof(text), "float_framebuffer%d = true\nsrgb_framebuffer%d = true\nframe_count_mod%d = 7\n", a, a, a);
    add(text, sizeof(text), "scale_type%d = viewport\nscale%d = 0.5\nscale_y%d = 2\n", a, a, a);
    add(text, sizeof(text), "scale_type_x%d = absolute\nscale_x%d = 320\nscale_type_y%d = original\n", b, b, b);
    writeText(PRESET, text);
    if (!loads(PRESET, what)) {
        return;
    }
    for (int i = 0; i < PASSES; i++) {
        wanted = plain;
        if (i == a) {
            wanted.filter = wanted.mipmap = wanted.floatFb = wanted.srgbFb = 1;
            wanted.wrap = SLANG_WRAP_REPEAT;
            wanted.frameCountMod = 7;
            wantScale(SLANG_SCALE_VIEWPORT, 0.5f, SLANG_SCALE_VIEWPORT, 2.0f);
        } else if (i == b) {
            wantScale(SLANG_SCALE_ABSOLUTE, 320.0f, SLANG_SCALE_ORIGINAL, 1.0f);
        }
        passIsWanted(i, what);
    }
}

/* A preset of the textures MASK and MASK2 with this line loads: texture `own`
 * has these fields, the other one those of a texture without keys */
static void textureKey(const char* line, int own, int linear, int wrap, int mipmap, const char* what) {
    static const char* const names[] = {"MASK", "MASK2"};
    char text[512];
    snprintf(text, sizeof(text), "shaders = 1\nshader0 = " SCRATCH "\ntextures = \"MASK;MASK2\"\n"
             "MASK = slangptest.png\nMASK2 = slangptest.png\n%s\n", line); /* (not opened) */
    writeText(PRESET, text);
    if (!loads(PRESET, what)) {
        return;
    }
    for (int i = 0; i < 2; i++) {
        const SlangTexture* t = &preset.texture[i];
        int l = i == own ? linear : 0, w = i == own ? wrap : SLANG_WRAP_BORDER, m = i == own ? mipmap : 0;
        EXPECTF(strcmp(t->name, names[i]) == 0 && t->linear == l && t->wrap == w && t->mipmap == m,
                "%s: '%s': linear %d, wrap %d, mipmap %d, want '%s': %d, %d, %d", what, t->name, t->linear, t->wrap,
                t->mipmap, names[i], l, w, m);
    }
}

static void ownKeys(void) {
    int before = failures;
    writeText(SCRATCH, "#version 450\n" STAGES);

    wanted = plain;
    passGives("", "a pass without keys");
    oneKey("filter_linear0 = true", &wanted.filter, 1);
    oneKey("filter_linear0 = 1", &wanted.filter, 1);
    oneKey("filter_linear0 = false", &wanted.filter, 0);
    oneKey("wrap_mode0 = clamp_to_edge", &wanted.wrap, SLANG_WRAP_EDGE);
    oneKey("wrap_mode0 = repeat", &wanted.wrap, SLANG_WRAP_REPEAT);
    oneKey("wrap_mode0 = mirrored_repeat", &wanted.wrap, SLANG_WRAP_MIRROR);
    oneKey("wrap_mode0 = clamp_to_border", &wanted.wrap, SLANG_WRAP_BORDER);
    oneKey("wrap_mode0 = sideways", &wanted.wrap, SLANG_WRAP_BORDER); /* (no such word) */
    oneKey("mipmap_input0 = true", &wanted.mipmap, 1);
    oneKey("float_framebuffer0 = true", &wanted.floatFb, 1);
    oneKey("srgb_framebuffer0 = true", &wanted.srgbFb, 1);
    oneKey("frame_count_mod0 = 7", &wanted.frameCountMod, 7);

    scaled("scale_type0 = source\nscale0 = 2", SLANG_SCALE_SOURCE, 2.0f, SLANG_SCALE_SOURCE, 2.0f,
           "source for both axes");
    scaled("scale_type0 = viewport\nscale0 = 0.5", SLANG_SCALE_VIEWPORT, 0.5f, SLANG_SCALE_VIEWPORT, 0.5f,
           "viewport for both axes");
    scaled("scale_type0 = absolute\nscale0 = 320", SLANG_SCALE_ABSOLUTE, 320.0f, SLANG_SCALE_ABSOLUTE, 320.0f,
           "absolute for both axes");
    scaled("scale_type0 = original\nscale0 = 2", SLANG_SCALE_ORIGINAL, 2.0f, SLANG_SCALE_ORIGINAL, 2.0f,
           "original for both axes");
    scaled("scale_type0 = viewport", SLANG_SCALE_VIEWPORT, 1.0f, SLANG_SCALE_VIEWPORT, 1.0f,
           "a scale_type without a scale");
    scaled("scale_type_x0 = absolute\nscale_x0 = 320\nscale_type_y0 = viewport\nscale_y0 = 0.5", SLANG_SCALE_ABSOLUTE,
           320.0f, SLANG_SCALE_VIEWPORT, 0.5f, "each axis with its own keys");
    scaled("scale_type_x0 = source\nscale_x0 = 2\nscale_type0 = viewport\nscale0 = 0.5", SLANG_SCALE_SOURCE, 2.0f,
           SLANG_SCALE_VIEWPORT, 0.5f, "x keys over those for both axes");
    scaled("scale_type_y0 = original\nscale_y0 = 2\nscale_type0 = viewport\nscale0 = 0.5", SLANG_SCALE_VIEWPORT, 0.5f,
           SLANG_SCALE_ORIGINAL, 2.0f, "y keys over those for both axes");
    scaled("scale_type_x0 = absolute\nscale_x0 = 320", SLANG_SCALE_ABSOLUTE, 320.0f, SLANG_SCALE_SOURCE, 1.0f,
           "x keys alone");
    scaled("scale_type_y0 = original\nscale_y0 = 2", SLANG_SCALE_SOURCE, 1.0f, SLANG_SCALE_ORIGINAL, 2.0f,
           "y keys alone");
    wanted = plain;
    passGives("scale0 = 2", "a scale without a scale_type");
    passGives("scale_x0 = 320\nscale_y0 = 0.5", "a scale for each axis without a scale_type");

    passNumbers(1, 10);
    passNumbers(10, 1);

    textureKey("", 0, 0, SLANG_WRAP_BORDER, 0, "textures without keys");
    textureKey("MASK_linear = true", 0, 1, SLANG_WRAP_BORDER, 0, "MASK_linear");
    textureKey("MASK_wrap_mode = repeat", 0, 0, SLANG_WRAP_REPEAT, 0, "MASK_wrap_mode");
    textureKey("MASK_mipmap = true", 0, 0, SLANG_WRAP_BORDER, 1, "MASK_mipmap");
    textureKey("MASK2_linear = true", 1, 1, SLANG_WRAP_BORDER, 0, "MASK2_linear");
    textureKey("MASK2_wrap_mode = clamp_to_edge", 1, 0, SLANG_WRAP_EDGE, 0, "MASK2_wrap_mode");
    textureKey("MASK2_mipmap = true", 1, 0, SLANG_WRAP_BORDER, 1, "MASK2_mipmap");

    EXPECTF(remove(PRESET) == 0, "cannot remove %s", PRESET);
    printf("slangptest: own keys: %d checks failed\n", failures - before);
}

/* The stage's main() is on line `want` of SCRATCH, by the last #line before it
 * (the line after "#line N" is line N) */
static void mainLine(const char* stage, int want, const char* what) {
    const char* at = strstr(stage, "void main");
    const char* mark = NULL;
    for (const char* s = strstr(stage, "#line"); s != NULL && s < at; s = strstr(s + 1, "#line")) {
        mark = s;
    }
    int line = 0;
    char file[64] = "";
    int read = mark != NULL ? sscanf(mark, "#line %d \"%63[^\"]\"", &line, file) : 0;
    EXPECTF(read == 2, "%s: no #line with a number and a file before main()", what);
    if (read == 2) {
        for (const char* s = strchr(mark, '\n') + 1; s < at; s++) {
            line += *s == '\n';
        }
        EXPECTF(line == want, "%s: main() on line %d, want %d", what, line, want);
        EXPECTF(strcmp(file, SCRATCH) == 0, "%s: main() in '%s', want '%s'", what, file, SCRATCH);
    }
}

static void lineNumbers(void) {
    int before = failures;
    writeText(INCLUDED, "#define ONE 1\n#define TWO 2\n");
    writeText(SCRATCH, "#version 450\n"
                       "\n"
                       "#include \"" INCLUDED "\"\n"
                       "\n"
                       "#pragma stage vertex\n"
                       "\n"
                       "void main() {}\n" /* line 7 */
                       "#pragma stage fragment\n"
                       "void main() {}\n"); /* line 9 */
    if (loads(SCRATCH, "line numbers after an #include")) {
        mainLine(preset.pass[0].vertex, 7, "line numbers after an #include, the vertex stage");
        mainLine(preset.pass[0].fragment, 9, "line numbers after an #include, the fragment stage");
    }
    EXPECTF(remove(INCLUDED) == 0, "cannot remove %s", INCLUDED);
    printf("slangptest: line numbers: %d checks failed\n", failures - before);
}

/* Write each LF as the given ending, or cycle through all three for NULL. */
static void writeLines(const char* path, const char* text, const char* ending) {
    static const char* const mixed[] = {"\n", "\r", "\r\n"};
    FILE* f = fopen(path, "wb");
    int written = f != NULL;
    if (f != NULL) {
        int line = 0;
        for (const char* s = text; *s != '\0'; s++) {
            if (*s == '\n') {
                fputs(ending != NULL ? ending : mixed[line++ % 3], f);
            } else {
                fputc(*s, f);
            }
        }
        written = !ferror(f);
        written = fclose(f) == 0 && written;
    }
    EXPECTF(written, "cannot write %s", path);
}

static void lineEndings(void) {
    static const struct {
        const char* what;
        const char* shader;
        const char* include;
    } cases[] = {
        {"LF", "\n", "\n"},
        {"CRLF", "\r\n", "\r\n"},
        {"CR", "\r", "\r"},
        {"LF shader, CR include", "\n", "\r"},
        {"mixed endings in both files", NULL, NULL},
    };
    static const char shader[] = "#version 450\n"
                                 "/*\n#pragma stage fragment\n*/\n"
                                 "\n"
                                 "#include \"" INCLUDED "\"\n"
                                 "#pragma stage vertex\n"
                                 "void main() { gl_Position = vec4(1.0); }\n" /* line 8 */
                                 "#pragma stage fragment\n"
                                 "layout(location = 0) out vec4 color;\n"
                                 "void main() { color = vec4(gray); }\n"; /* line 11 */
    static const char include[] = "#pragma parameter TINT \"Tint\" 0.25 0 1\n"
                                  "#pragma parameter GRAIN \"Grain\" 0.75 0 1\n"
                                  "// ignore /* here\n"
                                  "const float gray = 0.5;\n";
    /* Both stages get the whole include, with blank lines for its parameters. */
    static const char common[] = "#version 450\n"
                                 "#extension GL_GOOGLE_cpp_style_line_directive : require\n"
                                 "#line 2 \"" SCRATCH "\"\n"
                                 "/*\n#pragma stage fragment\n*/\n"
                                 "\n"
                                 "#line 1 \"" INCLUDED "\"\n"
                                 "\n\n"
                                 "// ignore /* here\n"
                                 "const float gray = 0.5;\n"
                                 "#line 7 \"" SCRATCH "\"\n";
    static const char vertex[] = "\nvoid main() { gl_Position = vec4(1.0); }\n\n\n\n";
    static const char fragment[] = "\n\n\nlayout(location = 0) out vec4 color;\n"
                                   "void main() { color = vec4(gray); }\n";
    int before = failures;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const char* what = cases[i].what;
        writeLines(SCRATCH, shader, cases[i].shader);
        writeLines(INCLUDED, include, cases[i].include);
        if (!loads(SCRATCH, what)) {
            continue;
        }
        const SlangParam* p = preset.param;
        EXPECTF(preset.params == 2 && strcmp(p[0].name, "TINT") == 0 && p[0].value == 0.25f &&
                    strcmp(p[1].name, "GRAIN") == 0 && p[1].value == 0.75f,
                "%s: %d parameters, want TINT 0.25 and GRAIN 0.75", what, preset.params);
        const SlangPass* pass = &preset.pass[0];
        size_t n = sizeof(common) - 1;
        EXPECTF(strncmp(pass->vertex, common, n) == 0 && strcmp(pass->vertex + n, vertex) == 0,
                "%s: wrong expansion or main() in the vertex stage", what);
        EXPECTF(strncmp(pass->fragment, common, n) == 0 && strcmp(pass->fragment + n, fragment) == 0,
                "%s: wrong expansion or main() in the fragment stage", what);
        mainLine(pass->vertex, 8, what);
        mainLine(pass->fragment, 11, what);
    }
    EXPECTF(remove(INCLUDED) == 0, "cannot remove %s", INCLUDED);
    printf("slangptest: line endings: %d checks failed\n", failures - before);
}

/* How many of the preset's parameters have this name; *step the last one's */
static int declared(const char* name, float* step) {
    int n = 0;
    for (int i = 0; i < preset.params; i++) {
        if (strcmp(preset.param[i].name, name) == 0) {
            *step = preset.param[i].step;
            n++;
        }
    }
    return n;
}

static void parameterLines(void) {
    static const char* const own[] = {PRESET, OTHER};
    int before = failures;
    writeText(SCRATCH, "#version 450\n"
                       "#pragma parameter TINT \"Tint\" 0.5 0.0 1.0\n"
                       "#pragma parameter SHORT \"Two numbers\" 0.5 0.0\n"
                       "#pragma parameter GRAIN \"Grain\" 0.5 0.0 1.0 0.125\n" STAGES);
    writeText(OTHER, "#version 450\n"
                     "#pragma parameter GRAIN \"Grain\" 0.5 0.0 1.0 0.125\n"
                     "#pragma parameter EDGE \"Edge\" 0.5 0.0 1.0 0.125\n" STAGES);
    writeText(PRESET, "shaders = 2\nshader0 = " SCRATCH "\nshader1 = " OTHER "\n");
    if (loads(PRESET, "#pragma parameter lines")) {
        float step = -1.0f;
        int n = declared("TINT", &step);
        EXPECTF(n == 1 && step == 0.0f, "a parameter without a step: %d of it, step %g, want 1, 0", n, (double)step);
        n = declared("SHORT", &step);
        EXPECTF(n == 0, "a parameter with two numbers: %d of it, want 0", n);
        n = declared("GRAIN", &step);
        EXPECTF(n == 1 && step == 0.125f, "a parameter two passes declare: %d of it, step %g, want 1, 0.125", n,
                (double)step);
        n = declared("EDGE", &step);
        EXPECTF(n == 1 && preset.params == 3, "the second pass's own parameter: %d of it, %d in all, want 1, 3", n,
                preset.params);
    }
    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++) {
        EXPECTF(remove(own[i]) == 0, "cannot remove %s", own[i]);
    }
    printf("slangptest: parameter lines: %d checks failed\n", failures - before);
}

/* A shader with these lines loads, its pass's format and alias the wanted ones */
static void formatAndName(const char* lines, const char* format, const char* name, const char* what) {
    char text[512];
    snprintf(text, sizeof(text), "#version 450\n%s\n" STAGES, lines);
    writeText(SCRATCH, text);
    if (loads(SCRATCH, what)) {
        const SlangPass* pass = &preset.pass[0];
        EXPECTF(strcmp(pass->format, format) == 0, "%s: the format '%s', want '%s'", what, pass->format, format);
        EXPECTF(strcmp(pass->alias, name) == 0, "%s: the alias '%s', want '%s'", what, pass->alias, name);
    }
}

static void formatAndNameLines(void) {
    int before = failures;
    formatAndName("#pragma format R16G16B16A16_SFLOAT // HDR", "R16G16B16A16_SFLOAT", "",
                  "a // comment after a format");
    formatAndName("#pragma name Blur // first pass", "", "Blur", "a // comment after a name");
    formatAndName("#pragma format R16G16B16A16_SFLOAT /* HDR */", "R16G16B16A16_SFLOAT", "",
                  "a /* comment after a format");
    formatAndName("#pragma name Blur /* first pass */", "", "Blur", "a /* comment after a name");
    formatAndName("#pragma format // none", "", "", "a comment in place of a format");
    formatAndName("#pragma format R16G16B16A16_SFLOAT\n#pragma name Blur", "R16G16B16A16_SFLOAT", "Blur",
                  "a format and a name without a comment");
    formatAndName("#pragma format R16G16B16A16_SFLOAT  \n#pragma name Blur  ", "R16G16B16A16_SFLOAT", "Blur",
                  "spaces after a format and a name");
    formatAndName("#pragma format R16G16B16A16_SFLOAT\t\n#pragma name Blur\t", "R16G16B16A16_SFLOAT", "Blur",
                  "a tab after a format and a name");

    writeText(SCRATCH, "#version 450\n#pragma name Blur\n" STAGES);
    alias("alias0 = GLOW", "GLOW", "an alias0 over the shader's #pragma name");
    EXPECTF(remove(PRESET) == 0, "cannot remove %s", PRESET);
    printf("slangptest: format and name lines: %d checks failed\n", failures - before);
}

#define TINT_LINE "#pragma parameter TINT \"Tint\" 0.75 0.0 2.0 0.125\n"
#define OLD_TINT_LINE "#pragma parameter TINT \"Old\" 0.25 0.0 0.5 0.125\n"

/* A shader with these lines loads, with `count` parameters */
static int declares(const char* lines, int count, const char* what) {
    char text[4096];
    snprintf(text, sizeof(text), "#version 450\n%s\n" STAGES, lines);
    writeText(SCRATCH, text);
    int ok = loads(SCRATCH, what);
    if (ok) {
        ok = preset.params == count;
        EXPECTF(ok, "%s: %d parameters, want %d", what, preset.params, count);
    }
    return ok;
}

static int hasLine(const char* stage, const char* line) {
    size_t n = strlen(line);
    while (strncmp(stage, line, n) != 0 || (stage[n] != '\n' && stage[n] != '\0')) {
        const char* end = strchr(stage, '\n');
        if (end == NULL) {
            return 0;
        }
        stage = end + 1;
    }
    return 1;
}

/* The loaded shader has this line, whole, in its vertex stage or not, and in its fragment stage or not */
static void lineIn(const char* line, int vertex, int fragment, const char* what) {
    int v = hasLine(preset.pass[0].vertex, line), f = hasLine(preset.pass[0].fragment, line);
    EXPECTF(v == vertex && f == fragment, "%s: the line '%s' in the vertex stage: %d, the fragment stage: %d, want %d, %d",
            what, line, v, f, vertex, fragment);
}

static void blockComments(void) {
    int before = failures;
    const char* what = "a commented-out parameter above the live one";
    if (declares("/*\n" OLD_TINT_LINE "*/\n" TINT_LINE, 1, what)) {
        const SlangParam* p = &preset.param[0];
        EXPECTF(p->value == 0.75f && p->max == 2.0f, "%s: %g, at most %g, want 0.75, 2", what, (double)p->value,
                (double)p->max);
    }
    declares("/*\n" OLD_TINT_LINE "*/", 0, "a commented-out parameter alone");
    declares("/*\n#include \"" NOT_INCLUDED "\"\n*/", 0, "a commented-out #include of a missing file");

    /* (of two names the first stands, of two formats the last) */
    formatAndName("/*\n#pragma name Old\n#pragma format R8G8B8A8_UNORM\n*/", "", "",
                  "a commented-out name and format alone");
    formatAndName("/*\n#pragma name Old\n*/\n#pragma name Blur\n"
                  "#pragma format R16G16B16A16_SFLOAT\n/*\n#pragma format R8G8B8A8_UNORM\n*/",
                  "R16G16B16A16_SFLOAT", "Blur", "a commented-out name and format by the live ones");
    what = "a commented-out #pragma stage";
    writeText(SCRATCH, "#version 450\n"
                       "#pragma stage vertex\n"
                       "void main() {}\n"
                       "/*\n"
                       "#pragma stage fragment\n"
                       "*/\n"
                       "void inVertex() {}\n"
                       "#pragma stage fragment\n"
                       "void main() {}\n");
    if (loads(SCRATCH, what)) {
        lineIn("void inVertex() {}", 1, 0, what);
    }

    what = "comments opened on a removed line";
    writeText(INCLUDED, "#define ONE 1\n");
    writeText(SCRATCH, "#version 450\n"
                       "#pragma parameter TINT \"Tint\" 0.75 0.0 2.0 0.125 /* the colour,\n"
                       "in both stages */\n"
                       "#include \"" INCLUDED "\" /* the numbers,\n"
                       "in both stages too */\n"
                       "#pragma stage vertex\n"
                       "void main() {}\n" /* line 7 */
                       "#pragma stage fragment\n"
                       "void main() {}\n"); /* line 9 */
    if (loads(SCRATCH, what)) {
        lineIn("/*in both stages */", 1, 1, "a comment opened on a #pragma parameter line");
        lineIn("/*in both stages too */", 1, 1, "a comment opened on an #include line");
        mainLine(preset.pass[0].vertex, 7, "comments opened on a removed line, the vertex stage");
        mainLine(preset.pass[0].fragment, 9, "comments opened on a removed line, the fragment stage");
    }
    EXPECTF(remove(INCLUDED) == 0, "cannot remove %s", INCLUDED);

    what = "a description with the starts of comments";
    if (declares("#pragma parameter EDGE \"Old /* and // new\" 0.5 0.0 1.0 0.125\n" TINT_LINE, 2, what)) {
        EXPECTF(strcmp(preset.param[0].desc, "Old /* and // new") == 0, "%s: '%s'", what, preset.param[0].desc);
        EXPECTF(strcmp(preset.param[1].name, "TINT") == 0, "%s: then '%s', want 'TINT'", what, preset.param[1].name);
    }
    printf("slangptest: block comments: %d checks failed\n", failures - before);
}

/* Where a comment starts and ends, and which stage has its lines */
static void commentEnds(void) {
    int before = failures;
    char text[2400];
    declares("/*/\n" TINT_LINE "*/", 0, "a slash right after a comment's start");
    declares("/* 5\" // */\n" TINT_LINE, 1, "a quote and two slashes inside a comment");
    declares("// a /* here\n" TINT_LINE, 1, "a comment's start after two slashes");
    declares("#pragma parameter EDGE \"Old // new\" 0.5 0.0 1.0 0.125 /* the edge,\n" TINT_LINE "*/", 1,
             "a comment after two slashes in a description");
    declares("#pragma name 5\"\n/*\n" TINT_LINE "*/", 0, "a quote left open on the line above a comment");
    snprintf(text, sizeof(text), "%2200s\n" TINT_LINE "*/", "/*");
    declares(text, 0, "a comment's start far along a line");

    const char* what = "comments in one stage";
    writeText(SCRATCH, "#version 450\n"
                       "#pragma stage vertex\n"
                       "void main() {}\n"
                       "/*\n"
                       "#line 90\n"
                       "*/\n"
                       "#pragma stage fragment /* the colour,\n"
                       "in this stage */\n"
                       "void main() {}\n"); /* line 9 */
    if (loads(SCRATCH, what)) {
        lineIn("#line 90", 1, 0, "a #line in a comment");
        lineIn("/*in this stage */", 0, 1, "a comment opened on a #pragma stage line");
        mainLine(preset.pass[0].fragment, 9, "comments in one stage, the fragment stage");
    }
    printf("slangptest: comment ends: %d checks failed\n", failures - before);
}

/* A shader with these lines loads, its one parameter at 0.5 */
static void oneAtHalf(const char* lines, const char* what) {
    if (declares(lines, 1, what)) {
        EXPECTF(preset.param[0].value == 0.5f, "%s: %g, want 0.5", what, (double)preset.param[0].value);
    }
}

static void spacedDirectives(void) {
    int before = failures;
    oneAtHalf("# pragma parameter TINT \"Tint\" 0.5 0.0 1.0 0.125", "a parameter, a space after the #");
    oneAtHalf("#\tpragma parameter TINT \"Tint\" 0.5 0.0 1.0 0.125", "a parameter, a tab after the #");
    formatAndName("# pragma format R16G16B16A16_SFLOAT\n# pragma name Blur", "R16G16B16A16_SFLOAT", "Blur",
                  "a format and a name, a space after the #");

    writeText(INCLUDED, "#pragma parameter TINT \"Tint\" 0.5 0.0 1.0 0.125\n");
    oneAtHalf("#  include \"" INCLUDED "\"", "an #include, two spaces after the #");
    oneAtHalf("#include\"" INCLUDED "\"", "an #include without a space before the quote");
    EXPECTF(remove(INCLUDED) == 0, "cannot remove %s", INCLUDED);

    const char* what = "stages, a space after the #";
    writeText(SCRATCH, "#version 450\n"
                       "# pragma stage vertex\n"
                       "void main() { int v; }\n"
                       "# pragma stage fragment\n"
                       "void main() { int f; }\n");
    if (loads(SCRATCH, what)) {
        lineIn("void main() { int v; }", 1, 0, what);
        lineIn("void main() { int f; }", 0, 1, what);
    }

    declares("/*\n# pragma parameter TINT \"Tint\" 0.5 0.0 1.0 0.125\n# include \"" NOT_INCLUDED "\"\n*/", 0,
             "commented-out lines, a space after the #");
    printf("slangptest: spaced directives: %d checks failed\n", failures - before);
}

/* Words that only start as a known one, and known ones without a space after them */
static void directiveWords(void) {
    static const char* const own[] = {PRESET, OTHER};
    int before = failures;
    const char* what = "#pragma parameters";
    if (declares("#pragma parameters X \"X\" 0 0 1", 0, what)) {
        lineIn("#pragma parameters X \"X\" 0 0 1", 1, 1, what);
    }
    formatAndName("#pragma formatted", "", "", "#pragma formatted");
    formatAndName("#pragma format2 A\n#pragma format_of A", "", "", "a digit and a _ after 'format'");
    what = "a comment right after 'format'";
    if (declares("#pragma format// none", 0, what)) {
        lineIn("#pragma format// none", 0, 0, what); /* (taken: not left in the text) */
    }

    writeText(SCRATCH, "#version 450\n" STAGES);
    refusedShader("#version 450\n#pragma stage vertexx\nvoid main() {\n}\n#pragma stage fragment\nvoid main() {\n}\n",
                  OTHER ": unknown #pragma stage vertexx", "#pragma stage vertexx");
    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++) {
        EXPECTF(remove(own[i]) == 0, "cannot remove %s", own[i]);
    }
    printf("slangptest: directive words: %d checks failed\n", failures - before);
}

/* A shader whose stages have these functions, each with an empty body, loads */
static void stagesLoad(const char* vertex, const char* fragment, const char* what) {
    char text[256];
    snprintf(text, sizeof(text), "#version 450\n#pragma stage vertex\n%s {\n}\n#pragma stage fragment\n%s {\n}\n",
             vertex, fragment);
    writeText(SCRATCH, text);
    loads(SCRATCH, what);
}

static void mainSpacing(void) {
    static const char* const own[] = {PRESET, OTHER};
    int before = failures;
    stagesLoad("void  main()", "void main()", "two spaces before main, the vertex stage");
    stagesLoad("void main()", "void  main()", "two spaces before main, the fragment stage");
    stagesLoad("void\tmain()", "void main()", "a tab before main, the vertex stage");
    stagesLoad("void main()", "void\tmain()", "a tab before main, the fragment stage");
    stagesLoad("void\nmain()", "void main()", "a line break before main, the vertex stage");
    stagesLoad("void main()", "void\nmain()", "a line break before main, the fragment stage");
    stagesLoad("void main (void)", "void main (void)", "a space after main");
    stagesLoad("void helper() {\n}\nvoid main()", "void helper() {\n}\nvoid main()", "a function before main()");

    writeText(SCRATCH, "#version 450\n" STAGES);
    refusedShader("#version 450\n#pragma stage vertex\nvoid main() {\n}\n#pragma stage fragment\nvoid mainImage() {\n}\n",
                  OTHER ": no #pragma stage vertex and fragment", "a fragment stage with only mainImage()");
    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++) {
        EXPECTF(remove(own[i]) == 0, "cannot remove %s", own[i]);
    }
    printf("slangptest: main spacing: %d checks failed\n", failures - before);
}

/* Three changed parameters into a buffer of every size from 1 byte to more than enough */
static void shortBuffers(void) {
    static const char full[] = "TINT=0.25;X=0.75;EDGE=0.125";
    char names[3][SLANG_NAME] = {"TINT", "X", "EDGE"};
    int before = failures;
    if (!writeShader(names, 3) || !apply(full, 3, "a short buffer")) {
        return;
    }
    for (size_t cap = 1; cap <= sizeof(full) + 1; cap++) {
        char out[sizeof(full) + 8];
        size_t want = 0; /* the text's length up to the last item's end that fits */
        for (size_t i = 1; i < sizeof(full) && i < cap; i++) {
            want = full[i] == ';' || full[i] == '\0' ? i : want;
        }
        memset(out, '!', sizeof(out));
        slangParamsText(&preset, out, cap);
        const char* end = memchr(out, '\0', cap);
        EXPECTF(end != NULL, "a short buffer, %zu bytes: no end", cap);
        if (end != NULL) {
            EXPECTF((size_t)(end - out) == want && memcmp(out, full, want) == 0,
                    "a short buffer, %zu bytes: '%s', want '%.*s'", cap, out, (int)want, full);
        }
        size_t past = 0;
        for (size_t i = cap; i < sizeof(out); i++) {
            past += out[i] != '!';
        }
        EXPECTF(past == 0, "a short buffer, %zu bytes: %zu written past them", cap, past);
    }
    printf("slangptest: short buffers: %d checks failed\n", failures - before);
}

/* No texture's name from the uniform in a buffer of `cap` bytes, which stays as it was */
static void noSize(const char* member, size_t cap) {
    char out[SLANG_NAME + 1] = "";
    memset(out, '!', SLANG_NAME);
    int got = slangSizeTexture(member, out, cap);
    EXPECTF(!got && strspn(out, "!") == SLANG_NAME, "'%s', a buffer of %zu bytes: %d and '%s', want 0, unchanged",
            member, cap, got, out);
}

/* The uniform is the size of the texture `want`: in a buffer the name just fits, not in a shorter one */
static void sizeOf(const char* member, const char* want) {
    char out[SLANG_NAME + 1] = "";
    size_t cap = strlen(want) + 1;
    memset(out, '!', SLANG_NAME);
    int got = slangSizeTexture(member, out, cap);
    EXPECTF(got && strcmp(out, want) == 0, "%s: the texture '%s', want '%s'", member, got ? out : "", want);
    EXPECTF(strspn(out + cap, "!") == SLANG_NAME - cap, "%s: written past a buffer of %zu bytes", member, cap);
    while (cap-- > 0) {
        noSize(member, cap);
    }
}

static void sizeNames(void) {
    int before = failures;
    sizeOf("PassOutputSize0", "PassOutput0");
    sizeOf("PassOutputSize12", "PassOutput12");
    sizeOf("OriginalHistorySize1", "OriginalHistory1");
    sizeOf("PassFeedbackSize0", "PassFeedback0");
    sizeOf("SourceSize", "Source");
    sizeOf("BlurSize", "Blur");
    sizeOf("PassOutput0Size", "PassOutput0");
    noSize("Size", SLANG_NAME);
    noSize("PassOutputSize0x", SLANG_NAME);
    noSize("FrameCount", SLANG_NAME);
    noSize("", SLANG_NAME);
    printf("slangptest: size names: %d checks failed\n", failures - before);
}

/* The recommended looks' files: where the development repository keeps them, and where the public one does */
static const char* const lookFolders[] = {XG_ROOT "/tools/publish/repo-port/shader-presets/slang",
                                          XG_ROOT "/shader-presets/slang"};
/* The table they are made from: a row's strings are the file, the name, what it is, the common parameters and those
 * of the three variants */
#define LOOK_TABLE XG_ROOT "/port/src/ui/shaders.cpp"
enum { SETUPS = 9, VARIANTS = 3, ROW = 4 + VARIANTS, LOOK_PARAMS = 64 };

/* The strings of C++ text up to a line that starts with "};", cut out in place, adjacent ones as one: how many */
static int stringsOf(char* s, char** out, int max) {
    int count = 0, adjacent = 0;
    char* w = NULL; /* the end of the last one's text */
    while (*s != '\0' && strncmp(s, "\n};", 3) != 0) {
        if (*s != '"') {
            adjacent = adjacent && isspace((unsigned char)*s);
            s++;
            continue;
        }
        if (!adjacent) {
            if (count == max) {
                return max + 1;
            }
            out[count++] = w = s + 1;
        }
        for (s++; *s != '\0' && *s != '"'; s++) {
            *w++ = *s;
        }
        s += *s == '"';
        *w = '\0';
        adjacent = 1;
    }
    return count;
}

/* The shipped file of a row's variant loads from a folder beside crt/, and its parameters have the table's values */
static void shippedLook(const char* folder, char* const* row, int variant) {
    static const char* const variants[VARIANTS] = {"sharp", "standard", "soft"};
    static char names[LOOK_PARAMS][SLANG_NAME];
    float values[LOOK_PARAMS];
    char name[128], path[1024], copy[256], base[256], look[1024];
    char shader[8192] = "#version 450\n#pragma parameter UNNAMED \"Unnamed\" 0.5 0.0 1.0 0.125\n";
    int params = 0;
    snprintf(name, sizeof(name), "%.*s-%s.slangp", (int)strcspn(row[0], "."), row[0], variants[variant]);
    snprintf(look, sizeof(look), "%s;%s", row[3], row[4 + variant]);
    for (char* item = strtok(look, ";"); item != NULL && params < LOOK_PARAMS; item = strtok(NULL, ";"), params++) {
        char value[32] = "";
        int read = sscanf(item, "%63[^=]=%31s", names[params], value);
        EXPECTF(read == 2, "%s: '%s' in the table is not name=value", name, item);
        values[params] = (float)atof(value);
        add(shader, sizeof(shader), "#pragma parameter %s \"Parameter %d\" %g -1000 1000 0.125\n", names[params], params,
            (double)values[params] + 1.0);
    }
    add(shader, sizeof(shader), "%s", STAGES);
    writeText(SUB "/crt/stub.slang", shader);
    snprintf(base, sizeof(base), SUB "/crt/%s", row[0]);
    writeText(base, "shaders = 1\nshader0 = stub.slang\n");

    snprintf(path, sizeof(path), "%s/%s", folder, name);
    snprintf(copy, sizeof(copy), SUB "/looks/%s", name);
    int copied = SDL_CopyFile(path, copy);
    EXPECTF(copied, "cannot copy %s: %s", path, SDL_GetError());
    if (copied && loads(copy, name)) {
        EXPECTF(preset.params == params + 1, "%s: %d parameters, want %d", name, preset.params, params + 1);
        EXPECTF(preset.param[0].value == 0.5f, "%s: UNNAMED %g, want 0.5", name, (double)preset.param[0].value);
        for (int i = 0; i < params && i + 1 < preset.params; i++) {
            const SlangParam* p = &preset.param[i + 1];
            EXPECTF(strcmp(p->name, names[i]) == 0 && p->value == values[i], "%s: %s %.9g, want %s %.9g", name, p->name,
                    (double)p->value, names[i], (double)values[i]);
        }
    }
    EXPECTF(!copied || remove(copy) == 0, "cannot remove %s", copy);
    EXPECTF(remove(base) == 0, "cannot remove %s", base);
    EXPECTF(remove(SUB "/crt/stub.slang") == 0, "cannot remove %s", SUB "/crt/stub.slang");
}

static void shippedLooks(void) {
    static const char* const dirs[] = {SUB, SUB "/crt", SUB "/looks"};
    char* cells[SETUPS * ROW];
    int before = failures, files = 0;
    const char* folder = lookFolders[SDL_GetPathInfo(lookFolders[0], NULL) ? 0 : 1];
    SDL_free(SDL_GlobDirectory(folder, "*.slangp", 0, &files));
    EXPECTF(files == SETUPS * VARIANTS, "%d looks in %s, want %d", files, folder, SETUPS * VARIANTS);
    char* source = SDL_LoadFile(LOOK_TABLE, NULL);
    char* table = source != NULL ? strstr(source, "const RecommendedShader shaders[] = {") : NULL;
    int count = table != NULL ? stringsOf(table, cells, SETUPS * ROW) : 0;
    EXPECTF(count == SETUPS * ROW, "%d strings in the table of %s, want %d", count, LOOK_TABLE, SETUPS * ROW);
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        EXPECTF(SDL_CreateDirectory(dirs[i]), "cannot make %s: %s", dirs[i], SDL_GetError());
    }
    for (int i = 0; count == SETUPS * ROW && i < SETUPS * VARIANTS; i++) {
        shippedLook(folder, cells + i / VARIANTS * ROW, i % VARIANTS);
    }
    for (size_t i = sizeof(dirs) / sizeof(dirs[0]); i-- > 0;) {
        EXPECTF(SDL_RemovePath(dirs[i]), "cannot remove %s: %s", dirs[i], SDL_GetError());
    }
    SDL_free(source);
    printf("slangptest: %d shipped looks: %d checks failed\n", files, failures - before);
}

int main(void) {
    longTexts();
    items();
    fineValues();
    byteOrderMarks();
    references();
    subdirectory();
    values();
    refusals();
    longLists();
    ownKeys();
    lineNumbers();
    lineEndings();
    parameterLines();
    formatAndNameLines();
    blockComments();
    commentEnds();
    spacedDirectives();
    directiveWords();
    mainSpacing();
    shortBuffers();
    sizeNames();
    shippedLooks();
    slangFree(&preset);
    EXPECTF(remove(SCRATCH) == 0, "cannot remove %s", SCRATCH);
    printf("slangptest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
