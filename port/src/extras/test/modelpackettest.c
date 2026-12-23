#include "../model_packet.h"

static int checks;
#include "test/check.h"

int main(void) {
    u32 prim[PRIM_OFS(4) / 4 + 12] = {0};
    u32* packet = prim + PRIM_OFS(4) / 4;
    ModelPacket p;
    for (unsigned code = 0; code < 256; ++code) {
        /* Distinct channels identify the source word, even at a flat quad's last UV. */
        for (unsigned i = 0; i < 12; ++i) packet[i] = 0xab302010 + i * 0x01010101;
        packet[0] = (code << 24) | 0x302010;
        if (code < 0x20 || code >= 0x40) {
            CHECK(!modelReadPacket((u8*)prim, &p) && p.n == 0);
            continue;
        }
        CHECK(modelReadPacket((u8*)prim, &p));
        CHECK(p.code == code && p.raw == !!(code & 1) && p.semi == !!(code & 2));
        CHECK(p.textured == !!(code & 4) && p.quad == !!(code & 8) && p.gouraud == !!(code & 16));
        CHECK(p.n == (p.quad ? 4 : 3));
        int stride = 1 + p.textured + p.gouraud;
        CHECK(p.clut == (p.textured ? 0xad32 : 0));
        CHECK(p.tpage == (p.textured ? (int)(packet[2 + stride] >> 16) : 0));
        for (int i = 0; i < p.n; ++i) {
            int rgb = p.gouraud ? i * stride : 0;
            CHECK(p.r[i] == 16 + rgb && p.g[i] == 32 + rgb && p.b[i] == 48 + rgb);
            CHECK(p.u[i] == (p.textured ? 18 + i * stride : 0));
            CHECK(p.v[i] == (p.textured ? 34 + i * stride : 0));
        }
    }
    /* The instance data's colours: result and cursor, primitive after primitive. */
    uint8_t a[64] = {0};
    const uint8_t* at = a;
    CHECK(modelInstanceColour(0, &at) == a && at == a + 12);
    CHECK(modelInstanceColour(9, &at) == NULL && at == a + 20);
    CHECK(modelInstanceColour(2, &at) == a + 20 && at == a + 24);
    CHECK(modelInstanceColour(8, &at) == a + 24 && at == a + 36);
    CHECK(modelInstanceColour(4, &at) == NULL && at == a + 36);
    CHECK(modelInstanceColour(1, &at) == NULL && at == a + 44);
    at = a;
    CHECK(modelInstanceColour(16, &at) == NULL && at == a);
    at = NULL;
    CHECK(modelInstanceColour(0, &at) == NULL && at == NULL);
    /* The exports' linear colours, against values worked out from the standard. */
    CHECK(modelLinearColour(0.0f) == 0.0f);
    CHECK(modelLinearColour(1.0f) == 1.0f);
    CHECK(fabsf(modelLinearColour(10 / 255.0f) - 0.0030353f) <= 1e-6f);
    CHECK(fabsf(modelLinearColour(0.04045f) - 0.0031308f) <= 1e-6f);
    CHECK(fabsf(modelLinearColour(64 / 255.0f) - 0.0512695f) <= 1e-6f);
    CHECK(fabsf(modelLinearColour(0.5f) - 0.2140411f) <= 1e-6f);
    CHECK(fabsf(modelLinearColour(128 / 255.0f) - 0.2158605f) <= 1e-6f);
    CHECK(fabsf(modelLinearColour(188 / 255.0f) - 0.5028865f) <= 1e-6f);
    int rising = 1;
    for (int i = 1; i < 256; ++i) {
        if (!(modelLinearColour(i / 255.0f) > modelLinearColour((i - 1) / 255.0f))) rising = 0;
    }
    CHECK(rising);
    printf("Model packets: %d checks passed\n", checks);
    return 0;
}
