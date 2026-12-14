import csv
import os

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.ticker

RAIZ = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DADOS = os.path.join(RAIZ, "resultados", "rodada4")
SAIDA = os.path.join(DADOS, "figuras_tcc")

IMPLS = [("ref", "ref"), ("opt32", "opt32"), ("opt64", "opt64"), ("esp32", "esp32opt")]
CORES = {"ref": "#444444", "opt32": "#B5552B", "opt64": "#0F8B7A", "esp32": "#3A5BAA"}
MARCADORES = {"ref": "o", "opt32": "s", "opt64": "^", "esp32": "D"}
TAMANHOS = [16, 64, 128, 256, 512, 1024]

plt.rcParams["font.family"] = "serif"
plt.rcParams["font.size"] = 8


def ler(nome):
    with open(os.path.join(DADOS, nome), newline="", encoding="utf-8") as f:
        return [l for l in csv.DictReader(f) if l["op"] == "enc" and int(l["ad_bytes"]) == 16]


def valor(linhas, msg, coluna):
    for l in linhas:
        if int(l["msg_bytes"]) == msg:
            return l[coluna]
    raise ValueError("msg_bytes %d sem dados" % msg)


def estilo(ax):
    ax.spines["top"].set_visible(False)
    ax.spines["right"].set_visible(False)
    ax.yaxis.grid(True, color="#DDDDDD", linewidth=0.6)
    ax.set_axisbelow(True)


def salvar(fig, nome):
    fig.tight_layout()
    fig.savefig(os.path.join(SAIDA, nome + ".pdf"))
    fig.savefig(os.path.join(SAIDA, nome + ".png"), dpi=200)
    plt.close(fig)


def fig_cpb_tamanho():
    print("cycles_per_byte (msg_bytes %s)" % ", ".join(str(t) for t in TAMANHOS))
    fig, ax = plt.subplots(figsize=(5.2, 2.9))
    for rotulo, base in IMPLS:
        linhas = ler(base + "_iram.csv")
        ys = [float(valor(linhas, t, "cycles_per_byte")) for t in TAMANHOS]
        print("  %s %s" % (rotulo, ", ".join(repr(y) for y in ys)))
        ax.plot(TAMANHOS, ys, marker=MARCADORES[rotulo], color=CORES[rotulo], label=rotulo)
    ax.set_xscale("log", base=2)
    ax.set_xticks(TAMANHOS)
    ax.set_xticklabels([str(t) for t in TAMANHOS])
    ax.minorticks_off()
    ax.set_yscale("log")
    ax.set_yticks([80, 100, 150, 200, 300, 500, 700])
    ax.set_yticklabels(["80", "100", "150", "200", "300", "500", "700"])
    ax.set_ylim(70, 800)
    ax.yaxis.set_minor_locator(matplotlib.ticker.NullLocator())
    ax.set_xlabel("Tamanho do texto claro (bytes), AD de 16 bytes")
    ax.set_ylabel("Ciclos por byte (cifração, escala log)")
    estilo(ax)
    ax.legend(loc="upper right", ncol=4, frameon=False)
    salvar(fig, "fig_cpb_tamanho")


def fig_memoria_cache():
    print("16 bytes (IRAM quente, IRAM frio, flash quente, flash frio)")
    series = [
        ("IRAM, cache quente", "#3A5BAA", None, []),
        ("IRAM, cache frio", "#8FA3D6", "..", []),
        ("Flash, cache quente", "#0F8B7A", "//", []),
        ("Flash, cache frio", "#B5552B", "xx", []),
    ]
    for rotulo, base in IMPLS:
        v = [
            int(valor(ler(base + "_iram.csv"), 16, "min_cycles")),
            int(valor(ler(base + "_iram_frio.csv"), 16, "median_cycles")),
            int(valor(ler(base + ".csv"), 16, "min_cycles")),
            int(valor(ler(base + "_frio.csv"), 16, "median_cycles")),
        ]
        print("  %s %s" % (rotulo, ", ".join(str(x) for x in v)))
        for s, x in zip(series, v):
            s[3].append(x)
    fig, ax = plt.subplots(figsize=(5.2, 2.9))
    largura = 0.2
    posicoes = list(range(len(IMPLS)))
    for i, (nome, cor, hachura, vals) in enumerate(series):
        xs = [p + (i - 1.5) * largura for p in posicoes]
        if hachura is None:
            barras = ax.bar(xs, vals, largura, color=cor, label=nome)
        else:
            barras = ax.bar(xs, vals, largura, color=cor, hatch=hachura, edgecolor="white", linewidth=0, label=nome)
        for b, x in zip(barras, vals):
            ax.text(b.get_x() + b.get_width() / 2, x * 1.08, "%dk" % round(x / 1000), ha="center", va="bottom", fontsize=6.5)
    ax.set_yscale("log")
    ax.set_xticks(posicoes)
    ax.set_xticklabels([r for r, _ in IMPLS])
    ax.set_ylabel("Ciclos (cifrar 16 B, escala log)")
    estilo(ax)
    ax.legend(loc="lower center", bbox_to_anchor=(0.5, 1.0), ncol=2, frameon=False)
    salvar(fig, "fig_memoria_cache")


def main():
    os.makedirs(SAIDA, exist_ok=True)
    fig_cpb_tamanho()
    fig_memoria_cache()


if __name__ == "__main__":
    main()
