#ifndef XG_PACK_TEXT_H
#define XG_PACK_TEXT_H
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>
#include <string.h>

/* Directory order is unspecified. Let the pack tests supply both orders to
 * the same callbacks, file checks and final sort as a normal reload. */
typedef bool (SDLCALL *PackEnumerate)(const char*, SDL_EnumerateDirectoryCallback, void*);
void portraitPackReloadWith(PackEnumerate enumerate);

/* The caller owns the sorted names and releases each with SDL_free. */
typedef struct { char* names[15]; int count; } PackLanguages;
PackLanguages packLanguages(const char* dir, PackEnumerate enumerate);

/* A single set folder. Settings trim spaces at both ends of a saved ID.
 * Only portrait IDs have historically allowed dots. */
static inline int packSetName(const char* name, int allowDots) {
    if (!*name || *name==' ' || name[strlen(name)-1]==' ' || !strcmp(name,".") || !strcmp(name,"..")) return 0;
    while (*name) {
        const char* start=name;
        Uint32 c=SDL_StepUTF8(&name,NULL);
        if (c<0x80) {
            if (!SDL_isalnum(c) && !strchr(" -_[]()",c) && !(allowDots && c=='.')) return 0;
        } else {
            /* Reject C1 controls and out-of-range values. SDL advances one byte on
             * an error, three for a correctly encoded replacement character. */
            if (c<0xA0 || c>0x10FFFF || (c==SDL_INVALID_UNICODE_CODEPOINT && name==start+1)) return 0;
        }
    }
    return 1;
}

/* Only the start of a file can carry a UTF-8 byte order mark. */
static inline char* packTextStart(char* data, size_t bytes) {
    return bytes>=3 && !memcmp(data,"\xEF\xBB\xBF",3) ? data+3 : data;
}

/* Split a pack's bounded metadata in place. */
static inline char* packTextLine(char** cursor) {
    char* line=*cursor;
    if (!line || !*line) return NULL;
    char* end=strpbrk(line,"\r\n");
    if (end) {
        int pair=end[0]=='\r' && end[1]=='\n';
        *end=0; end+=pair?2:1;
    }
    *cursor=end;
    return line;
}
#endif
