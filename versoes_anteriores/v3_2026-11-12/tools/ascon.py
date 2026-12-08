import argparse
import csv
import datetime
import os
import subprocess
import sys

PROJETO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RESULTADOS = os.path.join(PROJETO, "resultados")
sys.path.insert(0, os.path.join(PROJETO, "tools"))

DESCRICOES = {
    "ref": "versao de referencia (clara e portavel), codigo na flash",
    "opt32": "otimizada para 32 bits, codigo na flash",
    "opt64": "otimizada para 64 bits, codigo na flash",
    "esp32opt": "escrita para o ESP32, codigo na flash",
    "ref_iram": "referencia, codigo na IRAM (sem cache)",
    "opt32_iram": "otimizada 32 bits, codigo na IRAM",
    "opt64_iram": "otimizada 64 bits, codigo na IRAM",
    "esp32opt_iram": "escrita para o ESP32, codigo na IRAM",
    "esp32opt_160mhz": "escrita para o ESP32, clock de 160 MHz",
    "esp32opt_80mhz": "escrita para o ESP32, clock de 80 MHz",
    "opt64_160mhz": "otimizada 64 bits, clock de 160 MHz",
    "opt64_80mhz": "otimizada 64 bits, clock de 80 MHz",
    "ref_pad1k": "referencia com 1 KB de enchimento (teste de layout)",
    "ref_pad4k": "referencia com 4 KB de enchimento (teste de layout)",
    "ref_pad8k": "referencia com 8 KB de enchimento (teste de layout)",
    "ref_pad16k": "referencia com 16 KB de enchimento (controle do layout)",
}


def envs_do_projeto():
    envs = []
    with open(os.path.join(PROJETO, "platformio.ini"), encoding="utf-8") as f:
        for linha in f:
            linha = linha.strip()
            if linha.startswith("[env:") and linha.endswith("]"):
                envs.append(linha[5:-1])
    return envs


def br(x, casas):
    texto = format(x, ",.%df" % casas)
    return texto.replace(",", "_").replace(".", ",").replace("_", ".")


def achar_porta(porta):
    if porta:
        return porta
    try:
        from serial.tools import list_ports
    except ImportError:
        return None
    candidatas = []
    for p in list_ports.comports():
        if p.vid == 0x10C4 and p.pid == 0xEA60:
            candidatas.append(p.device)
    if len(candidatas) == 1:
        return candidatas[0]
    return None


def rodadas():
    if not os.path.isdir(RESULTADOS):
        return []
    lista = []
    for nome in os.listdir(RESULTADOS):
        caminho = os.path.join(RESULTADOS, nome)
        if os.path.isdir(caminho) and nome != "figuras":
            lista.append(nome)
    lista.sort(key=lambda n: os.path.getmtime(os.path.join(RESULTADOS, n)))
    return lista


def ler_csv(caminho):
    if not os.path.isfile(caminho):
        return []
    validas = []
    with open(caminho, encoding="utf-8", errors="replace") as f:
        for r in csv.DictReader(f):
            if linha_valida(r):
                validas.append(r)
    return validas


def linha_valida(r):
    for campo in ("op", "msg_bytes", "n", "min_cycles", "median_cycles", "us_per_op", "cycles_per_byte", "MB_per_s"):
        valor = r.get(campo)
        if valor is None or valor == "":
            return False
    try:
        int(r["msg_bytes"])
        int(r["min_cycles"])
        int(r["median_cycles"])
        float(r["cycles_per_byte"])
    except ValueError:
        return False
    return r["op"] in ("enc", "dec", "nada")


def localizar(env, rodada, frio):
    sufixo = ""
    if frio:
        sufixo = "_frio"
    if rodada:
        caminho = os.path.join(RESULTADOS, rodada, env + sufixo + ".csv")
        return rodada, ler_csv(caminho)
    for nome in reversed(rodadas()):
        caminho = os.path.join(RESULTADOS, nome, env + sufixo + ".csv")
        linhas = ler_csv(caminho)
        if linhas:
            return nome, linhas
    return None, []


def imprimir_tabela(env, rodada, linhas, tamanho, op):
    if not linhas:
        print("Sem dados para %s." % env)
        return
    r0 = linhas[0]
    print("\n%s  (rodada: %s)" % (env, rodada))
    print("  %s" % DESCRICOES.get(env, ""))
    print("  memoria=%s  clock=%s MHz  n=%s repeticoes" % (r0["memoria_codigo"], r0["cpu_mhz_medido"], r0["n"]))
    print("  %-5s %6s %12s %12s %10s %12s %8s" % ("op", "bytes", "min_ciclos", "mediana", "us", "ciclos/byte", "MB/s"))
    for r in linhas:
        if tamanho is not None and int(r["msg_bytes"]) != tamanho:
            continue
        if op and r["op"] != op:
            continue
        cpb = "-"
        if float(r["cycles_per_byte"]) > 0:
            cpb = br(float(r["cycles_per_byte"]), 1)
        print("  %-5s %6s %12s %12s %10s %12s %8s" % (
            r["op"], r["msg_bytes"], br(int(r["min_cycles"]), 0), br(int(r["median_cycles"]), 0),
            br(float(r["us_per_op"]), 2), cpb, br(float(r["MB_per_s"]), 2)))


def cmd_listar(args):
    print("Ambientes disponiveis (platformio.ini):")
    for env in envs_do_projeto():
        print("  %-17s %s" % (env, DESCRICOES.get(env, "")))


def cmd_porta(args):
    porta = achar_porta(None)
    if porta:
        print("ESP32 encontrada em %s" % porta)
        return
    print("Nao achei a ESP32 automaticamente. Portas vistas:")
    try:
        from serial.tools import list_ports
        for p in list_ports.comports():
            print("  %s  %s" % (p.device, p.description))
    except ImportError:
        print("  (pyserial ausente; rode pelo ascon.cmd)")


def cmd_rodar(args):
    import rodar_todos
    porta = achar_porta(args.porta)
    if not porta:
        print("Porta nao encontrada. Use --porta COMx (veja: ascon porta).")
        return 1
    validos = envs_do_projeto()
    for env in args.envs:
        if env not in validos:
            print("Ambiente desconhecido: %s (veja: ascon listar)" % env)
            return 1
    rodada = args.rodada
    if not rodada:
        rodada = "avulso_" + datetime.date.today().isoformat()
    rodar_todos.RESULTADOS = os.path.join(RESULTADOS, rodada)
    os.makedirs(rodar_todos.RESULTADOS, exist_ok=True)
    print("Porta %s, rodada %s" % (porta, rodada))
    for env in args.envs:
        if not rodar_todos.gravar(env, porta):
            continue
        rodar_todos.capturar(env, porta, args.timeout)
        _, linhas = localizar(env, rodada, False)
        imprimir_tabela(env, rodada, linhas, args.tamanho, None)
    rodar_todos.juntar(args.envs)
    rodar_todos.juntar(args.envs, "_frio", "todos_frio.csv")
    return 0


def cmd_ver(args):
    rodada, linhas = localizar(args.env, args.rodada, args.frio)
    if args.frio:
        print("(cache frio)")
    imprimir_tabela(args.env, rodada, linhas, args.tamanho, args.op)


def cmd_comparar(args):
    ra, la = localizar(args.a, args.rodada, args.frio)
    rb, lb = localizar(args.b, args.rodada, args.frio)
    if not la or not lb:
        print("Faltam dados de %s ou %s." % (args.a, args.b))
        return 1
    ib = {(r["op"], r["msg_bytes"]): r for r in lb}
    print("\n%s (rodada %s)  x  %s (rodada %s)" % (args.a, ra, args.b, rb))
    if args.frio:
        print("(cache frio, mediana)")
    campo = "min_cycles"
    if args.frio:
        campo = "median_cycles"
    print("  %-5s %6s %12s %12s %10s %8s" % ("op", "bytes", args.a, args.b, "diferenca", "razao"))
    for r in la:
        k = (r["op"], r["msg_bytes"])
        if k not in ib:
            continue
        if args.tamanho is not None and int(r["msg_bytes"]) != args.tamanho:
            continue
        a = int(r[campo])
        b = int(ib[k][campo])
        razao = "-"
        if b > 0:
            razao = br(a / b, 2)
        print("  %-5s %6s %12s %12s %10s %8s" % (r["op"], r["msg_bytes"], br(a, 0), br(b, 0), br(a - b, 0), razao))
    return 0


def cmd_rodadas(args):
    lista = rodadas()
    if not lista:
        print("Nenhuma rodada em resultados/.")
        return
    for nome in lista:
        pasta = os.path.join(RESULTADOS, nome)
        envs = sorted(f[:-4] for f in os.listdir(pasta) if f.endswith(".csv") and not f.endswith("_frio.csv")
                      and f not in ("todos.csv", "repetibilidade.csv"))
        frio = any(f.endswith("_frio.csv") for f in os.listdir(pasta))
        extra = ""
        if frio:
            extra = " (+ cache frio)"
        print("  %-24s %2d ambientes%s: %s" % (nome, len(envs), extra, " ".join(envs)))


def cmd_repetir(args):
    import analisar
    analisar.repetibilidade(os.path.join(RESULTADOS, args.a), os.path.join(RESULTADOS, args.b))


def cmd_graficos(args):
    try:
        import matplotlib
    except ImportError:
        print("Falta o matplotlib. Instale uma vez com:")
        print("  ascon instalar-graficos")
        return 1
    import analisar
    argv = ["analisar.py"]
    if args.rodada:
        argv += ["--rodada", args.rodada]
    sys.argv = argv
    return analisar.main()


def cmd_instalar_graficos(args):
    return subprocess.call([sys.executable, "-m", "pip", "install", "matplotlib"])


def cmd_monitor(args):
    porta = achar_porta(args.porta)
    if not porta:
        print("Porta nao encontrada. Use --porta COMx.")
        return 1
    return subprocess.call([sys.executable, "-m", "platformio", "device", "monitor", "--port", porta,
                            "--baud", "115200"], cwd=PROJETO)


def main():
    ap = argparse.ArgumentParser(prog="ascon", description="Bancada ASCON no ESP32: gravar, medir e consultar resultados.")
    sub = ap.add_subparsers(dest="comando")

    s = sub.add_parser("listar", help="mostra os ambientes de medicao")
    s.set_defaults(func=cmd_listar)

    s = sub.add_parser("porta", help="procura a ESP32 nas portas USB")
    s.set_defaults(func=cmd_porta)

    s = sub.add_parser("rodar", help="compila, grava e mede um ou mais ambientes")
    s.add_argument("envs", nargs="+", help="ex.: ref ref_iram")
    s.add_argument("--tamanho", type=int, default=None, help="mostra so esse tamanho de mensagem no fim")
    s.add_argument("--rodada", default="", help="pasta em resultados/ (padrao: avulso_DATA)")
    s.add_argument("--porta", default="", help="ex.: COM6 (padrao: deteccao automatica)")
    s.add_argument("--timeout", type=int, default=240)
    s.set_defaults(func=cmd_rodar)

    s = sub.add_parser("ver", help="mostra os resultados de um ambiente")
    s.add_argument("env")
    s.add_argument("tamanho", nargs="?", type=int, default=None, help="ex.: 1024")
    s.add_argument("--op", choices=["enc", "dec", "nada"], default=None)
    s.add_argument("--frio", action="store_true", help="resultados com cache frio")
    s.add_argument("--rodada", default="", help="padrao: a rodada mais recente que tem esse ambiente")
    s.set_defaults(func=cmd_ver)

    s = sub.add_parser("comparar", help="compara dois ambientes lado a lado")
    s.add_argument("a")
    s.add_argument("b")
    s.add_argument("tamanho", nargs="?", type=int, default=None)
    s.add_argument("--frio", action="store_true")
    s.add_argument("--rodada", default="")
    s.set_defaults(func=cmd_comparar)

    s = sub.add_parser("rodadas", help="lista as rodadas salvas")
    s.set_defaults(func=cmd_rodadas)

    s = sub.add_parser("repetir", help="compara duas rodadas (repetibilidade)")
    s.add_argument("a")
    s.add_argument("b")
    s.set_defaults(func=cmd_repetir)

    s = sub.add_parser("graficos", help="gera as figuras em resultados/<rodada>/figuras")
    s.add_argument("--rodada", default="")
    s.set_defaults(func=cmd_graficos)

    s = sub.add_parser("instalar-graficos", help="instala o matplotlib no Python do PlatformIO")
    s.set_defaults(func=cmd_instalar_graficos)

    s = sub.add_parser("monitor", help="abre o monitor serial da placa")
    s.add_argument("--porta", default="")
    s.set_defaults(func=cmd_monitor)

    args = ap.parse_args()
    if not args.comando:
        ap.print_help()
        return 0
    resultado = args.func(args)
    if resultado is None:
        return 0
    return resultado


if __name__ == "__main__":
    sys.exit(main())
