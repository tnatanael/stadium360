"""Casa cada foto do N64 (ares) com o quadro do port mais parecido (17/12), em ordem: alinhamento monotônico por
programação dinâmica sobre a semelhança das miniaturas (o port em 16:9: a tela toda espremida, ou o centro 4:3 no 3D).
  uso: python casar_quadros.py <pasta_ares (r<t>.png)> <pasta_port (*.ppm)> <saída.tsv>"""
import sys, os, glob, re
import numpy as np
from PIL import Image
ares_dir, port_dir, saida = sys.argv[1:4]
af = sorted(glob.glob(os.path.join(ares_dir, 'r*.png')), key=lambda f: int(re.findall(r'\d+', os.path.basename(f))[0]))
pf = sorted(glob.glob(os.path.join(port_dir, '*.ppm')))
def mini(im):
    a = np.asarray(im.convert('L').resize((64, 48), Image.BILINEAR), dtype=float)
    a -= a.mean()
    return a / (np.sqrt((a ** 2).sum()) + 1e-6)
A = np.stack([mini(Image.open(f).crop((180, 60, 1100, 760))) for f in af])
P1, P2 = [], []
for f in pf:
    im = Image.open(f)
    P1.append(mini(im))
    P2.append(mini(im.crop((160, 0, 1120, 720))))
P1, P2 = np.stack(P1), np.stack(P2)
S = np.maximum(np.einsum('ahw,phw->ap', A, P1), np.einsum('ahw,phw->ap', A, P2))
na, npt = S.shape
# DP: cada foto do ares escolhe um quadro do port, índices não decrescentes; maximiza a soma das semelhanças
D = np.full((na, npt), -1e9); B = np.zeros((na, npt), dtype=int)
D[0] = S[0]
for i in range(1, na):
    best = np.maximum.accumulate(D[i - 1]); arg = np.zeros(npt, dtype=int)
    cur = 0
    for j in range(npt):
        if D[i - 1][j] >= D[i - 1][cur]: cur = j
        arg[j] = cur
    D[i] = best + S[i]; B[i] = arg
j = int(np.argmax(D[-1])); esc = [0] * na
for i in range(na - 1, -1, -1):
    esc[i] = j; j = B[i][j]
with open(saida, 'w') as o:
    for i in range(na):
        o.write(f'{os.path.basename(af[i])}\t{os.path.basename(pf[esc[i]])}\t{S[i, esc[i]]:.3f}\n')
print('média de semelhança', np.mean([S[i, esc[i]] for i in range(na)]))
