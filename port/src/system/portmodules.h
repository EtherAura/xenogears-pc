#ifndef PORT_SYSTEM_PORTMODULES_H
#define PORT_SYSTEM_PORTMODULES_H

/*
 * The module table: each game module's data and BSS as the per-module link
 * left them (sections xgdata_<module> / xgbss_<module>, whose bounds the
 * linker provides). tools/pc_link.py generates the table itself (gen/modules.c),
 * which includes this header and fills the struct by its field names, so the
 * generator and the files that read the table (savestate.c, stateportable.c,
 * memory.c, extras/sandbox.c) share this one definition: a field renamed here
 * and not in the generator stops the build instead of shifting the fields.
 *
 * pc_link writes gen/modules.c after the platform layer is compiled (it reads
 * the platform's objects), so the header the platform includes is this one,
 * not a generated one.
 */

typedef struct {
    const char* name;
    char* dataStart;
    char* dataEnd;
    char* bssStart;
    char* bssEnd;
    /* PS1 addresses (config/<version>/<module>.yaml): the image's first byte, its first variable (code and
     * constants come before; 0: the module has none in its image) and the image's end. main's end is where the
     * overlays load; an overlay's variables may go on past its image. */
    unsigned int retailStart;
    unsigned int retailData;
    unsigned int retailEnd;
} PortModule;

extern PortModule portModules[];
extern const int portModuleCount;

/* Read-only pristine data copy for module `index`, made by portModulesInit()
 * (NULL if portModulesInit has not run or the module has no data section). */
const unsigned char* portModulePristine(int index);

#endif /* PORT_SYSTEM_PORTMODULES_H */
