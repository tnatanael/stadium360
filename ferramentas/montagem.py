"""Capturas lado a lado (17/12): o port (PPM/PNG 1280x720 do Xenia ou do console, 16:9) e o N64 (PNG do ares, 4:3).
  uso: python montagem.py <saída.png> <pasta_ares> <pasta_port> [nomes separados por vírgula]
Pares pelo nome (01.png no ares <-> 01.ppm no port). Sem pasta do port, só o ares em grade."""
import sys, os, glob
from PIL import Image, ImageDraw, ImageFont
saida, ares, port = sys.argv[1], sys.argv[2], sys.argv[3]
nomes = sys.argv[4].split(',') if len(sys.argv) > 4 else sorted(
    os.path.splitext(os.path.basename(f))[0] for f in glob.glob(os.path.join(ares, '[0-9]*.png')))
H = 360
WP, WA = H * 16 // 9, H * 4 // 3
try:
    fonte = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', 18)
except OSError:
    fonte = None
im = Image.new('RGB', (WP + WA + 30, len(nomes) * (H + 30)), 'white')
d = ImageDraw.Draw(im)
for i, n in enumerate(nomes):
    y = i * (H + 30)
    cand = glob.glob(os.path.join(port, n + '.p*'))
    if cand:
        im.paste(Image.open(cand[0]).convert('RGB').resize((WP, H)), (0, y + 26))
    a = Image.open(os.path.join(ares, n + '.png')).convert('RGB').crop((180, 60, 1100, 760)).resize((WA, H))
    im.paste(a, (WP + 30, y + 26))
    d.text((4, y + 3), f'{n}  Xbox 360 (port)', fill='black', font=fonte)
    d.text((WP + 34, y + 3), 'N64 original (ares)', fill='black', font=fonte)
im.save(saida)
