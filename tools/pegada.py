import os
import struct
import sys

PROJETO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

FUNCOES_ASCON = {
    "crypto_aead_encrypt", "crypto_aead_decrypt", "P12", "P8", "P6", "P",
    "ascon_aead_encrypt", "ascon_aead_decrypt", "ascon_core", "ascon_duplex",
}

CAMINHO_ENC = {
    "ref": ["crypto_aead_encrypt", "P12", "P8"],
    "opt32": ["crypto_aead_encrypt", "ascon_aead_encrypt"],
    "opt64": ["crypto_aead_encrypt", "ascon_aead_encrypt"],
    "esp32": ["crypto_aead_encrypt", "ascon_core", "ascon_duplex", "P"],
}


def ler_simbolos(caminho):
    with open(caminho, "rb") as f:
        dados = f.read()
    if dados[:4] != b"\x7fELF" or dados[4] != 1:
        raise ValueError("ELF de 32 bits esperado")
    e_shoff = struct.unpack_from("<I", dados, 0x20)[0]
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", dados, 0x2E)
    secoes = []
    for i in range(e_shnum):
        base = e_shoff + i * e_shentsize
        nome, tipo, flags, addr, offset, tamanho, link, info, align, entsize = struct.unpack_from("<10I", dados, base)
        secoes.append({"nome_off": nome, "tipo": tipo, "addr": addr, "offset": offset, "tamanho": tamanho,
                       "link": link, "entsize": entsize})
    shstr = secoes[e_shstrndx]
    for s in secoes:
        fim = dados.index(b"\x00", shstr["offset"] + s["nome_off"])
        s["nome"] = dados[shstr["offset"] + s["nome_off"]:fim].decode()
    simbolos = []
    for s in secoes:
        if s["tipo"] != 2:
            continue
        strtab = secoes[s["link"]]
        for i in range(s["tamanho"] // s["entsize"]):
            nome, valor, tamanho, info, outro, shndx = struct.unpack_from("<IIIBBH", dados, s["offset"] + i * s["entsize"])
            fim = dados.index(b"\x00", strtab["offset"] + nome)
            texto = dados[strtab["offset"] + nome:fim].decode(errors="replace")
            secao = ""
            if shndx < len(secoes):
                secao = secoes[shndx]["nome"]
            simbolos.append({"nome": texto, "endereco": valor, "tamanho": tamanho, "tipo": info & 0xF, "secao": secao})
    return simbolos, secoes


def regiao(endereco):
    if 0x40080000 <= endereco < 0x400A0000:
        return "iram"
    if 0x400D0000 <= endereco < 0x40400000:
        return "flash"
    return "outra"


def pegada(caminho_elf, impl):
    simbolos, secoes = ler_simbolos(caminho_elf)
    funcoes = {}
    for s in simbolos:
        if s["tipo"] == 2 and s["nome"] in FUNCOES_ASCON and s["tamanho"] > 0:
            funcoes[s["nome"]] = s
    total = sum(s["tamanho"] for s in funcoes.values())
    caminho = sum(funcoes[n]["tamanho"] for n in CAMINHO_ENC.get(impl, []) if n in funcoes)
    regioes = sorted(set(regiao(s["endereco"]) for s in funcoes.values()))
    tamanhos = {}
    for s in secoes:
        tamanhos[s["nome"]] = s["tamanho"]
    flash_txt = tamanhos.get(".flash.text", 0)
    flash_ro = tamanhos.get(".flash.rodata", 0)
    iram = tamanhos.get(".iram0.text", 0) + tamanhos.get(".iram0.vectors", 0)
    dram = tamanhos.get(".dram0.data", 0) + tamanhos.get(".dram0.bss", 0)
    return {
        "funcoes": funcoes,
        "total": total,
        "caminho_enc": caminho,
        "regioes": regioes,
        "flash_text": flash_txt,
        "flash_rodata": flash_ro,
        "iram": iram,
        "dram": dram,
    }


def impl_do_env(env):
    nome = env.split("_")[0]
    if nome == "esp32opt":
        return "esp32"
    return nome


def main(envs):
    for env in envs:
        elf = os.path.join(PROJETO, ".pio", "build", env, "firmware.elf")
        if not os.path.isfile(elf):
            print("%s: sem firmware.elf (compile antes: pio run -e %s)" % (env, env))
            continue
        p = pegada(elf, impl_do_env(env))
        print("\n%s  (%s)" % (env, elf))
        print("  codigo do ASCON: %d bytes em %s (caminho da cifracao: %d bytes)" % (
            p["total"], "+".join(p["regioes"]), p["caminho_enc"]))
        for nome in sorted(p["funcoes"]):
            s = p["funcoes"][nome]
            print("    %-22s %6d bytes  %s  0x%08x" % (nome, s["tamanho"], regiao(s["endereco"]), s["endereco"]))
        print("  firmware inteiro: flash texto %d, flash dados const. %d, IRAM %d, DRAM estatica %d bytes" % (
            p["flash_text"], p["flash_rodata"], p["iram"], p["dram"]))


if __name__ == "__main__":
    main(sys.argv[1:])
