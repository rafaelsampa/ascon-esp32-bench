#if defined(ASCON_SEL) && ASCON_SEL == 3

#include "layout_pad.h"

#if ASCON_IRAM
#include "esp_attr.h"
#include "../ascon/esp32/core.h"
IRAM_ATTR void ascon_duplex(ascon_state_t* s, unsigned char* out,
                            const unsigned char* in, unsigned long len,
                            uint8_t mode);
IRAM_ATTR void ascon_core(ascon_state_t* s, unsigned char* out,
                          const unsigned char* in, unsigned long long tlen,
                          const unsigned char* ad, unsigned long long adlen,
                          const unsigned char* npub, const unsigned char* k,
                          uint8_t mode);
IRAM_ATTR void P(ascon_state_t* p, uint8_t round_const);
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

#include "../ascon/esp32/core.c"
#include "../ascon/esp32/encrypt.c"
#include "../ascon/esp32/decrypt.c"
#include "../ascon/esp32/permutations.c"
#include "../ascon/esp32/printstate.c"

#include "ascon_bench_hooks.h"

static void (*volatile bench_p_ptr)(ascon_state_t*, uint8_t) = P;

BENCH_HOOK_ATTR void ascon_bench_p12(void* s) { bench_p_ptr((ascon_state_t*)s, PA_START_ROUND); }
BENCH_HOOK_ATTR void ascon_bench_p8(void* s) { bench_p_ptr((ascon_state_t*)s, PB_START_ROUND); }
#endif
