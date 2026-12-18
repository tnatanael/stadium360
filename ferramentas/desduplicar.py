#!/usr/bin/env python3
"""Desduplica o C gerado pelo N64Recomp (fork do mstan) para caber no Xbox 360.

O fork registra cada ponto de entrada interno de uma rotina (alvos de jump table, tail calls) como uma função
`static_*` própria, e cada uma recebe uma CÓPIA INTEIRA da rotina. As cópias de um mesmo trecho diferem só em:
  - o `goto L_<entrada>;` do início;
  - linhas de rótulo `L_xxxxxxxx:` (cada cópia rotula também a própria entrada);
  - linhas `case 0x...u: goto L_...;` / `case 0x...u:` dos switches de salto local, que listam esses rótulos.
Medido em 16/12/2026: 50.102 funções e 12,2 milhões de instruções MIPS geradas, 629.602 únicas (8.128 trechos).

Aqui, as cópias de um trecho viram UM corpo com a UNIÃO dos rótulos e dos cases: um salto para um ponto da mesma
rotina passa a continuar ali mesmo (como no N64), em vez de cair na cópia de outra função. Esse corpo vira
`grp_<hash>(rdram, ctx, entrada)`, com um `switch` que salta para o rótulo da entrada, e cada função original vira
um invólucro de uma linha. Os comentários de assembly saem.

    desduplicar.py <pasta generated/ do N64Recomp> <pasta de saída>
"""
import collections
import hashlib
import os
import re
import shutil
import sys

CABECALHO = re.compile(r'^RECOMP_FUNC void (\w+)\(uint8_t\* rdram, recomp_context\* ctx\) \{$')
CRU = re.compile(r'^void (\w+)\(uint8_t\* rdram, recomp_context\* ctx\) \{$')  # irrecompilável: passa intacta
GOTO_ENTRADA = re.compile(r'^\s+goto (L_[0-9A-F]{8});$')
ROTULO = re.compile(r'^(L_[0-9A-F]{8}):$')
CASE = re.compile(r'^\s+case 0x([0-9A-F]{8})u:( goto L_([0-9A-F]{8});)?$')
COMENTARIO = re.compile(r'^\s*//')
ENDERECO = re.compile(r'^\s*// 0x([0-9A-F]{8}):')
ALVO_ARQUIVO = 4 * 1024 * 1024  # bytes de C por arquivo de saída (compilação paralela, memória do GCC)


def ler_funcoes(caminho, crus):
    """Lista de (nome, linhas_do_corpo) de um funcs_N.c. O corpo vai do cabeçalho (exclusive) ao ';}' (exclusive).
    Funções 'void' sem RECOMP_FUNC (as irrecompiláveis) vão inteiras para `crus`."""
    funcoes = []
    nome = None
    corpo = []
    cru = None
    with open(caminho, encoding='utf-8') as f:
        for linha in f:
            linha = linha.rstrip('\n')
            if cru is not None:
                cru.append(linha)
                if linha == '}':
                    crus.append('\n'.join(cru) + '\n\n')
                    cru = None
                continue
            if nome is None:
                m = CABECALHO.match(linha)
                if m:
                    nome, corpo = m.group(1), []
                elif CRU.match(linha):
                    cru = [linha]
                elif linha.strip() and not linha.startswith('#include'):
                    raise SystemExit(f'{caminho}: linha fora de função que não entendo: {linha!r}')
                continue
            if linha == ';}':
                funcoes.append((nome, corpo))
                nome = None
                continue
            corpo.append(linha)
    if nome is not None:
        raise SystemExit(f'{caminho}: função {nome} sem fim')
    return funcoes


def esqueleto(corpo):
    """(faixa, entrada, esqueleto, insercoes).

    faixa = (1º endereço, último endereço) pelos comentários; entrada = 'L_x' do goto inicial ou None;
    esqueleto = linhas sem comentários, sem o goto de entrada, sem rótulos e sem cases de salto local;
    insercoes = {posição no esqueleto: [linhas removidas ali]} (rótulos e cases)."""
    enderecos = [m.group(1) for m in map(ENDERECO.match, corpo) if m]
    faixa = (enderecos[0], enderecos[-1]) if enderecos else None
    entrada = None
    esq = []
    ins = collections.defaultdict(list)
    antes_do_primeiro_rotulo = True
    for linha in corpo:
        if COMENTARIO.match(linha):
            continue
        if antes_do_primeiro_rotulo:
            m = GOTO_ENTRADA.match(linha)
            if m and entrada is None:
                entrada = m.group(1)
                continue
        if ROTULO.match(linha):
            antes_do_primeiro_rotulo = False
            ins[len(esq)].append(linha)
            continue
        if CASE.match(linha):
            ins[len(esq)].append(linha)
            continue
        esq.append(linha)
    return faixa, entrada, esq, ins


def chave_case(linha):
    return CASE.match(linha).group(1)


def unir(variantes):
    """Corpo único a partir de variantes de mesmo esqueleto: união dos rótulos e dos cases em cada posição."""
    esq = variantes[0][0]
    uniao = collections.defaultdict(set)
    for _, ins in variantes:
        for pos, linhas in ins.items():
            uniao[pos].update(linhas)
    # Um rótulo só pode existir em uma posição.
    onde = {}
    for pos, linhas in uniao.items():
        for l in linhas:
            if ROTULO.match(l):
                if l in onde and onde[l] != pos:
                    raise SystemExit(f'rótulo {l} em duas posições ({onde[l]} e {pos})')
                onde[l] = pos
    saida = []
    for pos in range(len(esq) + 1):
        linhas = uniao.get(pos)
        if linhas:
            rotulos = sorted(l for l in linhas if ROTULO.match(l))
            cases = [l for l in linhas if not ROTULO.match(l)]
            if rotulos and cases:
                raise SystemExit(f'rótulo e case na mesma posição {pos}')
            if cases:
                # Cases de indentação/forma diferentes na mesma posição seriam switches distintos: não devem existir.
                formas = {(len(l) - len(l.lstrip()), CASE.match(l).group(2) is not None) for l in cases}
                if len(formas) != 1:
                    raise SystemExit(f'cases de formas diferentes na posição {pos}: {formas}')
                cases.sort(key=chave_case)
            saida += rotulos + cases
        if pos < len(esq):
            saida.append(esq[pos])
    return saida


def main():
    origem, destino = sys.argv[1], sys.argv[2]
    arquivos = sorted(f for f in os.listdir(origem) if re.fullmatch(r'funcs_\d+\.c', f))
    # Agrupa por (faixa, hash do esqueleto): só funde o que tem o mesmo código fora de rótulos e cases.
    grupos = {}
    ordem = []
    crus = []
    total = 0
    for nome_arq in arquivos:
        for nome, corpo in ler_funcoes(os.path.join(origem, nome_arq), crus):
            total += 1
            faixa, entrada, esq, ins = esqueleto(corpo)
            h = hashlib.sha1('\n'.join(esq).encode()).hexdigest()
            chave = (faixa, h)
            g = grupos.get(chave)
            if g is None:
                g = grupos[chave] = {'esq': esq, 'variantes': {}, 'membros': []}
                ordem.append(chave)
            hv = hashlib.sha1(repr(sorted((p, tuple(sorted(l))) for p, l in ins.items())).encode()).hexdigest()
            g['variantes'].setdefault(hv, (esq, ins))
            g['membros'].append((nome, entrada))

    os.makedirs(destino, exist_ok=True)
    for f in os.listdir(destino):
        if re.fullmatch(r'funcs_\d+\.c', f):
            os.remove(os.path.join(destino, f))

    saida, n_arq, tam = None, 0, 0

    def novo_arquivo():
        nonlocal saida, n_arq, tam
        if saida:
            saida.close()
        saida = open(os.path.join(destino, f'funcs_{n_arq}.c'), 'w', encoding='utf-8')
        saida.write('#include "recomp.h"\n#include "trace.h"\n#include "funcs.h"\n\n')
        n_arq += 1
        tam = 0

    novo_arquivo()
    for texto in crus:
        saida.write(texto)
    linhas_total = 0
    for chave in ordem:
        g = grupos[chave]
        corpo = unir(list(g['variantes'].values()))
        rotulos = {ROTULO.match(l).group(1) for l in corpo if ROTULO.match(l)}
        for nome, entrada in g['membros']:
            if entrada is not None and entrada not in rotulos:
                raise SystemExit(f'{nome}: entrada {entrada} não é rótulo do corpo')
        # O prólogo (declarações) vai antes do switch de entrada: termina no 1º rótulo.
        i = next((k for k, l in enumerate(corpo) if ROTULO.match(l)), len(corpo))
        prologo, resto = corpo[:i], corpo[i:]
        partes = []
        # restrict no ctx só onde nada escreve dentro dele por outro ponteiro (f_odd aponta para ctx->f0.u32h).
        restrito = not any('f_odd' in l for l in corpo)
        sig_ctx = 'recomp_context* RECOMP_RESTRICT ctx' if restrito else 'recomp_context* ctx'
        if len(g['membros']) == 1:
            nome, entrada = g['membros'][0]
            partes.append(f'RECOMP_FUNC void {nome}(uint8_t* rdram, {sig_ctx}) {{\n')
            partes += [l + '\n' for l in prologo]
            if entrada:
                partes.append(f'    goto {entrada};\n')
            partes += [l + '\n' for l in resto]
            partes.append(';}\n\n')
        else:
            gid = 'grp_' + hashlib.sha1(repr(chave).encode()).hexdigest()[:12]
            partes.append(f'static void {gid}(uint8_t* rdram, {sig_ctx}, uint32_t entrada) {{\n')
            partes += [l + '\n' for l in prologo]
            partes.append('    switch (entrada) {\n')
            vistos = set()
            for _, entrada in g['membros']:
                if entrada and entrada not in vistos:
                    vistos.add(entrada)
                    partes.append(f'    case 0x{entrada[2:]}u: goto {entrada};\n')
            partes.append('    default: break;\n    }\n')
            partes += [l + '\n' for l in resto]
            partes.append(';}\n\n')
            for nome, entrada in g['membros']:
                valor = f'0x{entrada[2:]}u' if entrada else '0u'
                partes.append(f'RECOMP_FUNC void {nome}(uint8_t* rdram, recomp_context* ctx) '
                              f'{{ {gid}(rdram, ctx, {valor}); }}\n')
            partes.append('\n')
        texto = ''.join(partes)
        linhas_total += texto.count('\n')
        if tam and tam + len(texto) > ALVO_ARQUIVO:
            novo_arquivo()
        saida.write(texto)
        tam += len(texto)
    saida.close()

    for f in ('funcs.h', 'lookup.cpp', 'recomp_overlays.inl'):
        shutil.copy2(os.path.join(origem, f), os.path.join(destino, f))
    print(f'{total} funções (+{len(crus)} irrecompiláveis) em {len(arquivos)} arquivos -> '
          f'{len(ordem)} corpos em {n_arq} arquivos, {linhas_total} linhas')


if __name__ == '__main__':
    main()
