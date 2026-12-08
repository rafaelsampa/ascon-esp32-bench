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
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"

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

#ifndef BENCH_FRIO
#define BENCH_FRIO 1
#endif

#ifndef FRIO_REPS
#define FRIO_REPS 200
#endif

#ifndef LAYOUT_PAD
#define LAYOUT_PAD 0
#endif

#define EVICT_BYTES (64 * 1024)
#define CACHE_LINE 32
#define MAXMSG 1024
#define BUFPAD 32
#define STACK_PROBE_BYTES 4096

typedef enum { OP_ENC, OP_DEC, OP_NADA } op_t;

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
static uint8_t g_ad[BENCH_ADLEN + BUFPAD];
static uint8_t g_ct[MAXMSG + CRYPTO_ABYTES + BUFPAD];
static uint8_t g_dec[MAXMSG + BUFPAD];
static uint32_t g_samples[BENCH_REPS];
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

static stats_t bench(op_t op, size_t mlen, size_t adlen, int mhz,
                     const char *opname) {
  run_op(OP_ENC, mlen, adlen);
  for (int w = 0; w < BENCH_WARMUP; w++) {
    run_op(op, mlen, adlen);
  }

  for (int r = 0; r < BENCH_REPS; r++) {
    taskENTER_CRITICAL(&g_mux);
    trigger_high();
    uint32_t c0 = esp_cpu_get_cycle_count();
    run_op(op, mlen, adlen);
    uint32_t c1 = esp_cpu_get_cycle_count();
    trigger_low();
    taskEXIT_CRITICAL(&g_mux);
    g_samples[r] = (c1 - c0) - g_overhead;
  }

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
  fill_lcg(g_ad, BENCH_ADLEN, 0x87654321u);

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
