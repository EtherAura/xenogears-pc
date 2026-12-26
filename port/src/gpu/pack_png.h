#ifndef XG_PACK_PNG_H
#define XG_PACK_PNG_H
#include <SDL3/SDL.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

/* 1 for a regular file (even if its contents are invalid), 0 for a miss,
 * -1 for a non-file at the original path, logged as invalid by the readers. */
static inline int packPngExtensions(char* path, int n, SDL_PathInfo* info) {
    int exists=SDL_GetPathInfo(path,info);
    if (exists && info->type==SDL_PATHTYPE_FILE) return 1;
    memcpy(path+n-3,"PNG",3);
    if (SDL_GetPathInfo(path,info) && info->type==SDL_PATHTYPE_FILE) return 1;
    memcpy(path+n-3,"png",3);
    return exists?-1:0;
}

/* Try both extensions before uppercasing just the hex key. An authored
 * basename has no key. Leave the usual lowercase name on a miss. */
static inline int packPngFile(char* path, size_t size, const char* base, const char* sub,
                              const char* key, const char* tag, SDL_PathInfo* info) {
    int n=snprintf(path,size,"%s%s%s%s.png",base,sub,key,tag);
    if (n<0 || (size_t)n>=size) { if (size) path[0]=0; return 0; }
    int found=packPngExtensions(path,n,info);
    if (found>0 || !*key) return found;
    char* hex=path+strlen(base)+strlen(sub);
    size_t len=strlen(key);
    for (size_t i=0;i<len;++i) hex[i]=(char)SDL_toupper(key[i]);
    if (!memcmp(hex,key,len)) return found;
    if (packPngExtensions(path,n,info)>0) return 1;
    memcpy(hex,key,len);
    return found;
}

static inline int packPngPair(char* path, size_t size, const char* dir, uint64_t texel,
                              uint64_t palette, const char* tag, SDL_PathInfo* info) {
    char key[34];
    snprintf(key,sizeof(key),"%016" PRIx64 "-%016" PRIx64,texel,palette);
    return packPngFile(path,size,dir,"/",key,tag,info);
}

/* The bounded decoder with the file information from the lookup. */
SDL_Surface* texturePackDecodePng(const char* path, const SDL_PathInfo* info, int w, int h, int* scale);
#endif
