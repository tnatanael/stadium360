"""Tira do microcódigo RSP recompilado o rastro de PC de cada rótulo (17/12): 3 acessos à memória por rótulo, só para
depurar travas. Mantém o contador de vigia (um incremento e uma comparação).
  uso: python rsp_sem_rastro.py <entrada.cpp> <saída.cpp>"""
import re, sys
s = open(sys.argv[1]).read()
n0 = s.count('ctx->pc_trail[ctx->pc_trail_idx & 31]')
s = re.sub(r'\n[ \t]*ctx->pc_trail\[ctx->pc_trail_idx & 31\] = 0x[0-9A-Fa-f]+;\n[ \t]*ctx->pc_trail_idx\+\+;', '', s)
# o bloco do vigia: troca o fprintf longo por um retorno simples
s = re.sub(r'if \(\+\+ctx->watchdog_count > 100000000ULL\) \{.*?return RspExitReason::Watchdog;\n[ \t]*\}',
           'if (__builtin_expect(++ctx->watchdog_count > 100000000ULL, 0)) return RspExitReason::Watchdog;', s,
           flags=re.S)
open(sys.argv[2], 'w').write(s)
print(f'{sys.argv[1]}: {n0} rastros tirados, {s.count("RspExitReason::Watchdog;")} vigias simples')
