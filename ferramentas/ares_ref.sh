#!/usr/bin/env bash
# Referência do N64 no ares (17/12): roda a ROM numa tela virtual própria (:96), aperta teclas por tempo e captura a
# tela, para comparar com as capturas do port. Som vai para um arquivo (driver "disk" do SDL, F32LE 2 canais 48 kHz).
#   ferramentas/ares_ref.sh <saída> "<t> <ação>" ...
#   ação: tecla do mapa (A B Y L R Z START UP DOWN LEFT RIGHT CU CD CL CR), "foto <nome>", "salvar", "carregar"
#   ex.: ferramentas/ares_ref.sh /tmp/x "25 START" "30 foto menu" "32 A"
# Mapa (settings.bml em $ARES_HOME): A=z B=c(West; o East=x não é botão do N64) Y=v L=q R=w Z=e(L-Trigger) RT=r START=Return
#   C▲▼◀▶ = i k j l (analógico direito), analógico esquerdo = t g f h, estado salvar/carregar = o p.
set -u
SAIDA=$1; shift
ARES_HOME=${ARES_HOME:-$HOME/.local/share/stadium360-ares}   # settings.bml com o mapa de teclado abaixo
ROM=${STADIUM360_ROM:?defina STADIUM360_ROM com o caminho da sua ROM US 1.0}
export DISPLAY=:96
mkdir -p "$SAIDA"
[ -e /tmp/.X11-unix/X96 ] || { (gnutimeout 7200 Xvfb :96 -screen 0 1280x800x24 -nolisten tcp >/dev/null 2>&1 &); sleep 2; }
pkill -9 -x ares-simd 2>/dev/null; sleep 0.5
(XDG_DATA_HOME=$ARES_HOME SDL_AUDIO_DRIVER=disk SDL_AUDIO_DISK_OUTPUT_FILE=$SAIDA/audio_f32_48k.raw \
  gnutimeout ${DURACAO:-900} /usr/libexec/ares/ares-simd --system "Nintendo 64" --no-file-prompt \
  --setting Input/Defocus=Allow --setting General/ShowStatusBar=false --setting Video/Multiplier=2 "$ROM" \
  > "$SAIDA/ares.log" 2>&1 &)
t0=$(date +%s.%N)
declare -A T=([A]=z [B]=c [EAST]=x [Y]=v [L]=q [R]=w [Z]=e [RT]=r [START]=Return [UP]=Up [DOWN]=Down [LEFT]=Left \
  [RIGHT]=Right [CU]=i [CD]=k [CL]=j [CR]=l [LSU]=t [LSD]=g [LSL]=f [LSR]=h [salvar]=o [carregar]=p)
for passo in "$@"; do
  set -- $passo
  while (( $(echo "$(date +%s.%N) - $t0 < $1" | bc) )); do sleep 0.1; done
  if [ "$2" = foto ]; then
    ffmpeg -loglevel error -y -f x11grab -video_size 1280x800 -i :96 -frames:v 1 "$SAIDA/$3.png"
    echo "t=$1 foto $3"
  else
    xdotool keydown "${T[$2]}"; sleep ${SEGURAR:-0.25}; xdotool keyup "${T[$2]}"
    echo "t=$1 $2"
  fi
done
[ -n "${MANTER:-}" ] || pkill -9 -x ares-simd
