#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_chip_info.h"
#include "esp_cpu.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"

#include "ascon_bench_hooks.h"
#include "ascon_kat.h"
#include "ascon_select.h"
#include "crypto_aead.h"

#ifndef ASCON_IRAM
#define ASCON_IRAM 0
#endif

#ifndef BENCH_REPS
#define BENCH_REPS 1000
#endif

#ifndef BENCH_WARMUP
#define BENCH_WARMUP 10
#endif

#ifndef BENCH_ADLEN
#define BENCH_ADLEN 16
#endif

#ifndef BENCH_CORE
#define BENCH_CORE 1
#endif

#ifndef BENCH_DUMP
#define BENCH_DUMP 0
#endif

#ifndef TRIGGER_GPIO
#define TRIGGER_GPIO 4
#endif

#ifndef CARGA_LOOP
#define CARGA_LOOP 0
#endif

#ifndef CARGA_MSG_BYTES
#define CARGA_MSG_BYTES 1024
#endif

#ifndef CARGA_ATIVO_MS
#define CARGA_ATIVO_MS 2000
#endif

#ifndef CARGA_OCIOSO_MS
#define CARGA_OCIOSO_MS 2000
#endif

#ifndef OSC_LOOP
#define OSC_LOOP 0
#endif

#ifndef OSC_MSG_BYTES
#define OSC_MSG_BYTES 16
#endif

#ifndef OSC_GAP_US
#define OSC_GAP_US 100
#endif

#ifndef BENCH_FRIO
#define BENCH_FRIO 1
#endif

#ifndef FRIO_REPS
#define FRIO_REPS 200
#endif

#ifndef LAYOUT_PAD
#define LAYOUT_PAD 0
#endif

#ifndef BENCH_FASES
#define BENCH_FASES 1
#endif

#ifndef FASES_REPS
#define FASES_REPS 200
#endif

#ifndef BENCH_VAZ
#define BENCH_VAZ 1
#endif

#ifndef VAZ_N
#define VAZ_N 100000
#endif

#ifndef VAZ_LIMIAR
#define VAZ_LIMIAR 4.5
#endif

#define VAZ_MSG 16
#define VAZ_AD 16
#define AD_MAX 64

#define EVICT_BYTES (64 * 1024)
#define CACHE_LINE 32
#define MAXMSG 1024
#define BUFPAD 32
#define STACK_PROBE_BYTES 4096

typedef enum { OP_ENC, OP_DEC, OP_NADA, OP_P12, OP_P8 } op_t;

typedef struct {
  uint32_t min;
  uint32_t median;
  uint32_t max;
  double mean;
  double std;
  double ci95;
} stats_t;

typedef struct {
  int do_work;
  TaskHandle_t parent;
  UBaseType_t hwm;
} stack_probe_t;

static const size_t SIZES[] = {0, 16, 64, 128, 256, 512, 1024};
static const int NSIZES = (int)(sizeof(SIZES) / sizeof(SIZES[0]));

static uint8_t g_key[CRYPTO_KEYBYTES];
static uint8_t g_npub[CRYPTO_NPUBBYTES];
static uint8_t g_msg[MAXMSG + BUFPAD];
static uint8_t g_ad[AD_MAX + BUFPAD];
static uint8_t g_ct[MAXMSG + CRYPTO_ABYTES + BUFPAD];
static uint8_t g_dec[MAXMSG + BUFPAD];
static uint32_t g_samples[BENCH_REPS];
static uint64_t g_perm[5];
static uint32_t g_overhead;
static uint32_t g_miss_cycles;

static const uint8_t EVICT[EVICT_BYTES] = {1};
static volatile uint32_t g_sink;

static const size_t FRIO_SIZES[] = {0, 16, 64, 256, 1024};
static const int NFRIO = (int)(sizeof(FRIO_SIZES) / sizeof(FRIO_SIZES[0]));

#if LAYOUT_PAD > 0
extern char ascon_layout_pad[];
static const char *volatile g_keep_pad = ascon_layout_pad;
#endif

static portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;

static inline void trigger_high(void) {
  REG_WRITE(GPIO_OUT_W1TS_REG, 1u << TRIGGER_GPIO);
}

static inline void trigger_low(void) {
  REG_WRITE(GPIO_OUT_W1TC_REG, 1u << TRIGGER_GPIO);
}

static void trigger_init(void) {
  gpio_config_t cfg = {
      .pin_bit_mask = 1ULL << TRIGGER_GPIO,
      .mode = GPIO_MODE_OUTPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  gpio_config(&cfg);
  trigger_low();
}

static const char *code_mem_name(void) {
  if (ASCON_IRAM) {
    return "iram";
  }
  return "flash";
}

static void fill_lcg(uint8_t *p, size_t n, uint32_t seed) {
  uint32_t s = seed;
  for (size_t i = 0; i < n; i++) {
    s = s * 1664525u + 1013904223u;
    p[i] = (uint8_t)(s >> 24);
  }
}

static void fill_seq(uint8_t *p, size_t n, uint8_t start) {
  for (size_t i = 0; i < n; i++) {
    p[i] = (uint8_t)(start + i);
  }
}

static int self_test(void) {
  uint8_t pt[KAT_MAX_LEN];
  uint8_t ad[KAT_MAX_LEN];
  uint8_t ct[KAT_MAX_LEN + CRYPTO_ABYTES];
  uint8_t dec[KAT_MAX_LEN];
  int enc_fail = 0;
  int dec_fail = 0;
  int tamper_fail = 0;
  size_t offset = 0;

  fill_seq(pt, sizeof pt, 0x20);
  fill_seq(ad, sizeof ad, 0x30);

  for (int ptlen = 0; ptlen <= KAT_MAX_LEN; ptlen++) {
    for (int adlen = 0; adlen <= KAT_MAX_LEN; adlen++) {
      const uint8_t *expected = &KAT_CT[offset];
      size_t ctlen = (size_t)ptlen + CRYPTO_ABYTES;
      unsigned long long clen = 0;
      unsigned long long mlen = 0;

      crypto_aead_encrypt(ct, &clen, pt, ptlen, ad, adlen, NULL, KAT_NONCE,
                          KAT_KEY);
      if (clen != ctlen || memcmp(ct, expected, ctlen) != 0) {
        enc_fail++;
        printf("  KAT FALHA enc pt=%d ad=%d\n", ptlen, adlen);
      }

      int r = crypto_aead_decrypt(dec, &mlen, NULL, expected, ctlen, ad, adlen,
                                  KAT_NONCE, KAT_KEY);
      if (r != 0 || mlen != (unsigned long long)ptlen ||
          memcmp(dec, pt, ptlen) != 0) {
        dec_fail++;
        printf("  KAT FALHA dec pt=%d ad=%d\n", ptlen, adlen);
      }

      memcpy(ct, expected, ctlen);
      ct[ctlen - 1] ^= 0x01;
      r = crypto_aead_decrypt(dec, &mlen, NULL, ct, ctlen, ad, adlen,
                              KAT_NONCE, KAT_KEY);
      if (r == 0) {
        tamper_fail++;
        printf("  KAT FALHA tamper pt=%d ad=%d\n", ptlen, adlen);
      }

      offset += ctlen;
    }
  }

  printf("  enc: %d/%d OK | dec: %d/%d OK | tag adulterada rejeitada: %d/%d\n",
         KAT_COUNT - enc_fail, KAT_COUNT, KAT_COUNT - dec_fail, KAT_COUNT,
         KAT_COUNT - tamper_fail, KAT_COUNT);
  return enc_fail + dec_fail + tamper_fail;
}

static double calibrate_mhz(void) {
  volatile uint32_t x = 0;
  int64_t us0 = esp_timer_get_time();
  uint32_t cy0 = esp_cpu_get_cycle_count();
  for (uint32_t i = 0; i < 5000000u; i++) {
    x += i;
  }
  uint32_t cy1 = esp_cpu_get_cycle_count();
  int64_t us1 = esp_timer_get_time();
  (void)x;
  return (double)(cy1 - cy0) / (double)(us1 - us0);
}

static uint32_t measure_overhead(void) {
  uint32_t mn = 0xFFFFFFFFu;
  for (int r = 0; r < 1000; r++) {
    taskENTER_CRITICAL(&g_mux);
    uint32_t c0 = esp_cpu_get_cycle_count();
    uint32_t c1 = esp_cpu_get_cycle_count();
    taskEXIT_CRITICAL(&g_mux);
    if (c1 - c0 < mn) {
      mn = c1 - c0;
    }
  }
  return mn;
}

__attribute__((noinline)) static void op_nada(void) {
  __asm__ volatile("" ::: "memory");
}

static void run_op(op_t op, size_t mlen, size_t adlen) {
  unsigned long long outlen = 0;
  if (op == OP_NADA) {
    op_nada();
  } else if (op == OP_P12) {
    ascon_bench_p12(g_perm);
  } else if (op == OP_P8) {
    ascon_bench_p8(g_perm);
  } else if (op == OP_ENC) {
    crypto_aead_encrypt(g_ct, &outlen, g_msg, mlen, g_ad, adlen, NULL, g_npub,
                        g_key);
  } else {
    crypto_aead_decrypt(g_dec, &outlen, NULL, g_ct, mlen + CRYPTO_ABYTES, g_ad,
                        adlen, g_npub, g_key);
  }
}

static int cmp_u32(const void *a, const void *b) {
  uint32_t x = *(const uint32_t *)a;
  uint32_t y = *(const uint32_t *)b;
  if (x < y) {
    return -1;
  }
  if (x > y) {
    return 1;
  }
  return 0;
}

static stats_t compute_stats(uint32_t *s, int n) {
  stats_t st;
  double sum = 0.0;
  for (int i = 0; i < n; i++) {
    sum += s[i];
  }
  st.mean = sum / n;

  double sq = 0.0;
  for (int i = 0; i < n; i++) {
    double d = (double)s[i] - st.mean;
    sq += d * d;
  }
  st.std = 0.0;
  if (n > 1) {
    st.std = sqrt(sq / (n - 1));
  }
  st.ci95 = 1.96 * st.std / sqrt((double)n);

  qsort(s, n, sizeof(uint32_t), cmp_u32);
  st.min = s[0];
  st.max = s[n - 1];
  if (n % 2 == 1) {
    st.median = s[n / 2];
  } else {
    st.median = (uint32_t)(((uint64_t)s[n / 2 - 1] + s[n / 2]) / 2);
  }
  return st;
}

static void dump_samples(const char *op, int mhz, size_t mlen) {
  printf("raw,%s,%s,%d,%s,%u", ASCON_IMPL_NAME, code_mem_name(), mhz, op,
         (unsigned)mlen);
  for (int i = 0; i < BENCH_REPS; i++) {
    printf(",%" PRIu32, g_samples[i]);
  }
  printf("\n");
}

static void bench_amostras(op_t op, size_t mlen, size_t adlen, int reps) {
  run_op(OP_ENC, mlen, adlen);
  for (int w = 0; w < BENCH_WARMUP; w++) {
    run_op(op, mlen, adlen);
  }

  for (int r = 0; r < reps; r++) {
    taskENTER_CRITICAL(&g_mux);
    trigger_high();
    uint32_t c0 = esp_cpu_get_cycle_count();
    run_op(op, mlen, adlen);
    uint32_t c1 = esp_cpu_get_cycle_count();
    trigger_low();
    taskEXIT_CRITICAL(&g_mux);
    g_samples[r] = (c1 - c0) - g_overhead;
  }
}

static stats_t bench(op_t op, size_t mlen, size_t adlen, int mhz,
                     const char *opname) {
  bench_amostras(op, mlen, adlen, BENCH_REPS);
  if (BENCH_DUMP) {
    dump_samples(opname, mhz, mlen);
  }
  return compute_stats(g_samples, BENCH_REPS);
}

static void evict_cache(void) {
  const volatile uint8_t *p = EVICT;
  uint32_t acc = 0;
  for (size_t i = 0; i < EVICT_BYTES; i += CACHE_LINE) {
    acc += p[i];
  }
  g_sink = acc;
}

static uint32_t measure_miss_cycles(void) {
  uint32_t mn = 0xFFFFFFFFu;
  for (int r = 0; r < 5; r++) {
    evict_cache();
    taskENTER_CRITICAL(&g_mux);
    uint32_t c0 = esp_cpu_get_cycle_count();
    evict_cache();
    uint32_t c1 = esp_cpu_get_cycle_count();
    taskEXIT_CRITICAL(&g_mux);
    if (c1 - c0 < mn) {
      mn = c1 - c0;
    }
    vTaskDelay(1);
  }
  return mn / (EVICT_BYTES / CACHE_LINE);
}

static stats_t bench_frio(op_t op, size_t mlen, size_t adlen) {
  run_op(OP_ENC, mlen, adlen);
  for (int r = 0; r < FRIO_REPS; r++) {
    evict_cache();
    taskENTER_CRITICAL(&g_mux);
    trigger_high();
    uint32_t c0 = esp_cpu_get_cycle_count();
    run_op(op, mlen, adlen);
    uint32_t c1 = esp_cpu_get_cycle_count();
    trigger_low();
    taskEXIT_CRITICAL(&g_mux);
    g_samples[r] = (c1 - c0) - g_overhead;
    if (r % 10 == 9) {
      vTaskDelay(1);
    }
  }
  return compute_stats(g_samples, FRIO_REPS);
}

static void print_row(const char *op, size_t mlen, size_t adlen, int mhz_set,
                      double mhz, int n, stats_t st) {
  double us = (double)st.min / mhz;
  double cpb = 0.0;
  double mbps = 0.0;
  if (mlen > 0) {
    cpb = (double)st.min / (double)mlen;
  }
  if (us > 0.0) {
    mbps = (double)mlen / us;
  }
  printf("%s,%s,%d,%.1f,%s,%u,%u,%d,%" PRIu32 ",%" PRIu32 ",%.1f,%.1f,%.1f,"
         "%" PRIu32 ",%.3f,%.3f,%.3f\n",
         ASCON_IMPL_NAME, code_mem_name(), mhz_set, mhz, op, (unsigned)mlen,
         (unsigned)adlen, n, st.min, st.median, st.mean, st.std,
         st.ci95, st.max, us, cpb, mbps);
}

static void stack_probe_task(void *arg) {
  stack_probe_t *p = (stack_probe_t *)arg;
  if (p->do_work) {
    run_op(OP_ENC, MAXMSG, BENCH_ADLEN);
    run_op(OP_DEC, MAXMSG, BENCH_ADLEN);
  }
  p->hwm = uxTaskGetStackHighWaterMark(NULL);
  xTaskNotifyGive(p->parent);
  vTaskSuspend(NULL);
}

static UBaseType_t run_stack_probe(int do_work) {
  stack_probe_t p = {
      .do_work = do_work,
      .parent = xTaskGetCurrentTaskHandle(),
      .hwm = 0,
  };
  TaskHandle_t h = NULL;
  xTaskCreatePinnedToCore(stack_probe_task, "stack_probe", STACK_PROBE_BYTES,
                          &p, 4, &h, BENCH_CORE);
  ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
  vTaskDelete(h);
  return p.hwm;
}

static void print_env(void) {
  esp_chip_info_t chip;
  esp_chip_info(&chip);
  printf("\n-- ambiente --\n");
  printf("impl=%s memoria_codigo=%s\n", ASCON_IMPL_NAME, code_mem_name());
  printf("esp-idf=%s\n", esp_get_idf_version());
  printf("chip_model=%d revision=v%d.%d cores=%d\n", (int)chip.model,
         chip.revision / 100, chip.revision % 100, chip.cores);
  printf("bench_core=%d (rodando em %d)\n", BENCH_CORE, (int)xPortGetCoreID());
#if CONFIG_COMPILER_OPTIMIZATION_PERF
  printf("otimizacao=-O2\n");
#elif CONFIG_COMPILER_OPTIMIZATION_SIZE
  printf("otimizacao=-Os\n");
#elif CONFIG_COMPILER_OPTIMIZATION_DEBUG
  printf("otimizacao=-Og\n");
#else
  printf("otimizacao=outra\n");
#endif
  printf("flash_modo=%s flash_freq=%s\n", CONFIG_ESPTOOLPY_FLASHMODE,
         CONFIG_ESPTOOLPY_FLASHFREQ);
  printf("reps=%d warmup=%d ad=%d bytes\n", BENCH_REPS, BENCH_WARMUP,
         BENCH_ADLEN);
  printf("overhead_leitura_ciclos=%" PRIu32 " ciclos (descontado)\n",
         g_overhead);
  printf("trigger_gpio=%d\n", TRIGGER_GPIO);
  printf("layout_pad=%d enc_addr=%p dec_addr=%p enc_mod16k=%u dec_mod16k=%u\n",
         LAYOUT_PAD, (void *)crypto_aead_encrypt, (void *)crypto_aead_decrypt,
         (unsigned)((uintptr_t)crypto_aead_encrypt % 16384u),
         (unsigned)((uintptr_t)crypto_aead_decrypt % 16384u));
#if LAYOUT_PAD > 0
  printf("pad_addr=%p\n", (void *)g_keep_pad);
#endif
  printf("evict_addr=%p falta_cache_ciclos_aprox=%" PRIu32 " (por linha de %d bytes)\n",
         (const void *)EVICT, g_miss_cycles, CACHE_LINE);
}

static void run_frio_table(int mhz_set) {
  double mhz = calibrate_mhz();
  print_row("nada", 0, 0, mhz_set, mhz, FRIO_REPS, bench_frio(OP_NADA, 0, 0));
  for (int i = 0; i < NFRIO; i++) {
    print_row("enc", FRIO_SIZES[i], BENCH_ADLEN, mhz_set, mhz, FRIO_REPS,
              bench_frio(OP_ENC, FRIO_SIZES[i], BENCH_ADLEN));
  }
  for (int i = 0; i < NFRIO; i++) {
    print_row("dec", FRIO_SIZES[i], BENCH_ADLEN, mhz_set, mhz, FRIO_REPS,
              bench_frio(OP_DEC, FRIO_SIZES[i], BENCH_ADLEN));
  }
}

static void run_table(int mhz_set) {
  double mhz = calibrate_mhz();
  for (int i = 0; i < NSIZES; i++) {
    print_row("enc", SIZES[i], BENCH_ADLEN, mhz_set, mhz, BENCH_REPS,
              bench(OP_ENC, SIZES[i], BENCH_ADLEN, mhz_set, "enc"));
    vTaskDelay(1);
  }
  for (int i = 0; i < NSIZES; i++) {
    print_row("dec", SIZES[i], BENCH_ADLEN, mhz_set, mhz, BENCH_REPS,
              bench(OP_DEC, SIZES[i], BENCH_ADLEN, mhz_set, "dec"));
    vTaskDelay(1);
  }
}

static void carga_loop(void) {
  unsigned long long clen = 0;
  printf("\n-- modo carga continua --\n");
  printf("GPIO%d alto durante %d ms de cifracao continua de %d bytes, "
         "depois %d ms ocioso.\n",
         TRIGGER_GPIO, CARGA_ATIVO_MS, CARGA_MSG_BYTES, CARGA_OCIOSO_MS);
  printf("carga,impl,memoria,mhz,ativo_us,ops,us_por_op\n");
  while (1) {
    uint32_t ops = 0;
    int64_t t0 = esp_timer_get_time();
    int64_t limite = t0 + (int64_t)CARGA_ATIVO_MS * 1000;
    trigger_high();
    while (esp_timer_get_time() < limite) {
      crypto_aead_encrypt(g_ct, &clen, g_msg, CARGA_MSG_BYTES, g_ad,
                          BENCH_ADLEN, NULL, g_npub, g_key);
      ops++;
    }
    trigger_low();
    int64_t ativo = esp_timer_get_time() - t0;
    printf("carga,%s,%s,%d,%lld,%" PRIu32 ",%.3f\n", ASCON_IMPL_NAME,
           code_mem_name(), CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, (long long)ativo,
           ops, (double)ativo / (double)ops);
    vTaskDelay(pdMS_TO_TICKS(CARGA_OCIOSO_MS));
  }
}

#if OSC_LOOP
static void osc_loop(void) {
  unsigned long long clen = 0;
  printf("\n-- modo osciloscopio --\n");
  printf("osc,impl=%s,memoria=%s,mhz=%d,msg_bytes=%d,ad_bytes=%d,gap_us=%d,"
         "trigger_gpio=%d\n",
         ASCON_IMPL_NAME, code_mem_name(), CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
         OSC_MSG_BYTES, BENCH_ADLEN, OSC_GAP_US, TRIGGER_GPIO);
  esp_task_wdt_delete(xTaskGetIdleTaskHandleForCore(BENCH_CORE));
  while (1) {
    taskENTER_CRITICAL(&g_mux);
    trigger_high();
    crypto_aead_encrypt(g_ct, &clen, g_msg, OSC_MSG_BYTES, g_ad, BENCH_ADLEN,
                        NULL, g_npub, g_key);
    trigger_low();
    taskEXIT_CRITICAL(&g_mux);
    int64_t fim = esp_timer_get_time() + OSC_GAP_US;
    while (esp_timer_get_time() < fim) {
    }
  }
}
#endif

static const size_t FASES_TAM[] = {0, 16, 32, 48, 64};
static const int NFASES = (int)(sizeof(FASES_TAM) / sizeof(FASES_TAM[0]));

static stats_t bench_curto(op_t op, size_t mlen, size_t adlen) {
  bench_amostras(op, mlen, adlen, FASES_REPS);
  return compute_stats(g_samples, FASES_REPS);
}

static void run_fases_table(int mhz_set) {
  double mhz = calibrate_mhz();
  fill_lcg((uint8_t *)g_perm, sizeof g_perm, 0x0BADC0DEu);
  print_row("chamada", 0, 0, mhz_set, mhz, FASES_REPS,
            bench_curto(OP_NADA, 0, 0));
  print_row("p12", 0, 0, mhz_set, mhz, FASES_REPS, bench_curto(OP_P12, 0, 0));
  print_row("p8", 0, 0, mhz_set, mhz, FASES_REPS, bench_curto(OP_P8, 0, 0));
  for (int a = 0; a < NFASES; a++) {
    for (int m = 0; m < NFASES; m++) {
      print_row("enc", FASES_TAM[m], FASES_TAM[a], mhz_set, mhz, FASES_REPS,
                bench_curto(OP_ENC, FASES_TAM[m], FASES_TAM[a]));
    }
    vTaskDelay(1);
  }
  for (int a = 0; a < NFASES; a++) {
    for (int m = 0; m < NFASES; m++) {
      print_row("dec", FASES_TAM[m], FASES_TAM[a], mhz_set, mhz, FASES_REPS,
                bench_curto(OP_DEC, FASES_TAM[m], FASES_TAM[a]));
    }
    vTaskDelay(1);
  }
}

typedef enum {
  V_CHAVE,
  V_NONCE,
  V_AD,
  V_TEXTO,
  V_CHAVE_DEC,
  V_CIFRADO,
  V_TAG,
  V_CONTROLE
} vteste_t;

typedef struct {
  double n;
  double media;
  double m2;
  uint32_t min;
  uint32_t max;
} welford_t;

static uint32_t g_rng = 0x2545F491u;

static uint32_t rng_next(void) {
  uint32_t x = g_rng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  g_rng = x;
  return x;
}

static void rng_fill(uint8_t *p, size_t n) {
  for (size_t i = 0; i < n; i++) {
    p[i] = (uint8_t)(rng_next() >> 24);
  }
}

static void wf_init(welford_t *w) {
  w->n = 0.0;
  w->media = 0.0;
  w->m2 = 0.0;
  w->min = 0xFFFFFFFFu;
  w->max = 0;
}

static void wf_add(welford_t *w, uint32_t x) {
  w->n += 1.0;
  double d = (double)x - w->media;
  w->media += d / w->n;
  w->m2 += d * ((double)x - w->media);
  if (x < w->min) {
    w->min = x;
  }
  if (x > w->max) {
    w->max = x;
  }
}

static double wf_var(const welford_t *w) {
  if (w->n < 2.0) {
    return 0.0;
  }
  return w->m2 / (w->n - 1.0);
}

__attribute__((noinline, noipa)) static int controle_compara(const uint8_t *a,
                                                      const uint8_t *b,
                                                      size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (a[i] != b[i]) {
      return -1;
    }
  }
  return 0;
}

static const char *vteste_nome(vteste_t t) {
  switch (t) {
    case V_CHAVE:
      return "chave";
    case V_NONCE:
      return "nonce";
    case V_AD:
      return "dados_assoc";
    case V_TEXTO:
      return "texto";
    case V_CHAVE_DEC:
      return "chave_dec";
    case V_CIFRADO:
      return "cifrado";
    case V_TAG:
      return "posicao_tag";
    default:
      return "controle_positivo";
  }
}

static const char *vteste_op(vteste_t t) {
  if (t == V_CHAVE || t == V_NONCE || t == V_AD || t == V_TEXTO) {
    return "enc";
  }
  if (t == V_CONTROLE) {
    return "compara";
  }
  return "dec";
}

static uint32_t vaz_medir(vteste_t t, int classe) {
  uint8_t k[CRYPTO_KEYBYTES];
  uint8_t n[CRYPTO_NPUBBYTES];
  uint8_t a[VAZ_AD];
  uint8_t m[VAZ_MSG];
  uint8_t c[VAZ_MSG + CRYPTO_ABYTES];
  uint8_t d[VAZ_MSG];
  unsigned long long len = 0;

  memcpy(k, g_key, sizeof k);
  memcpy(n, g_npub, sizeof n);
  memcpy(a, g_ad, sizeof a);
  memcpy(m, g_msg, sizeof m);

  uint8_t descarte[16];
  uint8_t *alvo = descarte;
  if (classe == 1) {
    if (t == V_CHAVE || t == V_CHAVE_DEC) {
      alvo = k;
    } else if (t == V_NONCE) {
      alvo = n;
    } else if (t == V_AD) {
      alvo = a;
    } else if (t == V_TEXTO || t == V_CIFRADO) {
      alvo = m;
    }
  }
  rng_fill(alvo, sizeof descarte);

  int dec = 0;
  if (t == V_CHAVE_DEC || t == V_CIFRADO || t == V_TAG) {
    dec = 1;
    crypto_aead_encrypt(c, &len, m, VAZ_MSG, a, VAZ_AD, NULL, n, k);
  }

  if (t == V_TAG || t == V_CONTROLE) {
    size_t pos = 0;
    uint8_t bit = 0x01;
    uint32_t r1 = rng_next();
    uint32_t r2 = rng_next();
    if (classe == 1) {
      pos = r1 % CRYPTO_ABYTES;
      bit = (uint8_t)(1u << (r2 % 8));
    }
    if (t == V_TAG) {
      c[VAZ_MSG + pos] ^= bit;
    } else {
      memcpy(d, g_msg, CRYPTO_ABYTES);
      memcpy(c, g_msg, CRYPTO_ABYTES);
      c[pos] ^= bit;
    }
  }

  taskENTER_CRITICAL(&g_mux);
  uint32_t c0 = esp_cpu_get_cycle_count();
  if (t == V_CONTROLE) {
    g_sink = (uint32_t)controle_compara(c, d, CRYPTO_ABYTES);
  } else if (dec) {
    crypto_aead_decrypt(d, &len, NULL, c, VAZ_MSG + CRYPTO_ABYTES, a, VAZ_AD,
                        n, k);
  } else {
    crypto_aead_encrypt(c, &len, m, VAZ_MSG, a, VAZ_AD, NULL, n, k);
  }
  uint32_t c1 = esp_cpu_get_cycle_count();
  taskEXIT_CRITICAL(&g_mux);
  if (c1 - c0 < g_overhead) {
    return 0;
  }
  return (c1 - c0) - g_overhead;
}

static void vaz_teste(vteste_t t, int mhz_set) {
  welford_t w[2];
  wf_init(&w[0]);
  wf_init(&w[1]);

  for (int i = 0; i < 64; i++) {
    vaz_medir(t, (int)(rng_next() & 1u));
  }
  for (int i = 0; i < VAZ_N; i++) {
    int classe = (int)(rng_next() & 1u);
    wf_add(&w[classe], vaz_medir(t, classe));
    if (i % 2000 == 1999) {
      vTaskDelay(1);
    }
  }

  double v0 = wf_var(&w[0]);
  double v1 = wf_var(&w[1]);
  double ep = sqrt(v0 / w[0].n + v1 / w[1].n);
  double dif = w[0].media - w[1].media;
  double tval = 0.0;
  if (ep > 0.0) {
    tval = dif / ep;
  } else if (dif > 0.0) {
    tval = INFINITY;
  } else if (dif < 0.0) {
    tval = -INFINITY;
  }
  const char *res = "sem_evidencia";
  if (fabs(tval) > VAZ_LIMIAR) {
    res = "vazamento_detectado";
  }
  printf("%s,%s,%d,%s,%s,%d,%d,%.0f,%.0f,%.3f,%.3f,%.3f,%.3f,%" PRIu32
         ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%.3f,%.4f,%s\n",
         ASCON_IMPL_NAME, code_mem_name(), mhz_set, vteste_nome(t),
         vteste_op(t), VAZ_MSG, VAZ_AD, w[0].n, w[1].n, w[0].media,
         w[1].media, sqrt(v0), sqrt(v1), w[0].min, w[0].max, w[1].min,
         w[1].max, tval, VAZ_LIMIAR * ep, res);
}

static void run_vaz_table(int mhz_set) {
  for (int t = V_CHAVE; t <= V_CONTROLE; t++) {
    vaz_teste((vteste_t)t, mhz_set);
  }
}

static void bench_task(void *arg) {
  (void)arg;
  printf("\n================ ASCON-AEAD128 ESP32 benchmark ================\n");
  printf("impl=%s  NIST SP 800-232\n", ASCON_IMPL_NAME);

  trigger_init();

  printf("\n-- self-test no chip (KAT oficial completo) --\n");
  int fails = self_test();
  if (fails) {
    printf("SELF-TEST FALHOU (%d). Parando: os numeros nao teriam valor.\n",
           fails);
    vTaskDelete(NULL);
    return;
  }
  printf("self-test: %d vetores OK\n", KAT_COUNT);

  fill_lcg(g_key, sizeof g_key, 0xA5A5A5A5u);
  fill_lcg(g_npub, sizeof g_npub, 0x5A5A5A5Au);
  fill_lcg(g_msg, MAXMSG, 0x12345678u);
  fill_lcg(g_ad, AD_MAX, 0x87654321u);

#if OSC_LOOP
  osc_loop();
#endif

  g_overhead = measure_overhead();
  g_miss_cycles = measure_miss_cycles();
  print_env();

  UBaseType_t hwm_base = run_stack_probe(0);
  UBaseType_t hwm_work = run_stack_probe(1);
  printf("stack_ascon_bytes=%u (enc+dec de %d bytes, descontada a task vazia)\n",
         (unsigned)(hwm_base - hwm_work), MAXMSG);

  printf("\n>>>CSV\n");
  printf("impl,memoria_codigo,cpu_mhz_config,cpu_mhz_medido,op,msg_bytes,"
         "ad_bytes,n,min_cycles,median_cycles,mean_cycles,std_cycles,"
         "ci95_cycles,max_cycles,us_per_op,cycles_per_byte,MB_per_s\n");

  run_table(CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
  printf("<<<CSV\n");

  if (BENCH_FRIO) {
    printf("\n>>>FRIO\n");
    printf("impl,memoria_codigo,cpu_mhz_config,cpu_mhz_medido,op,msg_bytes,"
           "ad_bytes,n,min_cycles,median_cycles,mean_cycles,std_cycles,"
           "ci95_cycles,max_cycles,us_per_op,cycles_per_byte,MB_per_s\n");
    run_frio_table(CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    printf("<<<FRIO\n");
  }

  if (BENCH_FASES) {
    printf("\n>>>FASES\n");
    printf("impl,memoria_codigo,cpu_mhz_config,cpu_mhz_medido,op,msg_bytes,"
           "ad_bytes,n,min_cycles,median_cycles,mean_cycles,std_cycles,"
           "ci95_cycles,max_cycles,us_per_op,cycles_per_byte,MB_per_s\n");
    run_fases_table(CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    printf("<<<FASES\n");
  }

  if (BENCH_VAZ) {
    esp_task_wdt_delete(xTaskGetIdleTaskHandleForCore(BENCH_CORE));
    printf("\nvaz: n=%d semente=0x%08" PRIx32 " limiar=|t|>%.1f "
           "msg=%d ad=%d\n",
           VAZ_N, g_rng, VAZ_LIMIAR, VAZ_MSG, VAZ_AD);
    printf("\n>>>VAZ\n");
    printf("impl,memoria_codigo,cpu_mhz_config,teste,op,msg_bytes,ad_bytes,"
           "n_fixo,n_aleat,media_fixo,media_aleat,dp_fixo,dp_aleat,min_fixo,"
           "max_fixo,min_aleat,max_aleat,t,delta_min_ciclos,resultado\n");
    run_vaz_table(CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    printf("<<<VAZ\n");
  }

  if (CARGA_LOOP) {
    carga_loop();
  }
  printf("\nfim.\n");
  vTaskDelete(NULL);
}

void app_main(void) {
  xTaskCreatePinnedToCore(bench_task, "ascon_bench", 8192, NULL, 5, NULL,
                          BENCH_CORE);
}
