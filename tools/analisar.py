import argparse
import csv
import os
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.ticker

import fases

PROJETO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASE = os.path.join(PROJETO, "resultados")

IMPLS = ["ref", "opt32", "opt64", "esp32"]
ENV_IMPL = {"ref": "ref", "opt32": "opt32", "opt64": "opt64", "esp32": "esp32opt"}
CORES = {"ref": "#2a78d6", "opt32": "#eb6834", "opt64": "#1baf7a", "esp32": "#eda100"}
MARCAS = {"ref": "o", "opt32": "s", "opt64": "^", "esp32": "D"}
COR_FLASH = "#eb6834"
COR_IRAM = "#2a78d6"
COR_QUENTE = "#9b9a93"
TINTA = "#1f1f1e"
TINTA_2 = "#5c5b56"
GRADE = "#e4e3de"
PADS = [0, 1024, 4096, 8192, 16384]


def env_de(impl, mem):
    env = ENV_IMPL[impl]
    if mem == "iram":
        env = env + "_iram"
    return env


def carregar(pasta, nome):
    caminho = os.path.join(pasta, nome)
    if not os.path.isfile(caminho):
        return []
    with open(caminho, encoding="utf-8") as f:
        return list(csv.DictReader(f))


def valor(linhas, env, op, n, campo):
    for r in linhas:
        if r["env"] == env and r["op"] == op and int(r["msg_bytes"]) == n:
            return float(r[campo])
    raise KeyError((env, op, n, campo))


def valor_ou_nada(linhas, env, op, n, campo):
    try:
        return valor(linhas, env, op, n, campo)
    except KeyError:
        return None


def sinal(x):
    if x >= 0:
        return "+" + br(x, 0)
    return "\u2212" + br(-x, 0)


def br(x, casas):
    texto = format(x, ",.%df" % casas)
    return texto.replace(",", "_").replace(".", ",").replace("_", ".")


def estilo(ax):
    for lado in ["top", "right"]:
        ax.spines[lado].set_visible(False)
    for lado in ["left", "bottom"]:
        ax.spines[lado].set_color(TINTA_2)
    ax.tick_params(colors=TINTA_2, labelsize=9)
    ax.yaxis.grid(True, color=GRADE, linewidth=0.8)
    ax.yaxis.set_major_formatter(matplotlib.ticker.FuncFormatter(lambda v, p: br(v, 0)))
    ax.set_axisbelow(True)


def salvar(fig, pasta, nome):
    destino = os.path.join(pasta, "figuras")
    os.makedirs(destino, exist_ok=True)
    for ext in ["pdf", "png"]:
        fig.savefig(os.path.join(destino, "%s.%s" % (nome, ext)), dpi=200, bbox_inches="tight")
    plt.close(fig)


def fig_cpb_tamanho(linhas, pasta):
    tamanhos = [16, 64, 128, 256, 512, 1024]
    fig, ax = plt.subplots(figsize=(6.0, 3.6))
    finais = []
    for impl in IMPLS:
        env = env_de(impl, "flash")
        ys = [valor(linhas, env, "enc", n, "min_cycles") / n for n in tamanhos]
        ax.plot(tamanhos, ys, color=CORES[impl], linewidth=2, marker=MARCAS[impl],
                markersize=6, markeredgecolor="white", markeredgewidth=1.2, label=impl)
        finais.append([ys[-1], impl])
    finais.sort()
    posicoes = []
    for y, impl in finais:
        alvo = y
        if posicoes and alvo - posicoes[-1] < 30:
            alvo = posicoes[-1] + 30
        posicoes.append(alvo)
        ax.annotate("%s  %s" % (impl, br(y, 1)), xy=(tamanhos[-1], y), xytext=(1024 * 1.12, alvo),
                    textcoords="data", va="center", fontsize=9, color=TINTA)
    ax.set_xscale("log", base=2)
    ax.set_xticks(tamanhos)
    ax.set_xticklabels([str(n) for n in tamanhos])
    ax.set_xlim(12, 1024 * 2.4)
    ax.set_ylim(0, None)
    ax.set_xlabel("Tamanho da mensagem (bytes)", fontsize=10, color=TINTA)
    ax.set_ylabel("Ciclos por byte (mínimo)", fontsize=10, color=TINTA)
    estilo(ax)
    ax.legend(frameon=False, fontsize=9, loc="upper right")
    salvar(fig, pasta, "fig_cpb_tamanho")


def barras_duplas(ax, xs, a, b, rot_a, rot_b, cor_a, cor_b, hatch_a):
    largura = 0.36
    xa = [x - largura / 2 - 0.01 for x in xs]
    xb = [x + largura / 2 + 0.01 for x in xs]
    ax.bar(xa, a, width=largura, color=cor_a, edgecolor="white", linewidth=1.5, hatch=hatch_a, label=rot_a)
    ax.bar(xb, b, width=largura, color=cor_b, edgecolor="white", linewidth=1.5, label=rot_b)
    return xa, xb


def fig_dec_flash_iram(linhas, pasta, n):
    fig, ax = plt.subplots(figsize=(6.0, 3.4))
    xs = list(range(len(IMPLS)))
    flash = [valor(linhas, env_de(i, "flash"), "dec", n, "min_cycles") for i in IMPLS]
    iram = [valor(linhas, env_de(i, "iram"), "dec", n, "min_cycles") for i in IMPLS]
    xa, xb = barras_duplas(ax, xs, flash, iram, "código na flash (via cache)", "código na IRAM",
                           COR_FLASH, COR_IRAM, "//")
    for k in range(len(IMPLS)):
        dif = flash[k] - iram[k]
        if dif > 0.02 * iram[k]:
            ax.annotate("+%s ciclos" % br(dif, 0), xy=(xa[k], flash[k]), xytext=(0, 4),
                        textcoords="offset points", ha="center", fontsize=8.5, color=TINTA)
    ax.set_xticks(xs)
    ax.set_xticklabels(IMPLS)
    ax.set_ylim(0, max(flash) * 1.15)
    ax.set_ylabel("Ciclos por decifração (mínimo)", fontsize=10, color=TINTA)
    ax.set_xlabel("Implementação (mensagem de %d bytes, AD de 16 bytes)" % n, fontsize=10, color=TINTA)
    estilo(ax)
    ax.legend(frameon=False, fontsize=9, loc="upper right")
    salvar(fig, pasta, "fig_dec_flash_iram")


def fig_frio(quente, frio, pasta, op, n):
    fig, ax = plt.subplots(figsize=(6.0, 3.4))
    xs = list(range(len(IMPLS)))
    largura = 0.26
    q = [valor_ou_nada(quente, env_de(i, "iram"), op, n, "min_cycles") for i in IMPLS]
    ff = [valor_ou_nada(frio, env_de(i, "flash"), op, n, "median_cycles") for i in IMPLS]
    fi = [valor_ou_nada(frio, env_de(i, "iram"), op, n, "median_cycles") for i in IMPLS]
    faltando = [IMPLS[k] for k in range(len(IMPLS)) if q[k] is None or ff[k] is None or fi[k] is None]
    if faltando:
        print("Aviso: cache frio %s %d B sem dado para %s (linha ausente ou corrompida); figura nao gerada." % (
            op, n, ", ".join(faltando)))
        plt.close(fig)
        return
    ax.bar([x - largura - 0.02 for x in xs], q, width=largura, color=COR_QUENTE, edgecolor="white",
           linewidth=1.5, label="cache quente (referência)")
    ax.bar(xs, ff, width=largura, color=COR_FLASH, edgecolor="white", linewidth=1.5, hatch="//",
           label="cache frio, código na flash")
    ax.bar([x + largura + 0.02 for x in xs], fi, width=largura, color=COR_IRAM, edgecolor="white",
           linewidth=1.5, label="cache frio, código na IRAM")
    for k in range(len(IMPLS)):
        ax.annotate("%s×" % br(ff[k] / fi[k], 1), xy=(xs[k], ff[k]), xytext=(0, 4),
                    textcoords="offset points", ha="center", fontsize=8.5, color=TINTA)
    ax.set_xticks(xs)
    ax.set_xticklabels(IMPLS)
    ax.set_ylim(0, max(ff) * 1.45)
    nome_op = "cifração"
    if op == "dec":
        nome_op = "decifração"
    ax.set_ylabel("Ciclos por %s (mediana)" % nome_op, fontsize=10, color=TINTA)
    ax.set_xlabel("Implementação (mensagem de %d bytes, AD de 16 bytes)" % n, fontsize=10, color=TINTA)
    estilo(ax)
    ax.legend(frameon=False, fontsize=8.5, loc="upper right")
    salvar(fig, pasta, "fig_frio_%s_%d" % (op, n))


def fig_layout(linhas, pasta, n):
    envs = []
    for pad in PADS:
        if pad == 0:
            envs.append(["ref", "0"])
        elif pad == 16384:
            envs.append(["ref_pad16k", "16 KB\n(controle)"])
        else:
            envs.append(["ref_pad%dk" % (pad // 1024), "%d KB" % (pad // 1024)])
    presentes = [e for e in envs if any(r["env"] == e[0] for r in linhas)]
    if len(presentes) < 2:
        return
    piso_enc = valor_ou_nada(linhas, "ref_iram", "enc", n, "min_cycles")
    piso_dec = valor_ou_nada(linhas, "ref_iram", "dec", n, "min_cycles")
    fig, ax = plt.subplots(figsize=(6.4, 3.5))
    xs = list(range(len(presentes)))
    enc = [valor(linhas, e[0], "enc", n, "min_cycles") for e in presentes]
    dec = [valor(linhas, e[0], "dec", n, "min_cycles") for e in presentes]
    xa, xb = barras_duplas(ax, xs, enc, dec, "cifração", "decifração", COR_IRAM, COR_FLASH, None)
    if piso_enc is not None and piso_dec is not None:
        ax.axhline(min(piso_enc, piso_dec), color=TINTA_2, linewidth=1, linestyle="--",
                   label="mesmo código na IRAM (sem cache)")
        for k in range(len(xs)):
            ax.annotate(sinal(enc[k] - piso_enc), xy=(xa[k], enc[k]), xytext=(0, 3), textcoords="offset points",
                        ha="center", fontsize=7.5, color=TINTA)
            ax.annotate(sinal(dec[k] - piso_dec), xy=(xb[k], dec[k]), xytext=(0, 3), textcoords="offset points",
                        ha="center", fontsize=7.5, color=TINTA)
    ax.set_xticks(xs)
    ax.set_xticklabels([e[1] for e in presentes])
    ax.set_ylim(0, max(enc + dec) * 1.2)
    ax.set_ylabel("Ciclos (mínimo, cache quente)", fontsize=10, color=TINTA)
    ax.set_xlabel("Deslocamento das permutações da ref (%d bytes de texto, código na flash)" % n, fontsize=9.5,
                  color=TINTA)
    estilo(ax)
    ax.legend(frameon=False, fontsize=8.5, loc="upper center", bbox_to_anchor=(0.5, -0.3), ncol=3)
    salvar(fig, pasta, "fig_layout_%d" % n)


CORES_FASE = ["#2a78d6", "#1baf7a", "#eda100", "#eb6834", "#9b9a93"]
ROTULOS_FASE = ["Inicialização (p12)", "Dados associados", "Texto", "Finalização (p12)", "Restante"]


def por_env(linhas):
    grupos = {}
    for r in linhas:
        grupos.setdefault(r["env"], []).append(r)
    return grupos


def fig_fases(linhas_fases, pasta, mem, op):
    grupos = por_env(linhas_fases)
    nomes = []
    dados = []
    for impl in IMPLS:
        env = env_de(impl, mem)
        if env not in grupos:
            continue
        d = fases.decompor(grupos[env], op)
        if d is None:
            continue
        nomes.append(impl)
        dados.append(d)
    if not dados:
        return
    fig, ax = plt.subplots(figsize=(6.4, 3.0))
    ys = list(range(len(nomes)))[::-1]
    for k, d in enumerate(dados):
        esquerda = 0
        total = d["caso_16_16"]
        for j, (nome, ciclos) in enumerate(d["partes"]):
            rotulo = None
            if k == 0:
                rotulo = ROTULOS_FASE[j]
            ax.barh(ys[k], ciclos, left=esquerda, height=0.6, color=CORES_FASE[j], edgecolor="white",
                    linewidth=1.2, label=rotulo)
            if ciclos / total > 0.08:
                ax.text(esquerda + ciclos / 2, ys[k], "%s%%" % br(100.0 * ciclos / total, 0), ha="center",
                        va="center", fontsize=8, color="white")
            esquerda += ciclos
        ax.text(esquerda + total * 0.01, ys[k], br(total, 0), va="center", fontsize=8.5, color=TINTA)
    ax.set_yticks(ys)
    ax.set_yticklabels(nomes)
    ax.set_xlim(0, max(d["caso_16_16"] for d in dados) * 1.12)
    nome_op = "cifração"
    if op == "dec":
        nome_op = "decifração"
    memoria = "flash"
    if mem == "iram":
        memoria = "IRAM"
    ax.set_xlabel("Ciclos por %s (16 B de texto, 16 B de dados associados, código na %s)" % (nome_op, memoria),
                  fontsize=9.5, color=TINTA)
    for lado in ["top", "right"]:
        ax.spines[lado].set_visible(False)
    ax.tick_params(colors=TINTA_2, labelsize=9)
    ax.xaxis.grid(True, color=GRADE, linewidth=0.8)
    ax.xaxis.set_major_formatter(matplotlib.ticker.FuncFormatter(lambda v, p: br(v, 0)))
    ax.set_axisbelow(True)
    ax.legend(frameon=False, fontsize=8, loc="upper center", bbox_to_anchor=(0.5, -0.28), ncol=3)
    salvar(fig, pasta, "fig_fases_%s_%s" % (op, mem))


def resumo_fases(linhas_fases, pasta):
    grupos = por_env(linhas_fases)
    saida = []
    print("Fases do AEAD (16 B texto + 16 B dados associados), ciclos minimos:")
    for env in sorted(grupos):
        for op in ["enc", "dec"]:
            d = fases.decompor(grupos[env], op)
            if d is None:
                continue
            partes = " ".join("%s=%d" % (nome.split(" ")[0], c) for nome, c in d["partes"])
            print("  %-16s %s total=%d %s erro_modelo=%.2f%%" % (env, op, d["caso_16_16"], partes,
                                                                100 * d["maior_erro_modelo"]))
            saida.append([env, op, d["caso_16_16"], d["p12"], d["p8"], d["ad16"], "%.1f" % d["ad_bloco"],
                          d["texto16"], "%.1f" % d["texto_bloco"], d["fixo"], d["fixo"] - 2 * d["p12"],
                          "%.3f" % (100 * d["maior_erro_modelo"])])
    if saida:
        with open(os.path.join(pasta, "fases_resumo.csv"), "w", encoding="utf-8", newline="") as f:
            w = csv.writer(f)
            w.writerow(["env", "op", "total_16_16", "p12", "p8", "dados_assoc_16", "bloco_dados_assoc",
                        "texto_16", "bloco_texto", "fixo_0_0", "restante", "erro_modelo_pct"])
            w.writerows(saida)


CLOCKS = [80, 160, 240]


def env_clock(impl, mhz):
    env = ENV_IMPL[impl]
    if mhz == 240:
        return env
    return "%s_%dmhz" % (env, mhz)


def fig_clock(linhas, pasta, n):
    impls = [i for i in IMPLS if all(any(r["env"] == env_clock(i, m) for r in linhas) for m in CLOCKS)]
    if not impls:
        return
    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(7.2, 3.2))
    for impl in impls:
        ciclos = [valor(linhas, env_clock(impl, m), "enc", n, "min_cycles") for m in CLOCKS]
        us = [valor(linhas, env_clock(impl, m), "enc", n, "us_per_op") for m in CLOCKS]
        for ax, ys in [(ax1, ciclos), (ax2, us)]:
            ax.plot(CLOCKS, ys, color=CORES[impl], linewidth=2, marker=MARCAS[impl], markersize=6,
                    markeredgecolor="white", markeredgewidth=1.2, label=impl)
    ax1.set_ylabel("Ciclos por cifração (mínimo)", fontsize=9.5, color=TINTA)
    ax2.set_ylabel("Tempo por cifração (µs)", fontsize=9.5, color=TINTA)
    for ax in [ax1, ax2]:
        estilo(ax)
        ax.set_xticks(CLOCKS)
        ax.set_xlabel("Clock da CPU (MHz), %d bytes, flash" % n, fontsize=9.5, color=TINTA)
        ax.set_ylim(0, None)
    ax1.legend(frameon=False, fontsize=8.5)
    fig.tight_layout()
    salvar(fig, pasta, "fig_clock_enc_%d" % n)


def resumo_clock(linhas, pasta):
    for impl in IMPLS:
        if not any(r["env"] == env_clock(impl, 80) for r in linhas):
            continue
        partes = []
        for m in CLOCKS:
            env = env_clock(impl, m)
            if not any(r["env"] == env for r in linhas):
                continue
            e16 = valor(linhas, env, "enc", 16, "min_cycles")
            d16 = valor(linhas, env, "dec", 16, "min_cycles")
            e1k = valor(linhas, env, "enc", 1024, "min_cycles")
            falta = falta_cache(pasta, env)
            partes.append("%dMHz enc16=%d dec16=%d enc1024=%d falta=%s" % (m, e16, d16, e1k, falta))
        print("Clock %-6s %s" % (impl, " | ".join(partes)))


def falta_cache(pasta, env):
    caminho = os.path.join(pasta, env + ".log")
    if not os.path.isfile(caminho):
        return "?"
    with open(caminho, encoding="utf-8", errors="replace") as f:
        for linha in f:
            if "falta_cache_ciclos_aprox=" in linha:
                return linha.split("falta_cache_ciclos_aprox=")[1].split()[0]
    return "?"


def resumo_vaz(vaz, pasta):
    if not vaz:
        return
    print("Vazamento de tempo (fixo x aleatorio, |t| > 4,5):")
    for r in vaz:
        print("  %-16s %-18s t=%9s delta_min=%8s %s" % (r["env"], r["teste"], r["t"], r["delta_min_ciclos"],
                                                       r["resultado"]))


def repetibilidade(pasta_a, pasta_b):
    a = carregar(pasta_a, "todos.csv")
    b = carregar(pasta_b, "todos.csv")
    chave = lambda r: (r["env"], r["op"], r["msg_bytes"])
    ib = {chave(r): r for r in b}
    saida = []
    iguais_min = 0
    iguais_med = 0
    maior = 0.0
    for r in a:
        k = chave(r)
        if k not in ib:
            continue
        s = ib[k]
        dmin = int(s["min_cycles"]) - int(r["min_cycles"])
        dmed = int(s["median_cycles"]) - int(r["median_cycles"])
        rel = 100.0 * abs(dmin) / int(r["min_cycles"])
        if dmin == 0:
            iguais_min += 1
        if dmed == 0:
            iguais_med += 1
        if rel > maior:
            maior = rel
        saida.append([r["env"], r["op"], r["msg_bytes"], r["min_cycles"], s["min_cycles"], dmin,
                      r["median_cycles"], s["median_cycles"], dmed, "%.3f" % rel])
    destino = os.path.join(pasta_b, "repetibilidade.csv")
    with open(destino, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f)
        w.writerow(["env", "op", "msg_bytes", "min_a", "min_b", "dif_min", "mediana_a", "mediana_b",
                    "dif_mediana", "dif_min_pct"])
        w.writerows(saida)
    print("Repetibilidade (%s x %s): %d linhas comparadas" % (os.path.basename(pasta_a), os.path.basename(pasta_b), len(saida)))
    print("  minimo identico em %d, mediana identica em %d, maior diferenca do minimo %.3f%%" % (iguais_min, iguais_med, maior))
    print("  detalhes em %s" % destino)


def resumo(linhas, frio):
    print("Cifracao (flash), ciclos minimos:")
    for impl in IMPLS:
        env = env_de(impl, "flash")
        c16 = valor(linhas, env, "enc", 16, "min_cycles")
        c1024 = valor(linhas, env, "enc", 1024, "min_cycles")
        c512 = valor(linhas, env, "enc", 512, "min_cycles")
        print("  %-6s 16B=%d  1024B=%d  c/B(1024)=%.1f  marginal=%.1f" % (impl, c16, c1024, c1024 / 1024, (c1024 - c512) / 512))
    print("Decifracao, penalidade flash - IRAM (16 B):")
    for impl in IMPLS:
        f = valor(linhas, env_de(impl, "flash"), "dec", 16, "min_cycles")
        i = valor(linhas, env_de(impl, "iram"), "dec", 16, "min_cycles")
        print("  %-6s %+d ciclos (%.2fx)" % (impl, f - i, f / i))
    if frio:
        print("Cache frio, mediana (16 B): flash / IRAM")
        for op in ["enc", "dec"]:
            for impl in IMPLS:
                f = valor_ou_nada(frio, env_de(impl, "flash"), op, 16, "median_cycles")
                i = valor_ou_nada(frio, env_de(impl, "iram"), op, 16, "median_cycles")
                if f is None or i is None:
                    print("  %s %-6s sem dado" % (op, impl))
                    continue
                print("  %s %-6s %d / %d (%.2fx)" % (op, impl, f, i, f / i))
    for pad in PADS[1:]:
        env = "ref_pad%dk" % (pad // 1024)
        if any(r["env"] == env for r in linhas):
            d = valor(linhas, env, "dec", 16, "min_cycles")
            e = valor(linhas, env, "enc", 16, "min_cycles")
            print("Layout %-11s dec16=%d enc16=%d dif=%+d" % (env, d, e, d - e))


def main():
    ap = argparse.ArgumentParser(description="Gera figuras e resumos a partir dos CSVs.")
    ap.add_argument("--rodada", default="", help="subpasta de resultados/, ex.: rodada3_2026-11-12")
    ap.add_argument("--repetir", nargs=2, metavar=("RODADA_A", "RODADA_B"), help="compara duas rodadas")
    args = ap.parse_args()

    if args.repetir:
        repetibilidade(os.path.join(BASE, args.repetir[0]), os.path.join(BASE, args.repetir[1]))
        return 0

    pasta = BASE
    if args.rodada:
        pasta = os.path.join(BASE, args.rodada)
    linhas = carregar(pasta, "todos.csv")
    frio = carregar(pasta, "todos_frio.csv")
    linhas_fases = carregar(pasta, "todos_fases.csv")
    vaz = carregar(pasta, "todos_vaz.csv")
    tem_base = all(any(r["env"] == env_de(i, m) for r in linhas) for i in IMPLS for m in ["flash", "iram"])
    if not tem_base:
        frio = []
    if tem_base:
        fig_cpb_tamanho(linhas, pasta)
        fig_dec_flash_iram(linhas, pasta, 16)
    if frio:
        fig_frio(linhas, frio, pasta, "enc", 16)
        fig_frio(linhas, frio, pasta, "dec", 16)
    fig_layout(linhas, pasta, 16)
    for mem in ["flash", "iram"]:
        for op in ["enc", "dec"]:
            fig_fases(linhas_fases, pasta, mem, op)
    fig_clock(linhas, pasta, 1024)
    fig_clock(linhas, pasta, 16)
    if tem_base:
        resumo(linhas, frio)
    resumo_fases(linhas_fases, pasta)
    resumo_clock(linhas, pasta)
    resumo_vaz(vaz, pasta)
    print("Figuras em %s" % os.path.join(pasta, "figuras"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
