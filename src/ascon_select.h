#ifndef ASCON_SELECT_H
#define ASCON_SELECT_H

#if !defined(ASCON_SEL)
#error "Defina ASCON_SEL (0=ref, 1=opt32, 2=opt64, 3=esp32) em build_flags"
#endif

#if ASCON_SEL == 0
#include "../ascon/ref/api.h"
#define ASCON_IMPL_NAME "ref"
#elif ASCON_SEL == 1
#include "../ascon/opt32/api.h"
#define ASCON_IMPL_NAME "opt32"
#elif ASCON_SEL == 2
#include "../ascon/opt64/api.h"
#define ASCON_IMPL_NAME "opt64"
#elif ASCON_SEL == 3
#include "../ascon/esp32/api.h"
#define ASCON_IMPL_NAME "esp32"
#else
#error "ASCON_SEL invalido"
#endif

#endif
