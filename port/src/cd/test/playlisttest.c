#include "../setup.h"
#include <string.h>

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    return cdVerifyCommand(argc - 2, argv + 2, strcmp(argv[1], "any") == 0 ? NULL : argv[1]);
}
