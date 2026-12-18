#!/usr/bin/env python3
"""Decodifica a display list F3DEX2 de um despejo da RAM do N64 (cache:\\rdram_<n>.bin + .txt, de stadium_render.cpp).

    f3dex2_dump.py <rdram_N.bin> [--todos] [--max N]

Segue G_DL (chamada e desvio) e G_ENDDL como o RSP, resolve segmentos (G_MOVEWORD G_MW_SEGMENT), e resume: contagem
por comando, imagens de textura (G_SETTIMG), retângulos de textura, matrizes, viewport e destinos de cor/profundidade.
"""
import collections
import re
import struct
import sys

NOMES = {
    0x00: 'G_NOOP', 0x01: 'G_VTX', 0x02: 'G_MODIFYVTX', 0x03: 'G_CULLDL', 0x04: 'G_BRANCH_Z', 0x05: 'G_TRI1',
    0x06: 'G_TRI2', 0x07: 'G_QUAD', 0x08: 'G_LINE3D', 0xD3: 'G_SPECIAL_3', 0xD4: 'G_SPECIAL_2', 0xD5: 'G_SPECIAL_1',
    0xD6: 'G_DMA_IO', 0xD7: 'G_TEXTURE', 0xD8: 'G_POPMTX', 0xD9: 'G_GEOMETRYMODE', 0xDA: 'G_MTX',
    0xDB: 'G_MOVEWORD', 0xDC: 'G_MOVEMEM', 0xDD: 'G_LOAD_UCODE', 0xDE: 'G_DL', 0xDF: 'G_ENDDL', 0xE0: 'G_SPNOOP',
    0xE1: 'G_RDPHALF_1', 0xE2: 'G_SETOTHERMODE_L', 0xE3: 'G_SETOTHERMODE_H', 0xE4: 'G_TEXRECT',
    0xE5: 'G_TEXRECTFLIP', 0xE6: 'G_RDPLOADSYNC', 0xE7: 'G_RDPPIPESYNC', 0xE8: 'G_RDPTILESYNC',
    0xE9: 'G_RDPFULLSYNC', 0xEA: 'G_SETKEYGB', 0xEB: 'G_SETKEYR', 0xEC: 'G_SETCONVERT', 0xED: 'G_SETSCISSOR',
    0xEE: 'G_SETPRIMDEPTH', 0xEF: 'G_RDPSETOTHERMODE', 0xF0: 'G_LOADTLUT', 0xF1: 'G_RDPHALF_2',
    0xF2: 'G_SETTILESIZE', 0xF3: 'G_LOADBLOCK', 0xF4: 'G_LOADTILE', 0xF5: 'G_SETTILE', 0xF6: 'G_FILLRECT',
    0xF7: 'G_SETFILLCOLOR', 0xF8: 'G_SETFOGCOLOR', 0xF9: 'G_SETBLENDCOLOR', 0xFA: 'G_SETPRIMCOLOR',
    0xFB: 'G_SETENVCOLOR', 0xFC: 'G_SETCOMBINE', 0xFD: 'G_SETTIMG', 0xFE: 'G_SETZIMG', 0xFF: 'G_SETCIMG',
}
FMT = ['RGBA', 'YUV', 'CI', 'IA', 'I', '?5', '?6', '?7']
SIZ = ['4b', '8b', '16b', '32b']


def main():
    caminho = sys.argv[1]
    todos = '--todos' in sys.argv
    maximo = int(sys.argv[sys.argv.index('--max') + 1]) if '--max' in sys.argv else 60
    ram = open(caminho, 'rb').read()
    info = open(caminho.replace('.bin', '.txt')).read()
    dl = int(re.search(r'dl=0x([0-9A-F]+)', info).group(1), 16)
    seg = [0] * 16

    def fisico(a):
        return (seg[(a >> 24) & 0xF] + (a & 0xFFFFFF)) & 0xFFFFFF

    def w32(p):
        return struct.unpack('>I', ram[p:p + 4])[0]

    pilha = [dl & 0xFFFFFF]
    contagem = collections.Counter()
    eventos = []
    texturas = collections.Counter()
    passos = 0
    while pilha and passos < 200000:
        pc = pilha[-1]
        w0, w1 = w32(pc), w32(pc + 4)
        pilha[-1] = pc + 8
        passos += 1
        op = w0 >> 24
        nome = NOMES.get(op, f'?{op:02X}')
        contagem[nome] += 1
        txt = None
        if op == 0xDB:  # moveword
            indice, desloc = (w0 >> 16) & 0xFF, w0 & 0xFFFF
            if indice == 0x06:
                seg[desloc // 4] = w1
                txt = f'segmento {desloc // 4} = 0x{w1:08X}'
            else:
                txt = f'moveword índice {indice} desloc {desloc} = 0x{w1:08X}'
        elif op == 0xDE:  # G_DL
            alvo = fisico(w1)
            if (w0 >> 16) & 0xFF == 0:
                pilha.append(alvo)
            else:
                pilha[-1] = alvo
            txt = f'{"desvio" if (w0 >> 16) & 0xFF else "chama"} 0x{w1:08X} -> fís 0x{alvo:06X}'
        elif op == 0xDF:
            pilha.pop()
        elif op == 0xFD:  # SETTIMG
            f, s_, larg = (w0 >> 21) & 7, (w0 >> 19) & 3, (w0 & 0xFFF) + 1
            alvo = fisico(w1)
            amostra = ram[alvo:alvo + 8].hex()
            txt = f'imagem {FMT[f]}{SIZ[s_]} larg {larg} em 0x{w1:08X} (fís 0x{alvo:06X}) bytes {amostra}'
            texturas[(f'0x{w1:08X}', FMT[f] + SIZ[s_], larg)] += 1
        elif op in (0xFF, 0xFE):
            txt = f'{"cor" if op == 0xFF else "profundidade"} em 0x{w1:08X} larg {(w0 & 0xFFF) + 1}'
        elif op == 0xDA:
            alvo = fisico(w1)
            m = struct.unpack('>16h16H', ram[alvo:alvo + 64])
            vals = [(m[i] * 65536 + m[16 + i]) / 65536.0 for i in range(16)]
            txt = f'matriz parâm 0x{w0 & 0xFF:02X} em 0x{w1:08X}: ' + ' '.join(f'{v:.3g}' for v in vals)
        elif op == 0xDC:
            indice, alvo = w0 & 0xFF, fisico(w1)
            if indice == 8:  # viewport
                v = struct.unpack('>8h', ram[alvo:alvo + 16])
                txt = f'viewport escala {v[0:4]} transl {v[4:8]}'
            else:
                txt = f'movemem índice {indice} em 0x{w1:08X}'
        elif op == 0x01:
            n = (w0 >> 12) & 0xFF
            txt = f'{n} vértices de 0x{w1:08X}'
        elif op in (0xE4, 0xE5, 0xF6):
            x1, y1, x0, y0 = ((w0 >> 12) & 0xFFF) / 4, (w0 & 0xFFF) / 4, ((w1 >> 12) & 0xFFF) / 4, (w1 & 0xFFF) / 4
            txt = f'retângulo ({x0},{y0})-({x1},{y1}) tile {(w1 >> 24) & 7}'
            if op != 0xF6:
                pilha[-1] += 16  # RDPHALF_1/2 com s,t e dsdx,dtdy
        elif op == 0xFC:
            txt = f'combinador 0x{w0 & 0xFFFFFF:06X}{w1:08X}'
        if txt and (todos or len(eventos) < maximo):
            eventos.append(f'0x{pc:06X} {nome:16s} {txt}')
    print(f'{passos} comandos lidos a partir de 0x{dl:08X}')
    for linha in eventos:
        print(linha)
    print('\n--- contagem por comando')
    for nome, n in contagem.most_common():
        print(f'{n:6d} {nome}')
    print('\n--- imagens de textura (endereço, formato, largura): usos')
    for (end, fmt, larg), n in texturas.most_common(15):
        print(f'{n:4d} {end} {fmt} {larg}')


if __name__ == '__main__':
    main()
