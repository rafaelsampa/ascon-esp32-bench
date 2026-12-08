TAXA = 16


def decompor(linhas, op="enc"):
    tempos = {}
    extras = {}
    for r in linhas:
        if r["op"] == op:
            tempos[(int(r["ad_bytes"]), int(r["msg_bytes"]))] = int(r["min_cycles"])
        elif r["op"] in ("chamada", "p12", "p8"):
            extras[r["op"]] = int(r["min_cycles"])
    for chave in [(0, 0), (16, 0), (64, 0), (0, 64), (16, 16)]:
        if chave not in tempos:
            return None
    if "p12" not in extras or "p8" not in extras:
        return None

    chamada = extras.get("chamada", 0)
    p12 = extras["p12"] - chamada
    p8 = extras["p8"] - chamada
    fixo = tempos[(0, 0)]
    ad16 = tempos[(16, 0)] - fixo
    ad_bloco = (tempos[(64, 0)] - tempos[(16, 0)]) / 3.0
    texto_bloco = (tempos[(0, 64)] - fixo) / 4.0
    texto16 = tempos[(16, 16)] - tempos[(16, 0)]

    maior_erro = 0.0
    for (a, m), medido in tempos.items():
        previsto = fixo + (m // TAXA) * texto_bloco
        if a > 0:
            previsto += ad16 + (a // TAXA - 1) * ad_bloco
        erro = abs(previsto - medido) / medido
        if erro > maior_erro:
            maior_erro = erro

    caso = tempos[(16, 16)]
    partes = [
        ["inicializacao (p12)", p12],
        ["dados associados (16 B)", ad16],
        ["texto (16 B)", texto16],
        ["finalizacao (p12)", p12],
        ["restante (chave, nonce, separacao, tag)", fixo - 2 * p12],
    ]
    return {
        "op": op,
        "chamada": chamada,
        "p12": p12,
        "p8": p8,
        "fixo": fixo,
        "ad16": ad16,
        "ad_bloco": ad_bloco,
        "texto_bloco": texto_bloco,
        "texto16": texto16,
        "caso_16_16": caso,
        "partes": partes,
        "maior_erro_modelo": maior_erro,
        "pontos": len(tempos),
    }
