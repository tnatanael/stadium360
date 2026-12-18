#!/usr/bin/env python3
"""Inventário dos textos do Pokémon Stadium (US 1.0) para a tradução PT-BR.

    textos_inventario.py <rom.z64> <saida.tsv>

Varre a ROM em claro e cada bloco comprimido (PERS-SZP = cabeçalho + Yay0, e Yay0 solto) atrás de strings Latin-1
terminadas em zero (o jogo usa 0x0A para quebrar linha e 0xE9 para o é de POKéMON). Cada linha do TSV:
    origem  offset  bytes  texto
origem é "rom" (offset na ROM) ou "szp@<offset do bloco>" / "yay0@<offset>" (offset dentro do bloco descomprimido).
O texto sai com \\n no lugar da quebra. Heurística: ≥ 3 letras, ≥ 70% de letras/espaço/pontuação comum.
"""
import re
import sys


def yay0(dados, ini):
    """Descomprime um Yay0 que começa em dados[ini] (magic 'Yay0')."""
    tam = int.from_bytes(dados[ini + 4:ini + 8], 'big')
    links = ini + int.from_bytes(dados[ini + 8:ini + 12], 'big')
    bytes_ = ini + int.from_bytes(dados[ini + 12:ini + 16], 'big')
    mascara = ini + 16
    saida = bytearray()
    bits, nbits = 0, 0
    while len(saida) < tam:
        if nbits == 0:
            bits = int.from_bytes(dados[mascara:mascara + 4], 'big')
            mascara += 4
            nbits = 32
        if bits & 0x80000000:
            saida.append(dados[bytes_])
            bytes_ += 1
        else:
            par = int.from_bytes(dados[links:links + 2], 'big')
            links += 2
            dist = (par & 0xFFF) + 1
            n = par >> 12
            if n == 0:
                n = dados[bytes_] + 0x12
                bytes_ += 1
            else:
                n += 2
            for _ in range(n):
                saida.append(saida[-dist])
        bits = (bits << 1) & 0xFFFFFFFF
        nbits -= 1
    return bytes(saida)


PERMITIDO = set(range(0x20, 0x7F)) | {0x0A} | set(range(0xC0, 0x100))
LETRA = re.compile(rb'[A-Za-z\xc0-\xff]')
PALAVRA = re.compile(rb'[A-Za-z]{3,}')


def strings(buf):
    """(offset, bytes) de cada candidata a texto em buf."""
    i, n = 0, len(buf)
    while i < n:
        j = i
        while j < n and buf[j] in PERMITIDO:
            j += 1
        if j < n and buf[j] == 0 and j - i >= 3:
            s = buf[i:j]
            ascii_letras = sum(1 for c in s if 0x41 <= c <= 0x5A or 0x61 <= c <= 0x7A)
            altos = sum(1 for c in s if c >= 0xC0)
            comum = sum(1 for c in s if c in b' .,!?\'-:\n' or 0x41 <= c <= 0x5A or 0x61 <= c <= 0x7A or c >= 0xC0)
            if (ascii_letras >= 0.6 * len(s) - s.count(b' ') - s.count(b'\n') and altos <= 2
                    and comum >= 0.85 * len(s) and PALAVRA.search(s) and not s.startswith(b'  ')):
                yield i, s
        i = j + 1


def main():
    rom = open(sys.argv[1], 'rb').read()
    linhas = []
    for off, s in strings(rom):
        linhas.append(('rom', off, s))
    blocos = 0
    for m in re.finditer(rb'PERS-SZP|Yay0', rom):
        ini = m.start()
        try:
            if m.group() == b'PERS-SZP':
                cab = int.from_bytes(rom[ini + 8:ini + 12], 'big')
                if rom[ini + cab:ini + cab + 4] != b'Yay0':
                    continue
                dados, origem = yay0(rom, ini + cab), f'szp@{ini:X}'
            else:
                # Yay0 que é o miolo de um PERS-SZP já foi lido acima.
                if any(rom[k:k + 8] == b'PERS-SZP' for k in range(max(0, ini - 64), ini)):
                    continue
                dados, origem = yay0(rom, ini), f'yay0@{ini:X}'
        except (IndexError, ValueError):
            continue
        blocos += 1
        for off, s in strings(dados):
            linhas.append((origem, off, s))
    with open(sys.argv[2], 'w', encoding='utf-8') as f:
        f.write('origem\toffset\tbytes\ttexto\n')
        for origem, off, s in linhas:
            texto = s.decode('latin-1').replace('\n', '\\n')
            f.write(f'{origem}\t{off:X}\t{len(s)}\t{texto}\n')
    print(f'{len(linhas)} strings ({blocos} blocos comprimidos lidos) -> {sys.argv[2]}')


if __name__ == '__main__':
    main()
