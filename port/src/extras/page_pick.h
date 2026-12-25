#ifndef PORT_EXTRAS_PAGE_PICK_H
#define PORT_EXTRAS_PAGE_PICK_H

/*
 * The model viewer's choice of a texture page (models.cpp).
 */

#include <algorithm>
#include <vector>

namespace extras {

/* Makes page the wanted one of pages, held to the last, or 0 when there is
 * none. Empty pages are listed first: list(out, max) writes up to max of them
 * and returns their count. A bookmark names its page before anything is drawn. */
template <class Page, class List> void pickPage(std::vector<Page>& pages, int& page, int wanted, List list) {
    if (pages.empty()) {
        pages.resize(64);
        pages.resize((size_t)list(pages.data(), 64));
    }
    page = std::max(0, std::min(wanted, (int)pages.size() - 1));
}

} // namespace extras

#endif
