# DreamCastagne

**DreamCastagne** est un party game 3D low-poly multi-plateforme écrit en **C99 strict**, conçu pour compiler et tourner à partir d'une base de code partagée sur :
- **PC (Linux / Windows)** : SDL2 + OpenGL 1.1/2.1, manettes USB + clavier.
- **Sega Dreamcast** : KallistiOS (KOS), PowerVR2 natif, manettes Maple + écran VMU, audio `snd_stream`.
- **Sony PlayStation 2** : ps2dev (`ps2sdk`), GS + DMA/GIF, DualShock 2 / multitap (`libpad`), audio `audsrv`.

Tous les maillages 3D, textures (dont l'atlas de police bitmap 8x8) et effets sonores rétro sont **100% générés procéduralement en code** — aucune dépendance à des assets externes.

## Mini-jeux inclus (4)
1. **Castagne Royale** (`arena_brawl`) : Arène flottante qui rétrécit ; dash, onde de choc et éjection hors du plateau.
2. **Turbo Slalom** (`hyper_slalom`) : Course d'obstacles 3D en descente avec sauts, turbos et anneaux bonus.
3. **Pluie d'Etoiles** (`star_rush`) : Collecte frénétique d'étoiles tombantes, tacles entre rivaux et esquive de météores.
4. **Duel Cosmique** (`space_duel`) : Duel de réflexes dans l'espace en 5 manches (faux départs sanctionnés, tirs laser au millième de seconde).

## Compilation & Tests (PC)

```bash
# Dépendances Ubuntu/Debian :
sudo apt-get install -y libsdl2-dev libgl-dev

# Build PC + tests unitaires + simulation headless
make pc
make test

# Vérification syntaxe/types des backends Dreamcast & PS2 via mock SDK
make check-consoles

# Smoke-test 3D complet sous Xvfb/Mesa (vérifie tous les écrans & mini-jeux sans erreur GL)
LIBGL_ALWAYS_SOFTWARE=1 SDL_AUDIODRIVER=dummy xvfb-run -a ./build/pc/dreamcastagne --smoke-test 360

# Build CMake (Linux / Windows)
cmake -B build-cmake && cmake --build build-cmake
```

## Compilation Consoles (avec toolchains installées)

```bash
# Dreamcast (nécessite source $KOS_BASE/environ.sh)
make dc
# ou ./scripts/build_dc.sh

# PlayStation 2 (nécessite $PS2SDK configuré)
make ps2
# ou ./scripts/build_ps2.sh
```

## Contrôles PC
- **Joueur 1 (Clavier)** : `WASD` (ou Flèches si J2 inactif) = Mouvement, `Espace`/`Z`/`J` = A (Action/Dash/Saut), `Shift Gauche`/`X`/`K` = B (Spécial/Turbo), `Entrée`/`Échap` = Start/Pause.
- **Joueur 2 (Clavier)** : `IJKL` = Mouvement, `U` = A, `O` = B.
- **Manettes** : jusqu'à 4 manettes USB plug-and-play via `SDL_GameController`.
- **Raccourcis** : `F1`..`F4` bascule Humain/Bot pour J1..J4, `F9` affiche le HUD debug.
- **Options CLI** : `--minigame <id>` (ex. `arena_brawl`, `hyper_slalom`, `star_rush`, `space_duel`), `--width W --height H`, `--smoke-test N`.
