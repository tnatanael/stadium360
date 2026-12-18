"""Quanto som o port perde na música da abertura, contra a referência do ares (17/12).

O port e o N64 geram a MESMA forma de onda (correlação ~1,00 em janelas de 8 ms); o defeito são pulos para frente.
Alinha janelas de 256 amostras do port no ares e soma os saltos de deslocamento ao longo da música.
  uso: python perda_audio.py <port.raw (s16 BE estéreo 32 kHz)> <ares32.npy> [segundos de música, padrão 10]
"""
import sys, numpy as np
sr = 32000
port = np.fromfile(sys.argv[1], dtype='>i2').astype(float).reshape(-1, 2)[:, 0]
ref = np.load(sys.argv[2]).astype(float)[:, 0]  # o som do ares, reamostrado a 32 kHz (numpy .npy, estéreo)
dur = float(sys.argv[3]) if len(sys.argv) > 3 else 10.0


def inicio_musica(x, depois=2.0):
    """Início do bloco longo de som (a música da abertura), depois do jingle."""
    e = np.sqrt(np.convolve(x ** 2, np.ones(320) / 320, mode='same'))
    on = e > 300
    i = int(depois * sr)
    while i < len(x) - sr and not (on[i:i + sr].mean() > 0.95):
        i += 160
    return i


ip, ir = inicio_musica(port), inicio_musica(ref, 5.0)
L = 256
w = port[ip:ip + 4096]
r = np.correlate(ref[ir - 4000:ir + 8000], w, mode='valid')
off = ir - 4000 + int(np.argmax(r)) - ip
offs, ruins, perdido = [], 0, False
for k in range(0, int(dur * sr), 128):
    i = ip + k
    w = port[i:i + L]
    if (w @ w) < 1e6:
        continue
    lo, hi = (-2000, 6000) if perdido else (-150, 900)
    seg = ref[i + off + lo:i + off + hi + L]
    r = np.correlate(seg, w, mode='valid')
    e = np.sqrt(np.convolve(seg ** 2, np.ones(L), mode='valid') * (w @ w)) + 1e-9
    rn = r / e
    j = int(np.argmax(rn))
    if rn[j] < 0.95:
        ruins += 1
        perdido = ruins > 3
        continue
    perdido = False
    off = off + lo + j
    offs.append((k, off))
k0, o0 = offs[0]
k1, o1 = offs[-1]
saltos = sum(1 for a, b in zip(offs, offs[1:]) if b[1] - a[1] > 8)
print(f'{sys.argv[1]}: em {(k1 - k0) / sr:.1f} s de música o port perdeu {(o1 - o0) / sr * 1000:.0f} ms '
      f'({(o1 - o0) / (k1 - k0) * 100:.1f}%), {saltos} saltos; {ruins} janelas sem casar')
