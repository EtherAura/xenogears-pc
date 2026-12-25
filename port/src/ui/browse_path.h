// Where the menu's folder browser starts (sections.cpp's startDir): a whole path
// without "." and ".." parts, so that the folder above it is the one its text names.
#pragma once

#include <stddef.h>
#include <string>
#include <vector>

namespace menu {

#ifdef _WIN32
constexpr bool WINDOWS_PATHS = true;
#else
constexpr bool WINDOWS_PATHS = false;
#endif

// A backslash is a separator on Windows only; elsewhere a name can hold one.
inline bool pathSeparator(char c, bool windows) {
    return c == '/' || (windows && c == '\\');
}

// The length of a whole path's root ("/", on Windows also "C:\" and "\\server\share\"),
// which ".." never leaves; 0: not a whole path.
inline size_t pathRootLength(const std::string& path, bool windows) {
    if (windows && path.size() > 2 && path[1] == ':' && pathSeparator(path[2], windows)) return 3;
    if (path.empty() || !pathSeparator(path[0], windows)) return 0;
    if (!windows || path.size() < 2 || !pathSeparator(path[1], windows)) return 1;
    size_t at = 2;
    for (int name = 0; name < 2; name++) { // the server, the share
        while (at < path.size() && !pathSeparator(path[at], windows)) at++;
        while (at < path.size() && pathSeparator(path[at], windows)) at++;
    }
    return at;
}

// `path` with its "." and ".." parts taken out; one without such parts (or not whole) as it is.
// By the text alone: "link/.." is the folder that holds the link, not the one above its target.
inline std::string withoutDotParts(const std::string& path, bool windows = WINDOWS_PATHS) {
    const size_t root = pathRootLength(path, windows);
    if (root == 0) return path;
    std::string out = path.substr(0, root);
    std::vector<size_t> kept; // where each part kept starts in out
    bool dots = false;
    for (size_t at = root; at < path.size();) {
        size_t end = at;
        while (end < path.size() && !pathSeparator(path[end], windows)) end++;
        const std::string part = path.substr(at, end - at);
        if (part == "." || part == "..") {
            dots = true;
            if (part == ".." && !kept.empty()) {
                out.resize(kept.back());
                kept.pop_back();
            }
        } else if (!part.empty()) {
            kept.push_back(out.size());
            out += path.substr(at, end + 1 - at); // with the separator after it
        }
        at = end + 1;
    }
    if (!dots) return path;
    // A last "." or ".." leaves the separator that was before it.
    if (out.size() > root && !pathSeparator(path.back(), windows) && pathSeparator(out.back(), windows)) out.pop_back();
    return out;
}

} // namespace menu
