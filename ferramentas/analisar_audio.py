#!/usr/bin/env python3
"""Analisa o áudio que o stadium360 gravou (cache:\\audio_dump.raw: int16 estéreo big-endian, na taxa do log).

    analisar_audio.py <audio_dump.raw> <taxa_hz> [saida.wav]

Diz o volume (RMS) e a planura espectral por trecho de 1 s. Perto de 1 é ruído branco, o sintoma de amostra com os
bytes trocados; música e efeitos ficam bem abaixo (tipicamente < 0,3). Com saida.wav, grava um WAV (little-endian,
como o formato pede) para ouvir.
"""
import sys
import wave

import numpy as np


def main():
    bruto = open(sys.argv[1], 'rb').read()
    taxa = int(sys.argv[2])
    amostras = np.frombuffer(bruto[: len(bruto) // 4 * 4], dtype='>i2').reshape(-1, 2).astype(np.float64)
    print(f'{len(amostras)} quadros estéreo = {len(amostras) / taxa:.1f} s a {taxa} Hz')
    mono = amostras.mean(axis=1)
    for s in range(0, len(mono) // taxa):
        trecho = mono[s * taxa:(s + 1) * taxa]
        rms = np.sqrt(np.mean(trecho ** 2))
        espectro = np.abs(np.fft.rfft(trecho * np.hanning(len(trecho)))) + 1e-9
        planura = np.exp(np.mean(np.log(espectro))) / np.mean(espectro)
        print(f'{s:3d}s  RMS {rms:8.1f}  planura {planura:.3f}  {"(silêncio)" if rms < 30 else ""}')
    if len(sys.argv) > 3:
        with wave.open(sys.argv[3], 'wb') as w:
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(taxa)
            w.writeframes(amostras.astype('<i2').tobytes())
        print('WAV:', sys.argv[3])


if __name__ == '__main__':
    main()
