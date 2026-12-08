#ifndef ASCON_BENCH_HOOKS_H
#define ASCON_BENCH_HOOKS_H

#include "esp_attr.h"

#define BENCH_HOOK_ATTR IRAM_ATTR __attribute__((noinline))

void ascon_bench_p12(void *s);
void ascon_bench_p8(void *s);

#endif
