#if defined(ASCON_SEL) && ASCON_SEL == 1

#include "layout_pad.h"

#if ASCON_IRAM
#include <stdint.h>
#include "esp_attr.h"
IRAM_ATTR int ascon_aead_encrypt(uint8_t* t, uint8_t* c, const uint8_t* m,
                                 uint64_t mlen, const uint8_t* ad, uint64_t adlen,
                                 const uint8_t* npub, const uint8_t* k);
IRAM_ATTR int ascon_aead_decrypt(uint8_t* m, const uint8_t* t, const uint8_t* c,
                                 uint64_t clen, const uint8_t* ad, uint64_t adlen,
                                 const uint8_t* npub, const uint8_t* k);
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

#include "../ascon/opt32/aead.c"
#include "../ascon/opt32/permutations.c"
#include "../ascon/opt32/printstate.c"

#include "ascon_bench_hooks.h"

BENCH_HOOK_ATTR void ascon_bench_p12(void* s) { P12ROUNDS((ascon_state_t*)s); }
BENCH_HOOK_ATTR void ascon_bench_p8(void* s) { P8ROUNDS((ascon_state_t*)s); }
#endif
