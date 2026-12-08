import argparse
import csv
import datetime
import os
import subprocess
import sys
import time

try:
    import serial
except ImportError:
    print("pyserial nao encontrado. Rode este script com o Python do PlatformIO:")
    print('  & "$env:USERPROFILE\\.platformio\\penv\\Scripts\\python.exe" tools\\rodar_todos.py --porta COM6')
    sys.exit(1)

PROJETO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RESULTADOS = os.path.join(PROJETO, "resultados")

ENVS_PADRAO = [
    "ref", "opt32", "opt64", "esp32opt",
    "ref_iram", "opt32_iram", "opt64_iram", "esp32opt_iram",
    "ref_pad1k", "ref_pad4k", "ref_pad8k", "ref_pad16k",
]


def gravar(env, porta):
    cmd = [sys.executable, "-m", "platformio", "run", "-e", env, "-t", "upload", "--upload-port", porta]
    print("\n[%s] compilando e gravando..." % env)
    r = subprocess.run(cmd, cwd=PROJETO)
    if r.returncode != 0:
        print("[%s] falhou na compilacao ou gravacao" % env)
        return False
    return True


def reiniciar_placa(ser):
    try:
        ser.dtr = False
        ser.rts = True
        time.sleep(0.1)
        ser.rts = False
    except OSError:
        print("  (porta sem controle de reset; aperte o botao EN da placa)")


def capturar(env, porta, timeout_s):
    ser = serial.Serial()
    ser.port = porta
    ser.baudrate = 115200
    ser.timeout = 1
    ser.dtr = False
    ser.rts = False
    ser.open()
    reiniciar_placa(ser)

    linhas = []
    csv_linhas = []
    frio_linhas = []
    dentro = None
    inicio = time.time()
    falhou = False
    while time.time() - inicio < timeout_s:
        bruto = ser.readline()
        if not bruto:
            continue
        linha = bruto.decode("utf-8", errors="replace").rstrip()
        linhas.append(linha)
        print("  " + linha)
        if "SELF-TEST FALHOU" in linha or "Guru Meditation" in linha:
            falhou = True
            break
        if linha.startswith(">>>CSV"):
            dentro = csv_linhas
            continue
        if linha.startswith(">>>FRIO"):
            dentro = frio_linhas
            continue
        if linha.startswith("<<<CSV") or linha.startswith("<<<FRIO"):
            dentro = None
            continue
        if linha.startswith("fim."):
            break
        if dentro is not None:
            dentro.append(linha)
    ser.close()

    with open(os.path.join(RESULTADOS, "%s.log" % env), "w", encoding="utf-8") as f:
        f.write("\n".join(linhas) + "\n")

    if falhou or not csv_linhas:
        print("[%s] sem CSV valido (veja resultados/%s.log)" % (env, env))
        return None

    with open(os.path.join(RESULTADOS, "%s.csv" % env), "w", encoding="utf-8", newline="") as f:
        f.write("\n".join(csv_linhas) + "\n")
    print("[%s] salvo em %s" % (env, os.path.join(RESULTADOS, env + ".csv")))
    if frio_linhas:
        with open(os.path.join(RESULTADOS, "%s_frio.csv" % env), "w", encoding="utf-8", newline="") as f:
            f.write("\n".join(frio_linhas) + "\n")
        print("[%s] cache frio salvo em %s" % (env, os.path.join(RESULTADOS, env + "_frio.csv")))
    return csv_linhas


def juntar(envs, sufixo="", destino="todos.csv"):
    cabecalho = None
    linhas = []
    for env in envs:
        caminho = os.path.join(RESULTADOS, "%s%s.csv" % (env, sufixo))
        if not os.path.isfile(caminho):
            continue
        with open(caminho, encoding="utf-8") as f:
            leitor = list(csv.reader(f))
        if not leitor:
            continue
        if cabecalho is None:
            cabecalho = ["env"] + leitor[0]
        for row in leitor[1:]:
            linhas.append([env] + row)
    if cabecalho is None:
        return
    with open(os.path.join(RESULTADOS, destino), "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f)
        w.writerow(cabecalho)
        w.writerows(linhas)
    print("\nTabela combinada: %s (%d linhas)" % (os.path.join(RESULTADOS, destino), len(linhas)))


def main():
    ap = argparse.ArgumentParser(description="Grava cada ambiente no ESP32 e salva os CSVs.")
    ap.add_argument("--porta", required=True, help="porta serial, ex.: COM6")
    ap.add_argument("--envs", nargs="*", default=ENVS_PADRAO, help="ambientes a rodar")
    ap.add_argument("--timeout", type=int, default=180, help="segundos de espera por ambiente")
    ap.add_argument("--saida", default="", help="subpasta de resultados/ para esta rodada, ex.: rodada2")
    args = ap.parse_args()

    global RESULTADOS
    if args.saida:
        RESULTADOS = os.path.join(PROJETO, "resultados", args.saida)
    os.makedirs(RESULTADOS, exist_ok=True)
    inicio = datetime.datetime.now()
    ok = []
    for env in args.envs:
        if not gravar(env, args.porta):
            continue
        time.sleep(1)
        if capturar(env, args.porta, args.timeout) is not None:
            ok.append(env)

    juntar(args.envs)
    juntar(args.envs, "_frio", "todos_frio.csv")
    duracao = datetime.datetime.now() - inicio
    print("\nConcluidos: %d de %d ambientes em %s" % (len(ok), len(args.envs), str(duracao).split(".")[0]))
    faltando = [e for e in args.envs if e not in ok]
    if faltando:
        print("Sem resultado: " + ", ".join(faltando))


if __name__ == "__main__":
    main()
