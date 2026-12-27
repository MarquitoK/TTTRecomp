/* psp-gcc -O2 -G0 -I../../.. -c main.c -o main.o */
#include "tttcode.h"

void frame(void) {
    u32 f = code_fighter(0);
    if (f) U32(f + F_KI) = U32(f + F_KI_MAX);
}
