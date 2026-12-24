/* The update manifest and its signature (update/update_manifest.c), disc-free:
 * Monocypher's Ed25519 on RFC 8032's test vectors 1-3; a manifest made and
 * signed by packaging/update_manifest.py with a FIXTURE key (its seed is public,
 * SHA-256 of "xenogears-pc update manifest test key: public, trusted by no
 * build"): its signature verifies, one changed byte of the manifest or the
 * signature does not, another key's id is not tried, and the build's own keys
 * (the release key) do not trust it; the manifest's fields, and manifests
 * refused; release versions in order; this build's platform name.
 *
 * A day release's manifest (YYYY.MM.DD.R, made and signed the same way, with
 * the date= and min= lines added after the day form) as the updaters before the
 * day form read it (shippedreader.h, their reader kept as it shipped): its
 * version= a YYYY.MM.N they accept and order after their own, date= and min=
 * passed over, and the release.txt of its tarball and zip naming that same
 * version, so they install it; this build reads the version itself, from
 * release=, and its date and floor. A manifest made before dates (the first
 * fixture) is still read, with no date and no floor.
 *
 *     updatemanifesttest [MANIFEST SIGNATURE]
 *
 * Given a release's two files (xenogears-pc-update.txt and its .sig), it also
 * checks them as the app would: signed by a key this build trusts, and a
 * manifest it accepts. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "monocypher-ed25519.h"
#include "shippedreader.h"
#include "update/update_manifest.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void hex(const char* s, uint8_t* out, size_t n) {
    for (size_t i = 0; i < n; i++) {
        unsigned v;
        sscanf(s + 2 * i, "%2x", &v);
        out[i] = (uint8_t)v;
    }
}

/* RFC 8032 section 7.1, TEST 1-3: public key, message, signature. */
static const char* const RFC[3][3] = {
    {"d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "",
     "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"},
    {"3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", "72",
     "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00"},
    {"fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025", "af82",
     "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a"},
};

/* FIXTURE: packaging/update_manifest.py make and sign before date= and min= were written (six labelled stand-in
 * assets, not a release): a manifest as the releases before them published it. */
static const char MANIFEST[] =
    "# xenogears-pc's update manifest: what the in-app updater reads (port/src/update/update_manifest.h).\n"
    "format=1\n"
    "version=2026.11.27\n"
    "page=https://github.com/EtherAura/xenogears-pc/releases/tag/v2026.11.27\n"
    "download=https://github.com/EtherAura/xenogears-pc/releases/download/v2026.11.27/\n"
    "updates=off\n"
    "asset=tarball linux-x86_64 53 154628ca365a54c235257b1a6291d7e0d64fc4746d9e3901e27549dd4ffb488f00743347567dfa3d11eac4e92427b71e1b11254beeffae49909f8dfa795608f4 xenogears-pc-2026.11.27-linux-x86_64.tar.gz\n"
    "asset=deb linux-x86_64 43 e3d3c18f25517db6eb8578fe68e17de298dc3f1a94df15758babbe27ca4e59e6203afd122fc95c1e168dd441a3e9881911d8e4690c703decf5946de64ac4b513 xenogears-pc_2026.11.27_amd64.deb\n"
    "asset=zip windows-x64 49 f9d0ef0dd95fcbab4d136d37a34414df060b066c3e620accae9cf4d550070318f64340a8532ce4958d8745e3f54994b402b70ee6b18ac294b81346b1b9f20f89 xenogears-pc-2026.11.27-windows-x64.zip\n"
    "asset=setup windows-x64 55 c08b1a87df250ee2e45cdefe5e63d2f250f5c1088c9395816bfcd903ae1494b8126581f2af8f66aea9f1fa2dc3879051cb509c0f675e52a995de12e038a67473 xenogears-pc-2026.11.27-windows-x64-setup.exe\n"
    "asset=android android-arm64-v8a 55 7d890831a5d06535c409173e12db500b5f8c07805513480d8c1a7b760934746138ff8f54d1bbd497d4d4aa4ab722f246bbceb3b11ca8a3fc096e72eb015482fb xenogears-pc-2026.11.27-android-arm64-v8a.apk\n"
    "asset=android android-x86_64 52 ca9a3a11fea0adcd2e64b3c1951694aa9b925018eb0845a9a64ccff6c4790760e386a3c452b73d9ac24283f4ccfb7003dfe12a28b4be4508374a665554dbe164 xenogears-pc-2026.11.27-android-x86_64.apk\n";
static const char SIGNATURE[] =
    "ed25519 d3e48762aa9fecf4 q/qz+uzf3pFA7gTgXofMb4f2BU/rtXZ2Bp5R8ubujXldJ5QrhUdrq8MZS29iiqTHIPC7czVa/uczxD5rl7r+Cw==\n";
static const char* const FIXTURE_KEY = "d3e48762aa9fecf41f07ca7fd729500385c2c62a7e9bf36c461bb0680ea52196";
/* FIXTURE: make (--date 1796083200 --min 2026.11.27) and sign for a day release (its seven stand-in assets,
 * the Steam Deck's archive among them; tools/test_update_manifest.py remakes it). */
#define DAY_MADE 1796083200LL
static const char MANIFEST_DAY[] =
    "# xenogears-pc's update manifest: what the in-app updater reads (port/src/update/update_manifest.h).\n"
    "format=1\n"
    "version=2026.12.100\n"
    "release=2026.12.01.0\n"
    "date=1796083200\n"
    "min=2026.11.27\n"
    "page=https://github.com/EtherAura/xenogears-pc/releases/tag/v2026.12.01.0\n"
    "download=https://github.com/EtherAura/xenogears-pc/releases/download/v2026.12.01.0/\n"
    "updates=off\n"
    "asset=tarball linux-x86_64 55 ad19dd0bc69ba4341d9dc0193c9028b88823f7abcc6605212178400860f731a0823af689887472cdff27754715a688e60d26b31e38d9571b9572836680491d0f xenogears-pc-2026.12.01.0-linux-x86_64.tar.gz\n"
    "asset=deb linux-x86_64 45 6f1d28fbb3b62906a707866cb003716ce725b4ae8d60167faf9c0b21d01a7a783b188ad4f127c3feea53edbfde9d1ead090ec56916fc3f8b0d75066c4bf740db xenogears-pc_2026.12.01.0_amd64.deb\n"
    "asset=tarball steamdeck-x86_64 59 d6b2113ab548c1351631108df7425576d809104212ed420865f3ca735f2b2ce6feeb92d292c5a0cee6abaa29c4c635a5576221ea07c5be5984a9e2aa5c937725 xenogears-pc-2026.12.01.0-steamdeck-x86_64.tar.gz\n"
    "asset=zip windows-x64 51 049c663f40533e5ef441fae1f2d061014dc9a8fe5e5e28b655f596ea8815a1a7d5c50e3ee7d51910e352cb0c1ffdf4e4acd268c8f4d2853b148c2db6aa6b3bf2 xenogears-pc-2026.12.01.0-windows-x64.zip\n"
    "asset=setup windows-x64 57 83432fa058193e4c77ddd267b5b6da4e1011d3870d2a56afa6fe86c9f2ed5b551fc233b4b72c9c8544a7da46070fdfaa5460f2d783293f91bf54e25deb8ed011 xenogears-pc-2026.12.01.0-windows-x64-setup.exe\n"
    "asset=android android-arm64-v8a 57 62cfcd7773a99829cb0e1a0098663e3f32530750d2c39ec48649c10ed1760536631edbd84c866f564af3f22f4b7909cfd4faca1056fa1ab0d70bd58dacbb813d xenogears-pc-2026.12.01.0-android-arm64-v8a.apk\n"
    "asset=android android-x86_64 54 80c724355d0594554f2a99fcee60ad39c5a0ae6eb32b50c9b27e6aed86589d17fb153535d214aab1fbfa594500fa6a70de6888cc7164272df78479bf795acd3b xenogears-pc-2026.12.01.0-android-x86_64.apk\n";
static const char SIGNATURE_DAY[] =
    "ed25519 d3e48762aa9fecf4 stAiyuRrMkk9ItTWB1/mxGAeAmuqVgMd+3DakpD2awiumTOpsR/2eqQZji+ouoDoPuF0IFBvlNKQMTilDsPvAQ==\n";
/* The release.txt of that release's tarball and zip, as packaging/linux_release.py and windows_release.py write
 * them (tools/test_update_manifest.py checks they do). */
static const char DAY_TARBALL_RELEASE[] = "version=2026.12.100\nrelease=2026.12.01.0\nkind=tarball\n";
static const char DAY_ZIP_RELEASE[] = "version=2026.12.100\nrelease=2026.12.01.0\nkind=zip\n";
/* Releases in the order they came out: the last YYYY.MM.N ones, then day releases. */
static const char* const IN_ORDER[] = {"2026.10.1234567", "2026.11.9",     "2026.11.29",   "2026.11.40",
                                       "2026.12.01.0",    "2026.12.01.1",  "2026.12.01.99", "2026.12.02.0",
                                       "2026.12.09.5",    "2026.12.10.0",  "2026.12.31.99", "2027.01.01.0",
                                       "2028.02.29.0",    "2099.12.31.99"};

static int parses(const char* text, const char* needle) {
    UpdateManifest m;
    char why[160] = "";
    int ok = updateManifestParse(text, strlen(text), &m, why, sizeof why);
    if (needle == NULL) return ok;
    if (ok || strstr(why, needle) == NULL) printf("  refusal was: %s\n", why);
    return !ok && strstr(why, needle) != NULL;
}

/* parses(), for text of n bytes that may hold a NUL. */
static int parsesBytes(const char* text, size_t n, const char* needle) {
    UpdateManifest m;
    char why[160] = "";
    int ok = updateManifestParse(text, n, &m, why, sizeof why);
    if (needle == NULL) return ok;
    if (ok || strstr(why, needle) == NULL) printf("  refusal was: %s\n", why);
    return !ok && strstr(why, needle) != NULL;
}

/* A sig file of one ed25519 line, with the fixture key's id and this base64, checked against MANIFEST: 1 when
 * it is refused as signed by no trusted key (the line passed over as not a signature). */
static int sigPassedOver(const char* manifest, const char* b64, const uint8_t (*keys)[32], int keyCount) {
    char sig[256], why[160] = "";
    snprintf(sig, sizeof sig, "ed25519 d3e48762aa9fecf4 %s\n", b64);
    int ok = updateSignatureCheck((const uint8_t*)manifest, strlen(manifest), sig, strlen(sig), keys, keyCount, why,
                                  sizeof why);
    if (ok || strstr(why, "signed by no key this build trusts") == NULL)
        printf("  %s: %s\n", b64, ok ? "accepted" : why);
    return !ok && strstr(why, "signed by no key this build trusts") != NULL;
}

/* A whole file, up to max bytes and a terminating NUL; 0 when it is missing or longer. */
static size_t slurp(const char* path, char* out, size_t max) {
    FILE* f = fopen(path, "rb");
    if (f == NULL) return 0;
    size_t n = fread(out, 1, max + 1, f);
    fclose(f);
    if (n > max) return 0;
    out[n] = '\0';
    return n;
}

static void releaseFiles(const char* manifestPath, const char* sigPath) {
    static char text[UPDATE_MANIFEST_MAX + 1], sig[UPDATE_SIGNATURE_MAX + 1];
    size_t n = slurp(manifestPath, text, UPDATE_MANIFEST_MAX);
    size_t sn = slurp(sigPath, sig, UPDATE_SIGNATURE_MAX);
    char why[160] = "";
    UpdateManifest m;
    CHECK(n > 0 && sn > 0);
    int trusted = updateSignatureTrusted((const uint8_t*)text, n, sig, sn, why, sizeof why);
    printf("%s: %s\n", sigPath, trusted ? "signed by a key this build trusts" : why);
    CHECK(trusted == 1);
    int parsed = updateManifestParse(text, n, &m, why, sizeof why);
    if (parsed) {
        printf("%s: version %s, updates %s, %d asset(s)\n", manifestPath, m.version, m.updates ? "on" : "off",
               m.assets);
    } else {
        printf("%s: %s\n", manifestPath, why);
    }
    CHECK(parsed == 1);
}

int main(int argc, char** argv) {
    if (argc != 1 && argc != 3) {
        printf("usage: updatemanifesttest [MANIFEST SIGNATURE]\n");
        return 2;
    }
    if (argc == 3) releaseFiles(argv[1], argv[2]);

    /* Monocypher's Ed25519 is RFC 8032's. */
    for (int t = 0; t < 3; t++) {
        uint8_t key[32], msg[2], sig[64];
        size_t n = strlen(RFC[t][1]) / 2;
        hex(RFC[t][0], key, 32);
        hex(RFC[t][1], msg, n);
        hex(RFC[t][2], sig, 64);
        CHECK(crypto_ed25519_check(sig, key, msg, n) == 0);
        sig[63] ^= 0x01;
        CHECK(crypto_ed25519_check(sig, key, msg, n) != 0);
    }

    /* The fixture's signature. */
    uint8_t keys[2][32];
    hex(RFC[0][0], keys[0], 32); /* another key first: only the one with the line's id is tried */
    hex(FIXTURE_KEY, keys[1], 32);
    size_t n = strlen(MANIFEST), sn = strlen(SIGNATURE);
    char why[160] = "";
    CHECK(updateSignatureCheck((const uint8_t*)MANIFEST, n, SIGNATURE, sn, keys, 2, why, sizeof why) == 1);
    CHECK(updateSignatureCheck((const uint8_t*)MANIFEST, n, SIGNATURE, sn, keys, 1, why, sizeof why) == 0);
    CHECK(strstr(why, "no key this build trusts") != NULL);
    CHECK(updateSignatureTrusted((const uint8_t*)MANIFEST, n, SIGNATURE, sn, why, sizeof why) == 0);
    CHECK(updateTrustedKeyCount() == 1 && strstr(why, "no key this build trusts") != NULL);
    CHECK(updateSignatureCheck((const uint8_t*)MANIFEST, n, SIGNATURE, sn, keys, 0, why, sizeof why) == 0);
    CHECK(strstr(why, "trusts no release key yet") != NULL);
    {
        char text[sizeof MANIFEST];
        memcpy(text, MANIFEST, sizeof MANIFEST);
        char* off = strstr(text, "updates=off");
        CHECK(off != NULL);
        if (off != NULL) memcpy(off, "updates=on ", 11); /* the switch flipped: the same length */
        CHECK(updateSignatureCheck((const uint8_t*)text, n, SIGNATURE, sn, keys, 2, why, sizeof why) == 0);
        CHECK(strstr(why, "does not match") != NULL);
        CHECK(updateSignatureCheck((const uint8_t*)MANIFEST, n - 1, SIGNATURE, sn, keys, 2, why, sizeof why) == 0);
    }
    {
        char sig[sizeof SIGNATURE];
        memcpy(sig, SIGNATURE, sizeof SIGNATURE);
        sig[30] = sig[30] == 'A' ? 'B' : 'A'; /* one base64 digit of the signature */
        CHECK(updateSignatureCheck((const uint8_t*)MANIFEST, n, sig, sn, keys, 2, why, sizeof why) == 0);
        char two[2 * sizeof SIGNATURE + 64];
        snprintf(two, sizeof two, "ed25519 0123456789abcdef %.88s\n%s", sig + 25, SIGNATURE); /* a later key's line */
        CHECK(updateSignatureCheck((const uint8_t*)MANIFEST, n, two, strlen(two), keys, 2, why, sizeof why) == 1);
        snprintf(two, sizeof two, "minisign whatever\n%s", SIGNATURE); /* another scheme: passed over */
        CHECK(updateSignatureCheck((const uint8_t*)MANIFEST, n, two, strlen(two), keys, 2, why, sizeof why) == 1);
        CHECK(updateSignatureCheck((const uint8_t*)MANIFEST, n, "\n\n", 2, keys, 2, why, sizeof why) == 0);
        CHECK(strstr(why, "no signature") != NULL);
        CHECK(updateSignatureCheck((const uint8_t*)MANIFEST, n, "", 0, keys, 2, why, sizeof why) == 0);
    }
    {
        /* Signature lines that are not a 64-byte signature's 88 base64 digits, "==" last: passed over, so a sig
         * file of only such a line is signed by no key, though its id is the fixture key's. */
        const char* good = SIGNATURE + strlen("ed25519 d3e48762aa9fecf4 ");
        char b64[128];
        snprintf(b64, sizeof b64, "%.88s", good);
        CHECK(strlen(b64) == 88 && b64[85] == 'w'); /* the 86th digit: its low four bits are zero */
        snprintf(b64, sizeof b64, "%.86s", good); /* no "==" padding */
        CHECK(sigPassedOver(MANIFEST, b64, (const uint8_t(*)[32])keys, 2));
        snprintf(b64, sizeof b64, "%.86sAA", good); /* 88 digits, but no "==" */
        CHECK(sigPassedOver(MANIFEST, b64, (const uint8_t(*)[32])keys, 2));
        snprintf(b64, sizeof b64, "%.84s==", good); /* too short */
        CHECK(sigPassedOver(MANIFEST, b64, (const uint8_t(*)[32])keys, 2));
        snprintf(b64, sizeof b64, "%.86sAAAA==", good); /* too long */
        CHECK(sigPassedOver(MANIFEST, b64, (const uint8_t(*)[32])keys, 2));
        snprintf(b64, sizeof b64, "%.85sx==", good); /* the same 64 bytes, a trailing bit set */
        CHECK(sigPassedOver(MANIFEST, b64, (const uint8_t(*)[32])keys, 2));
        snprintf(b64, sizeof b64, "%.85s8==", good); /* 'w' and '8' differ only in the four trailing bits */
        CHECK(sigPassedOver(MANIFEST, b64, (const uint8_t(*)[32])keys, 2));
        snprintf(b64, sizeof b64, "%.88s", good); /* the line itself still verifies */
        char line[256];
        snprintf(line, sizeof line, "ed25519 d3e48762aa9fecf4 %s\n", b64);
        CHECK(updateSignatureCheck((const uint8_t*)MANIFEST, n, line, strlen(line), keys, 2, why, sizeof why) == 1);
    }

    /* The fixture's fields. */
    UpdateManifest m;
    CHECK(updateManifestParse(MANIFEST, n, &m, why, sizeof why) == 1);
    CHECK(m.format == 1 && strcmp(m.version, "2026.11.27") == 0 && m.updates == 0 && m.assets == 6);
    CHECK(m.date == 0 && m.min[0] == '\0'); /* made before dates: none, and no floor */
    CHECK(strcmp(m.page, "https://github.com/EtherAura/xenogears-pc/releases/tag/v2026.11.27") == 0);
    CHECK(strcmp(m.download, "https://github.com/EtherAura/xenogears-pc/releases/download/v2026.11.27/") == 0);
    const UpdateAsset* a = updateManifestAsset(&m, RELEASE_TARBALL, "linux-x86_64");
    CHECK(a != NULL && strcmp(a->name, "xenogears-pc-2026.11.27-linux-x86_64.tar.gz") == 0);
    CHECK(a != NULL && a->size == strlen("fixture: xenogears-pc-2026.11.27-linux-x86_64.tar.gz\n"));
    {
        uint8_t want[64];
        const char* body = "fixture: xenogears-pc-2026.11.27-linux-x86_64.tar.gz\n";
        crypto_sha512(want, (const uint8_t*)body, strlen(body));
        CHECK(a != NULL && memcmp(a->sha512, want, 64) == 0);
    }
    CHECK(updateManifestAsset(&m, RELEASE_DEB, "linux-x86_64") != NULL);
    CHECK(updateManifestAsset(&m, RELEASE_ZIP, "windows-x64") != NULL);
    CHECK(updateManifestAsset(&m, RELEASE_SETUP, "windows-x64") != NULL);
    CHECK(updateManifestAsset(&m, RELEASE_ANDROID, "android-arm64-v8a") != NULL);
    CHECK(updateManifestAsset(&m, RELEASE_ANDROID, "android-x86_64") != NULL);
    CHECK(updateManifestAsset(&m, RELEASE_ANDROID, "linux-x86_64") == NULL);
    CHECK(updateManifestAsset(&m, RELEASE_ARCH, "linux-x86_64") == NULL);

    /* Manifests: what is read, what is refused. */
    const char* base = "format=1\nversion=2026.12.300\nrelease=2026.12.03.0\npage=https://example.org/r\nupdates=on\n";
    CHECK(parses(base, NULL));
    CHECK(parses("format=1\nrelease=2026.12.03.0\nversion=2026.12.300\npage=https://example.org/r\nupdates=on\n",
                 NULL)); /* in either order */
    CHECK(parses("format=1\nversion=2026.12.03.0\npage=https://example.org/r\nupdates=on\n", NULL)); /* no legacy */
    CHECK(parses("format=1\nversion=2026.11.40\npage=https://example.org/r\nupdates=on\n", NULL));
    CHECK(parses("format=1\nversion=2026.12.300\npage=https://example.org/r\nupdates=on\n", "not a release's"));
    CHECK(parses("format=1\nversion=2026.12.301\nrelease=2026.12.03.0\npage=https://example.org/r\nupdates=on\n",
                 "not its legacy form"));
    CHECK(parses("format=1\nrelease=2026.12.03.0\npage=https://example.org/r\nupdates=on\n", "not its legacy form"));
    CHECK(parses("format=1\nversion=2026.11.40\nrelease=2026.11.40\npage=https://example.org/r\nupdates=on\n",
                 NULL)); /* a YYYY.MM.N is its own legacy form */
    CHECK(parses("format=1\nversion=2026.12.300\nrelease=2026.12.3.0\npage=https://example.org/r\nupdates=on\n",
                 "not a release's"));
    CHECK(parses("format=1\nversion=2026.12.300\nrelease=2026.12.03.0\nrelease=2026.12.03.0\n"
                 "page=https://example.org/r\nupdates=on\n", "given twice"));
    CHECK(parses("format=1\r\nversion=2026.12.03.0\r\npage=https://example.org/r\r\nupdates=off\r\n", NULL));
    CHECK(parses("# a comment\nformat=1\nchannel=beta\nversion=2026.12.03.0\npage=https://example.org/r\nupdates=on\n",
                 NULL)); /* a later format's key */
    CHECK(parses("format=2\nversion=2026.12.03.0\npage=https://example.org/r\nupdates=on\n", "format 2"));
    CHECK(parses("version=2026.12.03.0\npage=https://example.org/r\nupdates=on\n", "no format line"));
    CHECK(parses("format=1\nversion=v2026.12.03.0\npage=https://example.org/r\nupdates=on\n", "not a release's"));
    CHECK(parses("format=1\nversion=2026.12.03.0\nversion=2026.12.04.0\npage=https://example.org/r\nupdates=on\n",
                 "given twice"));
    CHECK(parses("format=1\nversion=2026.12.03.0\npage=http://example.org/r\nupdates=on\n", "https"));
    CHECK(parses("format=1\nversion=2026.12.03.0\npage=https://example.org/r x\nupdates=on\n", "https"));
    CHECK(parses("format=1\nversion=2026.12.03.0\npage=https://example.org/r\nupdates=yes\n", "not on or off"));
    CHECK(parses("format=1\nversion=2026.12.03.0\npage=https://example.org/r\n", "no updates line"));
    CHECK(parses("format=1\nversion=2026.12.03.0\npage=https://example.org/r\nupdates=on\njunk\n", "key=value"));
    CHECK(parses("format=1\nversion=2026.12.03.0\npage=https://example.org/r\nupdates=on\x01\n", "not a text file"));
    {
        /* date= (seconds since 1970) and min= (a release) */
        UpdateManifest d;
        const char* dated = "format=1\nversion=2026.12.300\nrelease=2026.12.03.0\ndate=1796083200\nmin=2026.11.40\n"
                            "page=https://example.org/r\nupdates=on\n";
        CHECK(updateManifestParse(dated, strlen(dated), &d, why, sizeof why) == 1);
        CHECK(d.date == 1796083200LL && strcmp(d.min, "2026.11.40") == 0 && strcmp(d.version, "2026.12.03.0") == 0);
        static const char* const BAD_DATES[] = {"0", "01796083200", "-1796083200", "1796083200.5", "17960832OO",
                                                "1796083200000", ""};
        char text[512];
        for (size_t i = 0; i < sizeof BAD_DATES / sizeof BAD_DATES[0]; i++) {
            snprintf(text, sizeof text, "%sdate=%s\n", base, BAD_DATES[i]);
            CHECK(parses(text, "not a time"));
        }
        snprintf(text, sizeof text, "%sdate=1796083200\ndate=1796083201\n", base);
        CHECK(parses(text, "given twice"));
        snprintf(text, sizeof text, "%sdate=999999999999\n", base); /* twelve digits: the most it takes */
        CHECK(parses(text, NULL));
        static const char* const BAD_MINS[] = {"2026.11.41", "v2026.12.01.0", "2026.12.1.0", "any", ""};
        for (size_t i = 0; i < sizeof BAD_MINS / sizeof BAD_MINS[0]; i++) {
            snprintf(text, sizeof text, "%smin=%s\n", base, BAD_MINS[i]);
            CHECK(parses(text, "not a release's"));
        }
        snprintf(text, sizeof text, "%smin=2026.11.27\nmin=2026.11.27\n", base);
        CHECK(parses(text, "given twice"));
    }
    {
        char text[2048];
        const char* sha = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"
                          "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
        snprintf(text, sizeof text, "%sasset=zip windows-x64 10 %s x.zip\n", base, sha);
        CHECK(parses(text, "no download line"));
        snprintf(text, sizeof text, "%sdownload=https://example.org/d/\nasset=zip windows-x64 10 %s x.zip\n", base, sha);
        CHECK(parses(text, NULL));
        snprintf(text, sizeof text, "%sdownload=https://example.org/d/\nasset=flatpak linux 10 %s x\n", base, sha);
        CHECK(parses(text, "unknown kind"));
        snprintf(text, sizeof text, "%sdownload=https://example.org/d/\nasset=zip windows-x64 010 %s x.zip\n", base, sha);
        CHECK(parses(text, "size"));
        snprintf(text, sizeof text, "%sdownload=https://example.org/d/\nasset=zip windows-x64 10 %.127s x.zip\n", base, sha);
        CHECK(parses(text, "SHA-512"));
        snprintf(text, sizeof text, "%sdownload=https://example.org/d/\nasset=zip windows-x64 10 %s ../x.zip\n", base, sha);
        CHECK(parses(text, "file name"));
        snprintf(text, sizeof text, "%sdownload=https://example.org/d/\nasset=zip windows-x64 10 %s x.zip y\n", base, sha);
        CHECK(parses(text, "more than five"));
        snprintf(text, sizeof text, "%sdownload=https://example.org/d/\nasset=zip windows-x64 10 %s a.zip\n"
                 "asset=zip windows-x64 11 %s b.zip\n", base, sha, sha);
        CHECK(parses(text, "two assets"));
        /* A platform that is not a name: a slash, a leading dot, an empty field can't be one (a space splits),
         * and 32 characters are more than its field holds. */
        static const char* const BAD_PLATFORMS[] = {"windows/x64", ".linux", "linux:x86_64", "linux\tx86_64",
                                                    "abcdefghijklmnopqrstuvwxyz012345"};
        for (size_t i = 0; i < sizeof BAD_PLATFORMS / sizeof BAD_PLATFORMS[0]; i++) {
            snprintf(text, sizeof text, "%sdownload=https://example.org/d/\nasset=zip %s 10 %s x.zip\n", base,
                     BAD_PLATFORMS[i], sha);
            CHECK(parses(text, "an asset's platform is not a name"));
        }
        snprintf(text, sizeof text, "%sdownload=https://example.org/d/\nasset=zip abcdefghijklmnopqrstuvwxyz01234 10 "
                 "%s x.zip\n", base, sha); /* 31: the most it holds */
        CHECK(parses(text, NULL));
    }
    {
        /* As many assets as a manifest holds, then one more. */
        static char text[UPDATE_ASSETS_MAX * 256 + 512];
        const char* sha = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"
                          "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
        size_t len = (size_t)snprintf(text, sizeof text, "%sdownload=https://example.org/d/\n", base);
        for (int i = 0; i < UPDATE_ASSETS_MAX; i++)
            len += (size_t)snprintf(text + len, sizeof text - len, "asset=zip p%d 10 %s a%d.zip\n", i, sha, i);
        CHECK(parses(text, NULL));
        snprintf(text + len, sizeof text - len, "asset=zip p%d 10 %s a%d.zip\n", UPDATE_ASSETS_MAX, sha,
                 UPDATE_ASSETS_MAX);
        CHECK(parses(text, "more assets than a manifest holds"));
    }
    {
        /* Text: at most UPDATE_MANIFEST_MAX bytes, no NUL, nothing at or over 0x80. */
        static char text[UPDATE_MANIFEST_MAX + 2];
        size_t len = strlen(base);
        memcpy(text, base, len);
        text[len] = '#';
        memset(text + len + 1, 'x', UPDATE_MANIFEST_MAX - len - 2);
        text[UPDATE_MANIFEST_MAX - 1] = '\n';
        CHECK(parsesBytes(text, UPDATE_MANIFEST_MAX, NULL)); /* a comment fills it: the most it takes */
        text[UPDATE_MANIFEST_MAX - 1] = 'x';
        text[UPDATE_MANIFEST_MAX] = '\n';
        CHECK(parsesBytes(text, UPDATE_MANIFEST_MAX + 1, "longer than a manifest"));
        char small[256];
        snprintf(small, sizeof small, "%s# a comment\n", base);
        size_t sl = strlen(small);
        small[sl - 5] = '\0'; /* a NUL in the comment */
        CHECK(parsesBytes(small, sl, "not a text file (byte 0)"));
        small[sl - 5] = (char)0x80;
        CHECK(parsesBytes(small, sl, "not a text file (byte out of range)"));
        small[sl - 5] = (char)0xff;
        CHECK(parsesBytes(small, sl, "not a text file (byte out of range)"));
        small[sl - 5] = 'e';
        CHECK(parsesBytes(small, sl, NULL));
    }

    /* A day release's manifest, as the updaters before the day form read it and as this build does. */
    {
        size_t dn = strlen(MANIFEST_DAY), dsn = strlen(SIGNATURE_DAY);
        CHECK(updateSignatureCheck((const uint8_t*)MANIFEST_DAY, dn, SIGNATURE_DAY, dsn, keys, 2, why, sizeof why) == 1);
        UpdateManifest old;
        CHECK(shippedManifestParse(MANIFEST_DAY, dn, &old, why, sizeof why) == 1);
        CHECK(strcmp(old.version, "2026.12.100") == 0 && old.updates == 0 && old.assets == 7);
        CHECK(strcmp(old.page, "https://github.com/EtherAura/xenogears-pc/releases/tag/v2026.12.01.0") == 0);
        for (int i = 0; i < 4; i++) CHECK(shippedVersionCompare(old.version, IN_ORDER[i]) > 0); /* newer to them */
        const UpdateAsset* oldTarball = updateManifestAsset(&old, RELEASE_TARBALL, "linux-x86_64");
        CHECK(oldTarball != NULL && strcmp(oldTarball->name, "xenogears-pc-2026.12.01.0-linux-x86_64.tar.gz") == 0);
        UpdateManifest now;
        CHECK(updateManifestParse(MANIFEST_DAY, dn, &now, why, sizeof why) == 1);
        CHECK(strcmp(now.version, "2026.12.01.0") == 0 && now.assets == 7);
        /* The Steam Deck's archive is a tarball for a platform of its own: listed for its copies, and no other
         * copy's, theirs or this build's, takes it for the Linux tarball. */
        const UpdateAsset* deck = updateManifestAsset(&now, RELEASE_TARBALL, "steamdeck-x86_64");
        CHECK(deck != NULL && strcmp(deck->name, "xenogears-pc-2026.12.01.0-steamdeck-x86_64.tar.gz") == 0);
        const UpdateAsset* tarball = updateManifestAsset(&now, RELEASE_TARBALL, "linux-x86_64");
        CHECK(tarball != NULL && strcmp(tarball->name, "xenogears-pc-2026.12.01.0-linux-x86_64.tar.gz") == 0);
        CHECK(updateManifestAsset(&m, RELEASE_TARBALL, "steamdeck-x86_64") == NULL); /* no such archive then */
        CHECK(now.date == DAY_MADE && strcmp(now.min, "2026.11.27") == 0); /* signed, with the rest */
        CHECK(old.date == 0 && old.min[0] == '\0');                        /* passed over before them */
        CHECK(memcmp(now.asset, old.asset, sizeof now.asset) == 0 && strcmp(now.page, old.page) == 0);
        CHECK(updateVersionCompare(now.version, "2026.11.40") > 0);
        /* What their install reads in the tarball and the zip: the manifest's version= and the kind. */
        char version[16];
        ReleaseKind kind;
        CHECK(shippedReleaseParse(DAY_TARBALL_RELEASE, version, sizeof version, &kind) == 1);
        CHECK(strcmp(version, old.version) == 0 && kind == RELEASE_TARBALL);
        CHECK(shippedReleaseParse(DAY_ZIP_RELEASE, version, sizeof version, &kind) == 1);
        CHECK(strcmp(version, old.version) == 0 && kind == RELEASE_ZIP);
        CHECK(releaseParse(DAY_TARBALL_RELEASE, version, sizeof version, &kind) == 1);
        CHECK(strcmp(version, now.version) == 0 && kind == RELEASE_TARBALL);
        CHECK(releaseParse(DAY_ZIP_RELEASE, version, sizeof version, &kind) == 1);
        CHECK(strcmp(version, now.version) == 0 && kind == RELEASE_ZIP);
        /* The version alone would cut them off: their reader refuses the whole manifest. */
        const char* alone = "format=1\nversion=2026.12.01.0\npage=https://example.org/r\nupdates=on\n";
        UpdateManifest m4;
        CHECK(!shippedManifestParse(alone, strlen(alone), &m4, why, sizeof why) && strstr(why, "not a release's"));
    }
    /* Every release in order, to this build and, in their legacy form, to the updaters before the day form. */
    {
        enum { N = sizeof IN_ORDER / sizeof IN_ORDER[0] };
        char legacy[N][16];
        for (int i = 0; i < N; i++) {
            CHECK(releaseVersionValid(IN_ORDER[i]) && releaseLegacyVersion(IN_ORDER[i], legacy[i], sizeof legacy[i]));
            CHECK(shippedVersionValid(legacy[i]));
        }
        for (int i = 0; i < N; i++)
            for (int j = 0; j < N; j++) {
                int want = i < j ? -1 : i > j;
                int got = updateVersionCompare(IN_ORDER[i], IN_ORDER[j]);
                int old = shippedVersionCompare(legacy[i], legacy[j]);
                CHECK((got > 0) - (got < 0) == want && (old > 0) - (old < 0) == want);
            }
    }

    /* Parsing keeps no strtok state: a caller's own strtok loop (the game thread's, while the update check
     * parses on its own) keeps its place across a manifest with asset lines. */
    {
        char local[] = "a,b";
        char* first = strtok(local, ",");
        CHECK(first != NULL && strcmp(first, "a") == 0);
        CHECK(parses(MANIFEST, NULL) == 1);
        char* second = strtok(NULL, ",");
        CHECK(second != NULL && strcmp(second, "b") == 0);
        CHECK(strtok(NULL, ",") == NULL);
    }

    /* Release versions in order; this build's platform. */
    CHECK(updateVersionCompare("2026.11.27", "2026.11.27") == 0);
    CHECK(updateVersionCompare("2026.11.9", "2026.11.10") < 0);
    CHECK(updateVersionCompare("2026.12.0", "2026.11.99") > 0);
    CHECK(updateVersionCompare("2027.01.0", "2026.12.5") > 0);
    CHECK(updateVersionCompare("2026.11.40", "2026.12.01.0") < 0); /* a day release is after every YYYY.MM.N */
    CHECK(updateVersionCompare("2026.12.01.0", "2026.12.01.1") < 0);
    CHECK(updateVersionCompare("2026.12.01.9", "2026.12.02.0") < 0);
    CHECK(updateVersionCompare("2026.12.31.99", "2027.01.01.0") < 0);
#if defined(__linux__) && defined(__x86_64__) && !defined(__ANDROID__)
    CHECK(strcmp(updatePlatform(), "linux-x86_64") == 0);
#elif defined(_WIN32)
    CHECK(strcmp(updatePlatform(), "windows-x64") == 0);
#elif defined(__FreeBSD__) && defined(__x86_64__)
    CHECK(strcmp(updatePlatform(), "freebsd-amd64") == 0);
#endif

    if (failures) {
        printf("updatemanifesttest: %d failure(s)\n", failures);
        return 1;
    }
    printf("updatemanifesttest: ok\n");
    return 0;
}
