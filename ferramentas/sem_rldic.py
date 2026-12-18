#!/usr/bin/env python3
"""Launcher de compilação (CMAKE_<LANG>_COMPILER_LAUNCHER): troca `rldic` e `mcrf` por instruções que o Xenia tem.

O xsdk compila com -mpowerpc64 (é a convenção de chamada dele), e o GCC emite `rldic` para máscara + deslocamento de 64
bits. O console executa; o Xenia PULA a instrução em silêncio (xsdk:CLAUDE.md, `XEINSTRNOTIMPLEMENTED`) e o resultado
sai errado sem aviso. Medido em 16/12/2026: 2.116 `rldic` no stadium360.xex, no código do jogo e no interpretador MIPS.

    rldic RA,RS,SH,MB, sem volta e MB >= 32  =  rlwinm RA,RS,SH,MB-32,31-SH      (o caso comum: índices)
                       sem volta e MB < 32   =  sldi RA,RS,SH ; clrldi RA,RA,MB
                       com volta (MB > 63-SH) =  clrldi RA,RS,MB+SH-64 ; rotldi RA,RA,SH

O resultado é o mesmo no console. A forma com registro (`rldic.`) põe o ponto na última instrução.

Uso: CMAKE_C_COMPILER_LAUNCHER / CMAKE_CXX_COMPILER_LAUNCHER = "python3;-I;<este arquivo>".
"""
import os
import re
import subprocess
import sys
import tempfile

RLDIC = re.compile(r'^(\s*)rldic(\.?)\s+(\d+),(\d+),(\d+),(\d+)\s*$')
MCRF = re.compile(r'^(\s*)mcrf\s+(\d+),(\d+)\s*$')


def reescrever(asm):
    """Troca cada rldic por equivalentes que o Xenia executa. Provado contra a definição PowerPC em todas as 64x64
    combinações de SH e MB, com valores aleatórios (163.840 casos, 0 diferenças, 16/12/2026)."""
    saida = []
    trocas = 0
    for linha in asm.splitlines(keepends=True):
        m = RLDIC.match(linha)
        if not m:
            c = MCRF.match(linha)
            if c:
                # mcrf D,S (o Xenia também não tem): copia os 4 bits do campo S para o D com cror (crmove).
                indent, d, f = c.group(1), int(c.group(2)), int(c.group(3))
                if d != f:
                    for k in range(4):
                        saida.append(f'{indent}cror {4 * d + k},{4 * f + k},{4 * f + k}\n')
                trocas += 1
                continue
            saida.append(linha)
            continue
        indent, ponto, ra, rs, sh, mb = m.group(1), m.group(2), m.group(3), m.group(4), int(m.group(5)), int(m.group(6))
        if mb <= 63 - sh and mb >= 32:
            # O resultado cabe nos 32 bits de baixo: uma rlwinm só, sem aumentar o código (desvios curtos de funções
            # enormes continuam no alcance).
            saida.append(f'{indent}rlwinm{ponto} {ra},{rs},{sh},{mb - 32},{31 - sh}\n')
        elif mb <= 63 - sh:
            # (RS << SH) & (bits MB..63)
            saida.append(f'{indent}sldi {ra},{rs},{sh}\n')
            saida.append(f'{indent}clrldi{ponto} {ra},{ra},{mb}\n')
        else:
            # Máscara que dá a volta: limpa os bits altos e rotaciona.
            saida.append(f'{indent}clrldi {ra},{rs},{mb + sh - 64}\n')
            saida.append(f'{indent}rldicl{ponto} {ra},{ra},{sh},0\n')
        trocas += 1
    return ''.join(saida), trocas


def main():
    cmd = sys.argv[1:]
    if '-c' not in cmd or '-o' not in cmd:
        os.execvp(cmd[0], cmd)
    i_o = cmd.index('-o')
    saida_obj = cmd[i_o + 1]
    i_c = cmd.index('-c')
    fonte = cmd[i_c + 1] if i_c + 1 < len(cmd) and not cmd[i_c + 1].startswith('-') else None
    if fonte is None:
        fonte = cmd[-1]
    if fonte.endswith(('.s', '.S', '.asm')):
        os.execvp(cmd[0], cmd)
    # Cabeçalho pré-compilado (o glslang usa): com -S o GCC escreve o PCH binário, não assembly. Montar isso fazia o
    # montador reclamar de cada byte, gigabytes de saída que o ninja guarda na memória: foi o OOM de 16/12/2026.
    x_header = any(cmd[k] == '-x' and k + 1 < len(cmd) and cmd[k + 1].endswith('-header') for k in range(len(cmd)))
    if x_header or saida_obj.endswith(('.gch', '.pch')) or 'cmake_pch' in fonte:
        os.execvp(cmd[0], cmd)

    fd, asm_path = tempfile.mkstemp(suffix='.s', dir=os.path.dirname(os.path.abspath(saida_obj)) or None)
    os.close(fd)
    try:
        gera = list(cmd)
        gera[i_c] = '-S'
        gera[i_o + 1] = asm_path
        r = subprocess.run(gera)
        if r.returncode != 0:
            sys.exit(r.returncode)
        with open(asm_path, 'rb') as f:
            bruto = f.read()
        if b'\x00' in bruto:
            # Não é assembly: compila do jeito original, sem reescrever nada.
            os.remove(asm_path)
            os.execvp(cmd[0], cmd)
        asm = bruto.decode('utf-8', errors='surrogateescape')
        asm, trocas = reescrever(asm)
        with open(asm_path, 'w', encoding='utf-8', errors='surrogateescape') as f:
            f.write(asm)

        # Monta o .s com as mesmas opções, menos a fonte, a saída e a geração de dependências (já feita acima).
        monta = []
        pular = 0
        for k, a in enumerate(cmd):
            if pular:
                pular -= 1
                continue
            if k == i_o or a in ('-MF', '-MT', '-MQ'):
                pular = 1
                continue
            if k == i_c or a == fonte or a in ('-MD', '-MMD', '-MP'):
                continue
            monta.append(a)
        monta += ['-c', asm_path, '-o', saida_obj]
        r = subprocess.run(monta)
        sys.exit(r.returncode)
    finally:
        try:
            os.remove(asm_path)
        except OSError:
            pass


if __name__ == '__main__':
    main()
