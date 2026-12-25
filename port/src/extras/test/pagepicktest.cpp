/* The model viewer's choice of a texture page (page_pick.h), on made-up lists:
 * the wanted page also when the pages are not listed yet, and one listing for
 * as long as they are kept. */
#include "page_pick.h"

#include <cstdio>
#include <vector>

static int checks, failures;
#include "test/check.h"

static const struct {
    int listed; /* what the list returns */
    bool empty; /* no pages before the pick; else those of the pick before */
    int wanted;
    int page, pages, calls; /* after it; calls: the pick's own */
} picks[] = {
    {6, true, 4, 4, 6, 1},
    {6, true, 5, 5, 6, 1},
    {6, true, 6, 5, 6, 1},
    {6, true, 63, 5, 6, 1},
    {6, true, -1, 0, 6, 1},
    {6, true, 0, 0, 6, 1},
    /* The 6 kept. */
    {6, false, 2, 2, 6, 0},
    {6, false, 9, 5, 6, 0},
    /* None: the next pick lists again. */
    {0, true, 3, 0, 0, 1},
    {0, false, 3, 0, 0, 1},
    {64, true, 63, 63, 64, 1},
};

int main() {
    std::vector<int> pages;
    int page = 0, listed = 0, calls = 0, room = 0;
    auto list = [&](int* out, int max) {
        calls++;
        room = max;
        for (int i = 0; i < listed; i++) out[i] = 100 + i;
        return listed;
    };
    for (int i = 0; i < (int)(sizeof(picks) / sizeof(picks[0])); i++) {
        const auto& p = picks[i];
        if (p.empty) pages.clear();
        page = -7;
        listed = p.listed;
        calls = 0;
        extras::pickPage(pages, page, p.wanted, list);
        EXPECTF(page == p.page && (int)pages.size() == p.pages && calls == p.calls,
                "pick %d, wanted %d of %d: expected page %d, %d pages, %d calls; came page %d, %d pages, %d calls", i,
                p.wanted, p.listed, p.page, p.pages, p.calls, page, (int)pages.size(), calls);
        EXPECTF(room == 64, "pick %d: expected room for 64 pages, came %d", i, room);
        for (int k = 0; k < (int)pages.size(); k++) {
            EXPECTF(pages[(size_t)k] == 100 + k, "pick %d, page %d: expected %d, came %d", i, k, 100 + k,
                    pages[(size_t)k]);
        }
    }
    /* The page as it is, wanted again (the Textures tab). */
    pages.clear();
    page = 4;
    listed = 6;
    extras::pickPage(pages, page, page, list);
    EXPECTF(page == 4, "the page itself wanted: expected page 4, came %d", page);
    if (failures) {
        fprintf(stderr, "page pick: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("page pick: %d checks passed\n", checks);
    return 0;
}
