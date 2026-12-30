// Static destinations under the Visual library. The shell can list these
// without opening a viewer or reading either disc. Names are translated
// when displayed, as in the library itself.
#ifndef PORT_EXTRAS_SEARCH_PAGES_H
#define PORT_EXTRAS_SEARCH_PAGES_H

#include "navigation.h"

namespace extras {
struct SearchLink {
    std::string id;
    const char* group;
    const char* name;
    const char* blurb;
    const char* keywords;
    ViewerTarget target;
};
void visualSearchLinks(std::vector<SearchLink>& links);
void gallerySearchLinks(std::vector<SearchLink>& links);
} // namespace extras

#endif
