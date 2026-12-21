// The checksums as the computer finds them. SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdio.h>
#include <stdlib.h>
#include "check.h"
int main(int argc, char **argv) {
    // "small": the chips with little RAM send test_small in place of test_memory.
    const int small = argc > 1 && argv[1][0] == 's';
    printf("8 %08lx\r\n16 %08lx\r\n32 %08lx\r\n", (unsigned long)test8(1), (unsigned long)test16(2),
           (unsigned long)test32(3));
    if (small)
        printf("small %08lx\r\n", (unsigned long)test_small(4));
    else
        printf("mem %08lx\r\n", (unsigned long)test_memory(4));
    return 0;
}
