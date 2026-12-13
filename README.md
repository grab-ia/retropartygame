# DreamCastagne

**DreamCastagne** est un party game 3D low-poly multi-plateforme écrit en **C99 strict**, conçu pour compiler et tourner à partir d'une base de code partagée sur :
- **PC (Linux / Windows)** : SDL2 + OpenGL 1.1/2.1, manettes USB + clavier.
- **Sega Dreamcast** : KallistiOS (KOS), PowerVR2 natif, manettes Maple + écran VMU, audio `snd_stream`.
- **Sony PlayStation 2** : ps2dev (`ps2sdk`), GS + DMA/GIF, DualShock 2 / multitap (`libpad`), audio `audsrv`.

Tous les maillages 3D, textures (dont l'atlas de police bitmap 8x8) et effets sonores rétro sont **100% générés procéduralement en code** — aucune dépendance à des assets externes.

## Mini-jeux inclus (10)
1. **Castagne Royale** (`arena_brawl`) : Arène flottante qui rétrécit ; dash, onde de choc et éjection hors du plateau (2 à 8 joueurs).
2. **Turbo Slalom** (`hyper_slalom`) : Course d'obstacles 3D en descente avec sauts, turbos et anneaux bonus (2 à 8 joueurs).
3. **Pluie d'Etoiles** (`star_rush`) : Collecte frénétique d'étoiles tombantes, tacles entre rivaux et esquive de météores (2 à 8 joueurs).
4. **Duel Cosmique** (`space_duel`) : Duel de réflexes dans l'espace en 5 manches (faux départs sanctionnés, tirs laser au millième de seconde, 2 à 8 joueurs).
5. **Patate Chaude** (`bomb_tag`) : 1 à 2 bombes simultanées au-dessus des têtes, piliers de couverture et passe par dash avant l'explosion (2 à 8 joueurs).
6. **Dalles en Folie** (`color_floor`) : Plateau 4×4 de dalles colorées avec balise 3D centrale ; gagnez les bonnes dalles avant qu'elles s'effondrent et bousculez vos rivaux (2 à 8 joueurs).
7. **Roi de la Colline** (`king_hill`) : Zone couronnée mouvante sur 5 socles ; tenez la colline seul pour un bonus ×2 tout en repoussant vos adversaires (2 à 8 joueurs).
8. **Saut Laser** (`laser_sweep`) : Plateforme 3D avec tourelle centrale, doubles faisceaux rotatifs inversés, ondes de choc et dash (2 à 8 joueurs).
9. **Glissade Cosmique** (`ice_drift`) : Patinoire low-friction, orbes plasma rebondissants à esquiver par saut, dash et collecte d'étoiles (2 à 8 joueurs).
10. **Balle Cosmique** (`cyber_dodge`) : Arène néon avec jusqu'à 5 orbes plasma ricocheurs, bouclier déflecteur (`A`) et dash (`B`) (2 à 8 joueurs).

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

## Contrôles PC & Nombre de joueurs
- **2 à 8 joueurs** : réglable sur l'écran titre (`Gauche` / `Droite` avant `Start`), avec bots IA automatiques sur les emplacements sans manette/clavier actif.
- **Joueur 1 (Clavier)** : `WASD` (ou Flèches si J3 clavier inactif) = Mouvement, `Espace`/`Z`/`J` (si J2 inactif) = A (Action/Dash/Saut), `Shift Gauche`/`X` = B (Spécial/Turbo), `Entrée`/`Échap` = Start/Pause.
- **Joueur 2 (Clavier)** : `IJKL` = Mouvement, `U` = A, `O` = B (activé dès appui sur `I`/`K`/`U`/`O`).
- **Joueur 3 (Clavier)** : `Pavé num 0`/`Pavé num .` pour activer puis `Flèches` = Mouvement, `Ctrl Droit`/`Pavé num 0` = A, `Shift Droit`/`Pavé num .` = B.
- **Manettes** : jusqu'à 8 manettes USB plug-and-play via `SDL_GameController` (4 ports Maple + bots sur Dreamcast, 8 emplacements multitap sur PS2).
- **Raccourcis** : `F1`..`F8` bascule Humain/Bot pour J1..J8, `F9` affiche le HUD debug, `F10` quitte.
- **Options CLI** : `--minigame <id>` (`arena_brawl`, `hyper_slalom`, `star_rush`, `space_duel`, `bomb_tag`, `color_floor`, `king_hill`, `laser_sweep`, `ice_drift`, `cyber_dodge`), `--width W --height H`, `--smoke-test N`.
