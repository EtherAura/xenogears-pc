/* Names for the executable's code addresses (symbols.h). */

#define _GNU_SOURCE 1 /* O_CLOEXEC */
#include "symbols.h"

#if defined(__linux__) && defined(__LP64__)

#include <elf.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static struct {
    int tried;
    const unsigned char* file; /* /proc/self/exe, mapped for the rest of the run */
    size_t size;
    const Elf64_Sym* syms;
    size_t count;
    const char* names;
    size_t namesSize;
    uintptr_t bias;
} exe;

/* n bytes at offset `at` of the file, or NULL. */
static const void* part(uint64_t at, uint64_t n) {
    return at <= exe.size && n <= exe.size - at ? exe.file + at : NULL;
}

/* The program headers in memory are at the bias plus their address in the file. */
static void findBias(const Elf64_Ehdr* eh) {
    uintptr_t headers = (uintptr_t)getauxval(AT_PHDR);
    const Elf64_Phdr* ph = part(eh->e_phoff, (uint64_t)eh->e_phnum * sizeof *ph);
    if (headers == 0 || ph == NULL) return;
    for (unsigned i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type == PT_LOAD && eh->e_phoff >= ph[i].p_offset && eh->e_phoff < ph[i].p_offset + ph[i].p_filesz) {
            exe.bias = headers - (uintptr_t)(ph[i].p_vaddr + (eh->e_phoff - ph[i].p_offset));
            return;
        }
    }
}

static const Elf64_Ehdr* load(void) {
    if (!exe.tried) {
        exe.tried = 1;
        int fd = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
        if (fd < 0) return NULL;
        struct stat st;
        void* p = MAP_FAILED;
        if (fstat(fd, &st) == 0 && st.st_size > (off_t)sizeof(Elf64_Ehdr)) {
            p = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        }
        close(fd);
        if (p == MAP_FAILED) return NULL;
        const Elf64_Ehdr* eh = p;
        if (memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0 || eh->e_ident[EI_CLASS] != ELFCLASS64 ||
            eh->e_shentsize != sizeof(Elf64_Shdr)) {
            munmap(p, (size_t)st.st_size);
            return NULL;
        }
        exe.file = p;
        exe.size = (size_t)st.st_size;
        findBias(eh);
        const Elf64_Shdr* sh = part(eh->e_shoff, (uint64_t)eh->e_shnum * sizeof *sh);
        /* .symtab, else what a stripped file keeps */
        for (int pass = 0; sh != NULL && pass < 2 && exe.syms == NULL; pass++) {
            for (unsigned i = 0; i < eh->e_shnum; i++) {
                if (sh[i].sh_type != (pass == 0 ? SHT_SYMTAB : SHT_DYNSYM) || sh[i].sh_link >= eh->e_shnum) continue;
                const Elf64_Shdr* st = &sh[sh[i].sh_link];
                const Elf64_Sym* syms = part(sh[i].sh_offset, sh[i].sh_size);
                const char* names = part(st->sh_offset, st->sh_size);
                if (syms == NULL || names == NULL || st->sh_size == 0 || names[st->sh_size - 1] != '\0') continue;
                exe.syms = syms;
                exe.count = sh[i].sh_size / sizeof *syms;
                exe.names = names;
                exe.namesSize = st->sh_size;
                break;
            }
        }
    }
    return (const Elf64_Ehdr*)exe.file;
}

int symbolName(const void* p, char* out, size_t size) {
    if (size > 0) out[0] = '\0';
    if (load() == NULL || (uintptr_t)p < exe.bias) return 0;
    uint64_t a = (uintptr_t)p - exe.bias;
    const Elf64_Sym* best = NULL;
    for (size_t i = 0; i < exe.count; i++) {
        const Elf64_Sym* s = &exe.syms[i];
        if (ELF64_ST_TYPE(s->st_info) != STT_FUNC || s->st_value == 0 || s->st_name >= exe.namesSize) continue;
        if (s->st_value <= a && (best == NULL || s->st_value > best->st_value) &&
            (s->st_size == 0 || a < s->st_value + s->st_size)) {
            best = s;
        }
    }
    if (best == NULL || (best->st_size == 0 && a - best->st_value >= 0x10000)) return 0;
    /* (snprintf is no signal handler's) */
    char digits[17];
    int n = 0;
    for (uint64_t off = a - best->st_value; off != 0 || n == 0; off >>= 4) digits[n++] = "0123456789abcdef"[off & 15];
    size_t k = 0;
    for (const char* c = exe.names + best->st_name; *c != '\0' && k + 1 < size; c++) out[k++] = *c;
    for (const char* c = "+0x"; *c != '\0' && k + 1 < size; c++) out[k++] = *c;
    while (n > 0 && k + 1 < size) out[k++] = digits[--n];
    if (size > 0) out[k] = '\0';
    return 1;
}

#else

int symbolName(const void* p, char* out, size_t size) {
    (void)p;
    if (size > 0) out[0] = '\0';
    return 0;
}

#endif
