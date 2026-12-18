"""Estalos no som gravado (17/12): 2ª diferença acima de 8x a média local, fundidos a menos de 16 amostras.
No mesmo trecho da abertura, o ares (N64) dá 0; o port dava ~2/s no Xenia e ~12/s no console.
  uso: python estalos.py <arquivo.raw s16 BE estéreo 32 kHz> [início s] [duração s]   (padrão: a música da abertura)
"""
import sys, numpy as np
sr = 32000
x = np.fromfile(sys.argv[1], dtype='>i2').astype(float).reshape(-1, 2)
if len(sys.argv) > 2:
    i = int(float(sys.argv[2]) * sr)
else:
    e = np.sqrt(np.convolve(x[:, 0] ** 2, np.ones(320) / 320, mode='same'))
    on = e > 300
    i = 2 * sr
    while not on[i:i + sr].mean() > 0.95:
        i += 160
dur = float(sys.argv[3]) if len(sys.argv) > 3 else 10.5
seg = x[i:i + int(dur * sr)]
tot = 0
for c in range(2):
    v = seg[:, c]
    d2 = v[2:] - 2 * v[1:-1] + v[:-2]
    loc = np.sqrt(np.convolve(d2 ** 2, np.ones(256) / 256, mode='same')) + 20
    idx = np.nonzero(np.abs(d2) > 8 * loc)[0]
    n = sum(1 for k, j in enumerate(idx) if k == 0 or j - idx[k - 1] > 16)
    tot += n
print(f'{sys.argv[1]}: {tot / 2 / dur:.1f} estalos/s (média dos 2 canais) em {dur:.1f} s a partir de {i / sr:.2f} s')
