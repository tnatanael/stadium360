# stadium360 — Pokémon Stadium nativo no Xbox 360

<p align="center"><img src="imagens/capa.jpg" alt="Capa do stadium360: Pokémon Stadium nativo no Xbox 360" width="380"></p>

Port **nativo** do Pokémon Stadium (Nintendo 64, US v1.0) para o Xbox 360 desbloqueado (RGH/JTAG), feito com o
[xsdk](https://github.com/xenosworks/xsdk). Não é emulador: o código do jogo é convertido para C pelo N64Recomp,
compilado para o PowerPC do 360 e roda sobre a runtime do
[PokemonStadiumRecomp](https://github.com/mstan/PokemonStadiumRecomp), com o Fast3D desenhando na GPU Xenos.

> **Nenhum conteúdo do jogo está neste repositório.** Você precisa da **sua própria ROM** (US v1.0,
> MD5 `ed1378bc12115f71209a77844965ba50`) para gerar o código e para jogar.

*English summary at the end.*

## Situação

Jogável do começo às batalhas, no console e no Xenia Canary.

- **16:9**: menus, título e telas de escolha ocupam a tela toda; na batalha o 3D mostra mais dos lados e o placar
  fica no centro. Arquivo vazio `stadium360_4x3` na pasta do jogo volta ao 4:3.
- **Som** sem estalos: as threads da runtime são distribuídas pelos 3 núcleos do 360, e a tarefa de áudio do RSP
  não é mais descartada pelo agendador do jogo.
- Comparado tela a tela com o N64 (emulador ares): menus, transições e efeitos de batalha.
- Pendências conhecidas: o Game Boy Tower e o Transfer Pak não foram testados; o primeiro boot compila shaders.

## Controles

| N64 | Controle do 360 |
|---|---|
| A / B / START | A / B / START |
| Direcional | D-pad ou analógico esquerdo |
| C◀ / C▲ / C▶ / C▼ | X / Y / RT / LT (e o analógico direito) |
| L / R / Z | LB / RB / BACK |

Na batalha os golpes são os 4 botões C; o R (RB, "Checar") mostra qual golpe está em cada botão.

## Como compilar

Precisa de Linux, Python 3, CMake ≥ 3.25 e Ninja. As pastas ficam lado a lado:

```
pasta/
├── stadium360/            este repositório
├── PokemonStadiumRecomp/  github.com/mstan/PokemonStadiumRecomp (testado no commit c99ed8e, com submódulos)
└── xenosworks/            xsdk, SDL-xenon, glslang-xenon e libultraship-xenon (github.com/xenosworks)
```

1. **xsdk e bibliotecas**: siga o README do xsdk para o toolchain (GCC 15 em `~/xsdk-gcc`, ou defina `XSDK_GCC`) e
   compile o SDL-xenon em `xenosworks/SDL-xenon/build-xsdk`.
2. **ELF do jogo**: no `PokemonStadiumRecomp`, ponha a sua ROM como `baserom.z64` e gere o ELF do disassembly
   (`disasm/`: `make extract && make`).
3. **Recompilação**: aplique `ferramentas/n64recomp_modo_compacto.patch` no `n64recomp/` do PokemonStadiumRecomp e
   compile-o. Copie `recompilacao/game360.toml` para a raiz do PokemonStadiumRecomp e rode
   `N64RECOMP_COMPACT_TAILCALLS=1 n64recomp/build/N64Recomp game360.toml`, que gera `generated360/`.
4. **Desduplicação** (o C gerado passa de 2,7 GB para ~125 MB):
   `python3 -I ferramentas/desduplicar.py ../PokemonStadiumRecomp/generated360 gerado`
5. **Build**: `ferramentas/compilar.sh 8`. Sai `build/stadium360.xex`. O build roda com teto de 16 GB de memória.

`ferramentas/sem_rldic.py` entra sozinho no build: troca a instrução `rldic`, que o Xenia pula em silêncio, por
`sldi` + `clrldi`, que dão o mesmo resultado no console.

## Instalação no console

Numa pasta do HD (por exemplo `Hdd1:\Games\Pokemon Stadium`), coloque:

- `stadium360.xex`
- a sua ROM com o nome `pokestadium.us.1.0.z64`

Abra o `stadium360.xex` pelo Aurora. O log fica em `stadium360.log` na mesma pasta.

### Capa para o Aurora

`imagens/capa_aurora.jpg` é a capa inteira no formato do Aurora (900x600: verso, lombada e frente). O TitleID do
`stadium360.xex` é `50534D33`.

### Arquivos de opção (vazios ou com parâmetros, na pasta do jogo)

| Arquivo | Efeito |
|---|---|
| `stadium360_4x3` | tela 4:3 com faixas pretas |
| `stadium360_capturas` (`"<intervalo s> <máximo>"`) | capturas de tela em `capturas\`; L3/R3 marca uma tela e grava no log tudo o que foi desenhado nela |
| `stadium360_gravar_audio` (`"<início s> <duração s>"`) | grava o som gerado em `audio_dump.raw` (s16 BE, estéreo, 32 kHz) |

## Tradução PT-BR (opcional)

A tradução de fã é da **Nintendo BR Traduções — Joelson Kamppello (KAMPPELLO), v1.0, 2011**, publicada na PO.B.R.E.
Os textos **não** estão neste repositório (são texto do jogo e trabalho deles). Com o IPS deles:

- `stadium360_ptbr.ips` na pasta do jogo: o port aplica o patch na ROM em memória, sem alterar o arquivo.
- `ferramentas/fonte_ptbr.py <rom.z64> stadium360_ptbr_fontes.bin`: fontes com ã/õ.
- `ferramentas/textos_pacote.py extrair|montar`: extrai os textos da ROM traduzida para uma tabela e monta
  `stadium360_ptbr.bin`, por exemplo para trocar "Nintendo 64" por "Xbox 360".

## Ferramentas de comparação com o N64

- `ferramentas/ares_ref.sh`: roda a ROM no emulador [ares](https://ares-emu.net) numa tela virtual, aperta botões
  por tempo e tira fotos (defina `STADIUM360_ROM`).
- `ferramentas/casar_quadros.py` e `ferramentas/montagem.py`: casam cada foto do N64 com o quadro mais parecido das
  capturas do port e montam as imagens lado a lado.
- `ferramentas/estalos.py` e `ferramentas/perda_audio.py`: medem estalos e trechos perdidos no som gravado.

## Créditos

- **mstan** — [PokemonStadiumRecomp](https://github.com/mstan/PokemonStadiumRecomp): a runtime modificada
  (N64ModernRuntime), as rotinas RSP e a configuração do N64Recomp que este port usa como base.
- **Mr-Wiseguy e colaboradores** — N64Recomp e N64ModernRuntime.
- **pret** — o disassembly do Pokémon Stadium.
- **xenosworks** — xsdk, SDL-xenon, glslang-xenon e libultraship-xenon (o Fast3D com o backend `gfx_xsdk`).
- **libultraship / Harbour Masters** — o Fast3D.
- **Nintendo BR Traduções** — a tradução PT-BR (não incluída).
- Port para o Xbox 360 e capa: **MARRA_X**.

## Licença

GPL-3.0 (veja `LICENSE`), como o PokemonStadiumRecomp do qual deriva. Componentes de terceiros mantêm as próprias
licenças (`runtime/thirdparty/*`, `render/terceiros/prism`). Pokémon e Nintendo 64 são marcas dos seus donos. Este
projeto não tem fins lucrativos e não distribui ROM nem código do jogo; a capa em `imagens/` é montada com telas do
próprio port.

---

## English summary

Native port of Pokémon Stadium (N64, US v1.0) to the unlocked Xbox 360 (RGH/JTAG), built with the
[xsdk](https://github.com/xenosworks/xsdk): the game is statically recompiled with N64Recomp and runs on the
PokemonStadiumRecomp runtime, rendered by Fast3D on the Xenos GPU. **No game content is included**; bring your own
US v1.0 ROM. Build steps, controls and options are above (in Portuguese); the short version is: generate
`generated360/` with the patched N64Recomp and `recompilacao/game360.toml`, deduplicate it with
`ferramentas/desduplicar.py`, then run `ferramentas/compilar.sh`. Put `stadium360.xex` and your ROM named
`pokestadium.us.1.0.z64` in one folder and launch it from Aurora. License: GPL-3.0.
