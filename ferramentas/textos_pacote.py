#!/usr/bin/env python3
"""Lê e reconstrói o pacote de textos do Pokémon Stadium US 1.0 (ROM 0x783760, 46 arquivos).

    textos_pacote.py extrair <rom.z64> <textos.tsv>
    textos_pacote.py montar  <rom.z64> <textos.tsv> <pacote.bin>

Pacote: u32 0, u32 0, u32 tamanho total, u32 nº de arquivos; depois, por arquivo, u32 offset (do início do pacote),
u32 tamanho, 8 bytes zero. Arquivo de texto: u32 nº de strings, u32 offset de cada uma (do início do arquivo), e as
strings Latin-1 terminadas em zero (0x0A quebra a linha). Arquivo que não tem essa forma vai inteiro, como está.

TSV: arquivo, índice, original, tradução (vazia = mantém o original). \\n no lugar da quebra de linha.
Alinhamento: cada arquivo começa em múltiplo de 16, como no original.
"""
import sys

BASE = 0x783760


def u32(b, o):
    return int.from_bytes(b[o:o + 4], 'big')


def arquivos(rom):
    n = u32(rom, BASE + 12)
    for i in range(n):
        e = BASE + 16 + i * 16
        off, tam = u32(rom, e), u32(rom, e + 4)
        yield i, rom[BASE + off:BASE + off + tam]


def strings(dados):
    """As strings do arquivo, ou None se ele não é uma tabela de textos."""
    if len(dados) < 8:
        return None
    n = u32(dados, 0)
    if n == 0 or 4 + 4 * n > len(dados):
        return None
    offs = [u32(dados, 4 + 4 * k) for k in range(n)]
    # O original tem os offsets em ordem; a tradução da Nintendo BR reordena e reaproveita strings, então basta cada
    # offset cair depois da tabela e dentro do arquivo.
    if min(offs) < 4 + 4 * n or max(offs) >= len(dados):
        return None
    saida = []
    for o in offs:
        fim = dados.find(0, o)
        if fim < 0:  # a tradução da Nintendo BR deixa a última string sem o zero, colada no fim do arquivo
            fim = len(dados)
            while fim > o and dados[fim - 1] == 0xFF:
                fim -= 1
        saida.append(dados[o:fim])
    return saida


def esc(b):
    return b.decode('latin-1').replace('\\', '\\\\').replace('\n', '\\n').replace('\t', '\\t')


# O PT-BR não usa ä ö Ä Ö; fonte_ptbr.py redesenha esses glifos como ã õ Ã Õ, e o texto grava ã no código de ä etc.
TIL = str.maketrans({'ã': 'ä', 'õ': 'ö', 'Ã': 'Ä', 'Õ': 'Ö'})


def desesc(t):
    return t.translate(TIL).replace('\\n', '\n').replace('\\t', '\t').replace('\\\\', '\\').encode('latin-1')


def extrair(rom, saida):
    with open(saida, 'w', encoding='utf-8') as f:
        f.write('arquivo\tindice\toriginal\ttraducao\n')
        total = 0
        for i, dados in arquivos(rom):
            ss = strings(dados)
            if ss is None:
                continue
            for k, s in enumerate(ss):
                f.write(f'{i}\t{k}\t{esc(s)}\t\n')
                total += 1
    print(f'{total} strings -> {saida}')


def montar(rom, tsv, saida):
    trad = {}
    for linha in open(tsv, encoding='utf-8').read().splitlines()[1:]:
        arq, idx, orig, tr = (linha.split('\t') + ['', '', '', ''])[:4]
        if tr:
            trad[(int(arq), int(idx))] = desesc(tr)
    lista = list(arquivos(rom))
    corpos = []
    for i, dados in lista:
        ss = strings(dados)
        if ss is None:
            corpos.append(dados)
            continue
        ss = [trad.get((i, k), s) for k, s in enumerate(ss)]
        cab = 4 + 4 * len(ss)
        offs, corpo, pos = [], bytearray(), cab
        for s in ss:
            offs.append(pos)
            corpo += s + b'\0'
            pos += len(s) + 1
        novo = len(ss).to_bytes(4, 'big') + b''.join(o.to_bytes(4, 'big') for o in offs) + corpo
        novo += b'\xff' * (-len(novo) % 16)  # o tamanho já conta o preenchimento até 16, que no original é 0xFF
        corpos.append(bytes(novo))
    n = len(lista)
    pos = 16 + 16 * n
    tabela, dados = bytearray(), bytearray()
    for c in corpos:
        pos_al = pos + (-pos % 16)
        dados += b'\0' * (pos_al - pos)
        tabela += pos_al.to_bytes(4, 'big') + len(c).to_bytes(4, 'big') + b'\0' * 8
        dados += c
        pos = pos_al + len(c)
    total = pos + (-pos % 16)
    dados += b'\0' * (total - pos)
    pacote = bytes(8) + total.to_bytes(4, 'big') + n.to_bytes(4, 'big') + tabela + dados
    open(saida, 'wb').write(pacote)
    print(f'{len(trad)} traduções, pacote de {len(pacote)} bytes (original 0x{u32(rom, BASE + 8):X}) -> {saida}')


if __name__ == '__main__':
    rom = open(sys.argv[2], 'rb').read()
    if sys.argv[1] == 'extrair':
        extrair(rom, sys.argv[3])
    else:
        montar(rom, sys.argv[3], sys.argv[4])
