#!/usr/bin/env python3
"""Fontes do Pokémon Stadium US 1.0 com ã, õ, Ã e Õ para o PT-BR.

    fonte_ptbr.py <rom.z64> <fontes_ptbr.bin> [folha.png]

O pacote de fontes (ROM 0x3BA190, 6 arquivos PERS-SZP = cabeçalho de 0x18 + Yay0) tem, em cada fonte, 0x90 bytes de
larguras e 145 glifos I8. Elas já trazem os acentos europeus, menos o til. O PT-BR não usa ä ö Ä Ö, então esses quatro
glifos viram ã õ Ã Õ: o circunflexo de â/ô/Â/Ô sai (pixels em que diferem de a/o/A/O) e entra o til do ñ/Ñ (pixels em
que diferem de n/N). textos_pacote.py grava ã como ä (0xE4), õ como ö (0xF6), Ã como Ä (0xC4) e Õ como Ö (0xD6).
Sai um pacote de fontes completo, que o port põe depois da ROM no lugar do original (extras.c).
"""
import sys

sys.path.insert(0, __import__('os').path.dirname(__file__))
from textos_inventario import yay0  # noqa: E402

BASE = 0x3BA190
GEOMETRIA = [(16, 10), (16, 12), (16, 16), (24, 20), (24, 24), (32, 32)]
G = {'a': 0x45, 'o': 0x53, 'n': 0x52, 'A': 0x1A, 'O': 0x28, 'N': 0x27,
     'â': 0x74, 'ô': 0x7A, 'Â': 0x68, 'Ô': 0x6E, 'ñ': 0x88, 'Ñ': 0x81,
     'ä': 0x62, 'ö': 0x63, 'Ä': 0x5F, 'Ö': 0x60}
NOVOS = [('ã', 'ä', 'â', 'a', 'ñ', 'n'), ('õ', 'ö', 'ô', 'o', 'ñ', 'n'),
         ('Ã', 'Ä', 'Â', 'A', 'Ñ', 'N'), ('Õ', 'Ö', 'Ô', 'O', 'Ñ', 'N')]


def u32(b, o):
    return int.from_bytes(b[o:o + 4], 'big')


def comprimir_yay0(dados):
    """Yay0 guloso (janela de 4096, cópias de 3 a 273 bytes), com cadeias por prefixo de 3 bytes."""
    n = len(dados)
    mascaras, links, literais = [], bytearray(), bytearray()
    bits, nbits = 0, 0
    cadeias = {}
    i = 0

    def bit(b):
        nonlocal bits, nbits
        bits = (bits << 1) | b
        nbits += 1
        if nbits == 32:
            mascaras.append(bits)
            bits, nbits = 0, 0

    def registrar(p):
        if p + 3 <= n:
            cadeias.setdefault(dados[p:p + 3], []).append(p)

    while i < n:
        melhor, dist = 0, 0
        if i + 3 <= n:
            for p in reversed(cadeias.get(dados[i:i + 3], [])[-64:]):
                d = i - p
                if d > 4096:
                    break
                k = 3
                limite = min(273, n - i)
                while k < limite and dados[p + k] == dados[i + k]:
                    k += 1
                if k > melhor:
                    melhor, dist = k, d
                    if k == limite:
                        break
        if melhor >= 3:
            bit(0)
            if melhor >= 0x12:
                links += (((dist - 1) & 0xFFF)).to_bytes(2, 'big')
                literais.append(melhor - 0x12)
            else:
                links += ((((melhor - 2) << 12) | ((dist - 1) & 0xFFF))).to_bytes(2, 'big')
            for p in range(i, i + melhor):
                registrar(p)
            i += melhor
        else:
            bit(1)
            literais.append(dados[i])
            registrar(i)
            i += 1
    if nbits:
        mascaras.append(bits << (32 - nbits))
    corpo_mascaras = b''.join(m.to_bytes(4, 'big') for m in mascaras)
    links_off = 16 + len(corpo_mascaras)
    dados_off = links_off + len(links)
    return b'Yay0' + n.to_bytes(4, 'big') + links_off.to_bytes(4, 'big') + dados_off.to_bytes(4, 'big') + \
        corpo_mascaras + bytes(links) + bytes(literais)


def glifo(fonte, W, H, g):
    b = 0x90 + g * W * H
    return bytearray(fonte[b:b + W * H])


def blocos_de_traco(x, W, H):
    """Blocos de linhas com traço (intensidade e alfa altos). Os glifos são IA: intensidade no nibble alto, alfa no
    baixo, e a letra tem um contorno escuro opaco em volta, que por isso não conta."""
    traco = [any((v >> 4) >= 0xA and (v & 0xF) >= 8 for v in x[y * W:(y + 1) * W]) for y in range(H)]
    blocos, y = [], 0
    while y < H:
        if traco[y]:
            ini = y
            while y < H and traco[y]:
                y += 1
            blocos.append((ini, y))
        else:
            y += 1
    return blocos


def inicio_do_corpo(x, W, H):
    """Linha em que começa o traço do corpo: o 2º bloco, se o acento é separado; senão None."""
    b = blocos_de_traco(x, W, H)
    return b[1][0] if len(b) >= 2 else None


def novo_glifo(fonte, W, H, novo):
    """ã/õ: corpo de a/o e til do ñ. Ã/Õ: corpo achatado de Â/Ô e til do Ñ. O corte fica uma linha acima do início
    do traço do corpo (a linha do contorno); o til do ñ/Ñ desce ou sobe para ficar logo acima do corpo."""
    if novo in 'ãõ':
        til = glifo(fonte, W, H, G['ñ'])
        corpo = glifo(fonte, W, H, G['a' if novo == 'ã' else 'o'])
        inicio = blocos_de_traco(corpo, W, H)[0][0]
    else:
        til = glifo(fonte, W, H, G['Ñ'])
        corpo = glifo(fonte, W, H, G['Â' if novo == 'Ã' else 'Ô'])
        inicio = inicio_do_corpo(corpo, W, H)
        if inicio is None:  # acento encostado no corpo (fonte 16x16): o corpo achatado começa onde começa o do Ñ
            inicio = inicio_do_corpo(til, W, H)
    inicio_til = inicio_do_corpo(til, W, H)
    corte, corte_til = max(inicio - 1, 0), max(inicio_til - 1, 0)
    g = bytearray(corpo)
    for y in range(corte):
        origem = y + (corte_til - corte)
        if 0 <= origem < H:
            g[y * W:(y + 1) * W] = til[origem * W:(origem + 1) * W]
        else:
            g[y * W:(y + 1) * W] = corpo[(H - 1) * W:H * W]  # linha de fundo
    return g


def main():
    rom = open(sys.argv[1], 'rb').read()
    n = u32(rom, BASE + 12)
    arquivos, fontes = [], []
    for i in range(n):
        off, tam = u32(rom, BASE + 16 + 16 * i), u32(rom, BASE + 20 + 16 * i)
        blk = rom[BASE + off:BASE + off + tam]
        cab = u32(blk, 8)
        fonte = bytearray(yay0(blk, cab))
        W, H = GEOMETRIA[i]
        for novo, vaga, base_acento, base, til, base_til in NOVOS:
            g = novo_glifo(fonte, W, H, novo)
            fonte[0x90 + G[vaga] * W * H:0x90 + (G[vaga] + 1) * W * H] = g
            fonte[G[vaga]] = fonte[G[base_acento]]  # largura do glifo novo = a do glifo com acento
        fontes.append(bytes(fonte))
        comprimido = comprimir_yay0(bytes(fonte))
        assert yay0(comprimido, 0) == bytes(fonte), f'fonte {i}: Yay0 não confere'
        arquivo = blk[:cab] + comprimido
        arquivo += b'\0' * (-len(arquivo) % 16)
        arquivos.append(arquivo)
        print(f'fonte {i}: {len(blk)} -> {len(arquivo)} bytes comprimidos')
    pos = 16 + 16 * n
    tabela, corpo = bytearray(), bytearray()
    for a in arquivos:
        tabela += pos.to_bytes(4, 'big') + len(a).to_bytes(4, 'big') + bytes(8)
        corpo += a
        pos += len(a)
    pacote = bytes(8) + pos.to_bytes(4, 'big') + n.to_bytes(4, 'big') + tabela + corpo
    open(sys.argv[2], 'wb').write(pacote)
    print(f'pacote de fontes: {len(pacote)} bytes (original 0x{u32(rom, BASE + 8):X}) -> {sys.argv[2]}')
    if len(sys.argv) > 3:
        from PIL import Image
        esc = 3
        linhas = []
        for i, (W, H) in enumerate(GEOMETRIA):
            nomes = ['a', 'â', 'ã', 'o', 'ô', 'õ', 'A', 'Â', 'Ã', 'O', 'Ô', 'Õ']
            vagas = {'ã': 'ä', 'õ': 'ö', 'Ã': 'Ä', 'Õ': 'Ö'}
            linha = Image.new('L', (len(nomes) * (W + 2) * esc, (H + 2) * esc), 0)
            for k, nome in enumerate(nomes):
                g = glifo(fontes[i], W, H, G[vagas.get(nome, nome)])
                im = Image.frombytes('L', (W, H), bytes(g)).resize((W * esc, H * esc), Image.NEAREST)
                linha.paste(im, (k * (W + 2) * esc, esc))
            linhas.append(linha)
        img = Image.new('L', (max(l.width for l in linhas), sum(l.height for l in linhas)), 0)
        y = 0
        for l in linhas:
            img.paste(l, (0, y))
            y += l.height
        img.save(sys.argv[3])
        print('folha:', sys.argv[3])


if __name__ == '__main__':
    main()
