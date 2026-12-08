# ascon-esp32-bench

Firmware, scripts e dados brutos do trabalho *Architecture-Aware Benchmarking de Criptografia Leve: Avaliação do ASCON em Microcontroladores ESP32 para IoMT* (Rafael Sampaio e Silva, Unicap, 2026).

## Uso rápido

1. Sem placa, a partir dos dados já incluídos no repositório: gera as duas figuras do trabalho e imprime os valores usados nelas. Basta um Python 3 com `matplotlib`.

   ```
   python tools/figuras_tcc.py
   ```

2. Com a placa conectada por USB: grava um ambiente e mostra a saída serial.

   ```
   pio run -e ref -t upload -t monitor
   ```

3. Rodada completa: grava os ambientes `base` e `clock`, captura a serial e salva os CSVs em `resultados/minha_rodada`. Use o Python do PlatformIO (caminho em [Requisitos](#requisitos)); `<porta>` é a porta serial da placa, como `COM6` no Windows ou `/dev/ttyUSB0` no Linux.

   ```
   python tools/rodar_todos.py --porta <porta> --saida minha_rodada
   ```

As demais opções estão em [Como reproduzir](#como-reproduzir).

## O que o firmware mede

O firmware mede o custo do Ascon-AEAD128 (NIST SP 800-232) no ESP32, em ciclos de *clock*, variando:

- a memória de onde o código executa (*flash*, por meio do *cache*, ou IRAM);
- o estado do *cache* (quente ou frio);
- a frequência da CPU (80, 160 e 240 MHz);
- o tamanho da mensagem (0 a 1.024 *bytes*);
- a posição das funções no binário.

Antes de medir, cada *build* valida a cifra no próprio chip com os 1.089 vetores de teste oficiais (cifração, decifração e rejeição de *tag* adulterada). Se algum falhar, o firmware para e não gera números.

## Conteúdo

```
ascon/                 código oficial do ASCON (ascon-c), sem alteração
src/                   firmware de medição (ESP-IDF)
tools/                 gravação, captura serial e análise (Python)
platformio.ini         os 19 ambientes de compilação
sdkconfig.defaults*    configuração do ESP-IDF (clock fixo, -O2)
sdkconfig.<ambiente>   configuração gerada de cada ambiente, mantida para reprodução exata
resultados/            dados brutos das quatro rodadas (CSV e log serial completo)
versoes_anteriores/    firmware v3, que gerou a rodada 3
ascon.cmd              atalho para tools/ascon.py no Windows
```

## Requisitos

| Item | Versão usada |
|---|---|
| Placa | ESP32-DevKitC V4, módulo ESP-WROOM-32, chip ESP32-D0WD-V3 (revisão v3.1) |
| PlatformIO | plataforma `espressif32@7.1.3`, que fixa o ESP-IDF 6.1.0 |
| Compilador | xtensa-esp-elf GCC 15.2.0, `-O2` |
| *Flash* | modo DIO, 40 MHz (padrão do ESP-IDF) |
| Python | 3, com `pyserial` (já incluso no Python do PlatformIO); `matplotlib` só para as figuras |

Os scripts devem rodar com o Python do PlatformIO, que já tem o `pyserial`:

- Windows: `%USERPROFILE%\.platformio\penv\Scripts\python.exe`
- Linux e macOS: `~/.platformio/penv/bin/python`

## Como reproduzir

Um ambiente, com o monitor serial:

```
pio run -e ref -t upload -t monitor
```

Vários ambientes de uma vez. O script compila, grava, captura a serial e salva `<ambiente>.csv`, `<ambiente>.log` e os arquivos `todos*.csv` em `resultados/<pasta>`:

```
python tools/rodar_todos.py --porta <porta> --saida minha_rodada
python tools/rodar_todos.py --porta <porta> --saida minha_rodada --envs layout
```

`--envs` aceita nomes de ambientes ou de grupos: `base` (8), `clock` (6) e `layout` (4). Sem `--envs`, roda `base` e `clock`.

Consulta e análise dos resultados salvos:

```
python tools/ascon.py --help
python tools/ascon.py ver ref 1024 --rodada rodada4
python tools/ascon.py comparar ref ref_iram 16 --rodada rodada4
python tools/ascon.py fases ref_iram --rodada rodada4
python tools/ascon.py repetir rodada1_2026-11-06 rodada2_2026-11-12
python tools/ascon.py graficos --rodada rodada4
```

No Windows, `ascon.cmd <comando>` chama o mesmo script com o Python do PlatformIO.

As duas figuras do texto do trabalho (ciclos por *byte* e memória de execução e *cache*) são geradas a partir da rodada 4:

```
python tools/figuras_tcc.py
```

Os arquivos ficam em `resultados/rodada4/figuras_tcc/`.

Ao mudar `sdkconfig.defaults`, apague o `sdkconfig.<ambiente>` correspondente: o PlatformIO gera esse arquivo na primeira compilação e, depois, ele passa a valer.

## Ambientes

| Ambiente | Implementação | Código em | *Clock* |
|---|---|---|---|
| `ref`, `opt32`, `opt64`, `esp32opt` | ref, opt32, opt64, esp32 | *flash* | 240 MHz |
| `ref_iram`, `opt32_iram`, `opt64_iram`, `esp32opt_iram` | as mesmas | IRAM | 240 MHz |
| `ref_160mhz`, `ref_80mhz`, `opt64_160mhz`, `opt64_80mhz`, `esp32opt_160mhz`, `esp32opt_80mhz` | ref, opt64, esp32 | *flash* | 160 e 80 MHz |
| `ref_pad1k`, `ref_pad4k`, `ref_pad8k`, `ref_pad16k` | ref com 1, 4, 8 e 16 KB de enchimento antes das permutações | *flash* | 240 MHz |
| `osc` | ref, em laço contínuo, com o GPIO4 em nível alto durante cada cifração | IRAM | 240 MHz |

Cada via do *cache* do ESP32 tem 16 KB. Por isso, o enchimento de 16 KB reproduz o mapeamento original e serve de controle para os de 1, 4 e 8 KB.

## Saída do firmware

A saída serial traz o resultado do autoteste, as condições da execução (versão do ESP-IDF, revisão do chip, núcleo, nível de otimização, modo e frequência da *flash*, frequência medida da CPU, pilha usada e endereços das funções) e quatro blocos de dados:

| Bloco | Arquivo salvo | Conteúdo |
|---|---|---|
| `CSV` | `<ambiente>.csv` | 1.000 medições por ponto, após 10 de aquecimento, com o *cache* quente |
| `FRIO` | `<ambiente>_frio.csv` | 200 medições por ponto; antes de cada uma, o firmware lê 64 KB da *flash* |
| `FASES` | `<ambiente>_fases.csv` | permutações isoladas e grade de 0 a 64 *bytes* de texto e de dados associados |
| `VAZ` | `<ambiente>_vaz.csv` | teste t de Welch entre entradas fixas e aleatórias sobre os ciclos (metodologia *dudect*), 100 mil medições por teste |

Colunas do CSV:

```
impl,memoria_codigo,cpu_mhz_config,cpu_mhz_medido,op,msg_bytes,ad_bytes,n,min_cycles,median_cycles,mean_cycles,std_cycles,ci95_cycles,max_cycles,us_per_op,cycles_per_byte,MB_per_s
```

- `ci95_cycles` é a meia-largura do intervalo de confiança de 95% da média (1,96 s/√n).
- `us_per_op`, `cycles_per_byte` e `MB_per_s` derivam do mínimo.
- O custo da leitura do contador de ciclos (CCOUNT) é medido e descontado.
- `msg_bytes=0` isola o custo que não depende do texto claro.

O teste de tempo (`VAZ`) não é evidência sobre a cifra: nas *builds* com código na *flash*, só a classe aleatória executava o gerador de dados antes da medição, e o controle positivo foi removido pelo compilador. O texto do trabalho descreve esses defeitos e a correção.

## Rodadas

| Pasta | Data | Firmware | Ambientes | Uso no trabalho |
|---|---|---|---|---|
| `rodada1_2026-11-06` | 06/11/2026 | v2 | `base` | Repetibilidade, comparada com a rodada 2 |
| `rodada2_2026-11-12` | 12/11/2026 | v2 | `base` | Repetibilidade |
| `rodada3_2026-11-12` | 12/11/2026 | v3 (`versoes_anteriores/`) | `base` e `layout` | Posição das funções no binário |
| `rodada4` | 12 a 16/11/2026 | v4 (raiz) | `base` e `clock` | Desempenho com *cache* quente e frio, custo por fase, frequência, ocupação de memória e teste de tempo |

O código da v2 não foi guardado separadamente; a v3 acrescentou a ela o *cache* frio e o teste de layout. A verificação com osciloscópio usou o ambiente `osc`; a leitura do instrumento está no texto do trabalho.

Os números de ciclos de código executado da *flash* só se comparam dentro da mesma versão do firmware: cada versão muda a posição das funções no binário, e o efeito dessa posição é justamente um dos resultados do trabalho.

## Condições da bancada

- Placa alimentada e lida pela porta USB de um *notebook*.
- Medição em uma tarefa fixada no núcleo 1, dentro de uma seção crítica.
- *Clock* fixo em cada *build*, sem gerenciamento dinâmico de energia (`CONFIG_PM_ENABLE` desligado).
- Wi-Fi e Bluetooth não inicializados.
- Aceleradores criptográficos do ESP32 não usados.

## Código do ASCON

A pasta `ascon/` contém as implementações `ref`, `opt32`, `opt64` e `esp32` do Ascon-AEAD128 copiadas sem alteração do repositório oficial [ascon-c](https://github.com/ascon/ascon-c), *commit* `446347f` (28/01/2026), distribuído sob a licença CC0 1.0. O arquivo `crypto_aead.h` de `ref`, `opt32` e `opt64` vem de `tests/crypto_aead.h` do mesmo *commit*. Os arquivos `src/impl_*.c` apenas incluem esse código e, nas variantes `_iram`, declaram as mesmas funções com `IRAM_ATTR`.

## Licença

O código deste repositório, exceto a pasta `ascon/`, é distribuído sob a licença MIT (arquivo `LICENSE`). A pasta `ascon/` mantém a licença CC0 1.0 do ascon-c.
