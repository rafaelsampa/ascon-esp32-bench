#if defined(ASCON_SEL) && ASCON_SEL == 0

#include "layout_pad.h"

#if ASCON_IRAM
#include "esp_attr.h"
#include "../ascon/ref/ascon.h"
IRAM_ATTR static void P12(ascon_state_t* s);
IRAM_ATTR static void P8(ascon_state_t* s);
IRAM_ATTR static void P6(ascon_state_t* s);
IRAM_ATTR int crypto_aead_encrypt(unsigned char* c, unsigned long long* clen,
                                  const unsigned char* m, unsigned long long mlen,
                                  const unsigned char* ad, unsigned long long adlen,
                                  const unsigned char* nsec, const unsigned char* npub,
                                  const unsigned char* k);
IRAM_ATTR int crypto_aead_decrypt(unsigned char* m, unsigned long long* mlen,
                                  unsigned char* nsec, const unsigned char* c,
                                  unsigned long long clen, const unsigned char* ad,
                                  unsigned long long adlen, const unsigned char* npub,
                                  const unsigned char* k);
#endif

#include "../ascon/ref/aead.c"
#include "../ascon/ref/printstate.c"

#include "ascon_bench_hooks.h"

static void (*volatile bench_p12_ptr)(ascon_state_t*) = P12;
static void (*volatile bench_p8_ptr)(ascon_state_t*) = P8;

BENCH_HOOK_ATTR void ascon_bench_p12(void* s) { bench_p12_ptr((ascon_state_t*)s); }
BENCH_HOOK_ATTR void ascon_bench_p8(void* s) { bench_p8_ptr((ascon_state_t*)s); }
#endif
