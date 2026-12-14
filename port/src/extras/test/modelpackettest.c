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
    printf("Model packets: %d checks passed\n", checks);
    return 0;
}
