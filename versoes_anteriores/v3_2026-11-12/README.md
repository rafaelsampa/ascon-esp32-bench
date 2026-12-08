# Firmware v3 (12/11/2026)

Versão do firmware que gerou `resultados/rodada3_2026-11-12/`. Em relação à v2, acrescentou a medição com *cache* frio e os ambientes de enchimento `ref_pad*` (teste de posição no binário). A versão atual, na raiz, acrescentou a decomposição por fases, a `ref` a 80 e 160 MHz, o teste de tempo e o ambiente `osc`.

Para compilar esta versão, copie `platformio.ini`, `src/` e `tools/` desta pasta para a raiz do repositório, por cima dos atuais. A pasta `ascon/` e os arquivos `sdkconfig.defaults*` são os mesmos.
