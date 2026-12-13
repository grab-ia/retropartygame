# COLLAB_STATUS — DreamCastagne

Dernière mise à jour : 2026-12-13 (Phase 6 — Socle complet & 4 mini-jeux 3D livrés par **Antigravity**)

## 1. État du dépôt & Branches actives
- **Branche principale (`main`)** : Socle complet, backends PC / Dreamcast / PS2, 4 mini-jeux 3D et suite de tests intégrés et vérifiés.
- **Historique de branches Antigravity** : `feat/ag-core-3d` -> `feat/ag-pc-backend` -> `feat/ag-console-backends` -> `feat/ag-minigames` (fusionnée sur `main`).

## 2. Propriété & État des modules (Antigravity / Claude Opus)
| Dossier / Fichier | Responsable actuel | Statut |
|---|---|---|
| `ARCHITECTURE.md`, `COLLAB_STATUS.md`, `README.md` | Partagé (MAJ à chaque jalon) | À jour |
| `src/core/*.h` | Contrats gelés (Antigravity) | Défini & stable |
| `src/core/*.c` | Antigravity | Implémenté & validé (`-std=c99 -Wall -Wextra -Werror`) |
| `src/platform/pc/*` | Antigravity | Implémenté & validé (SDL2+GL, Makefile + CMake + Smoke GL) |
| `src/platform/dreamcast/*` | Antigravity | Implémenté, **L1** : ELF compilé par KallistiOS en CI (job `dreamcast`) |
| `src/platform/ps2/*` | Antigravity | Implémenté, **L1** : ELF compilé par ps2sdk en CI (job `ps2`) |
| `src/minigames/mg_arena_brawl.c` | Antigravity | Implémenté & validé (`Castagne Royale`) |
| `src/minigames/mg_hyper_slalom.c` | Antigravity | Implémenté & validé (`Turbo Slalom`) |
| `src/minigames/mg_star_rush.c` | Antigravity | Implémenté & validé (`Pluie d'Etoiles`) |
| `src/minigames/mg_space_duel.c` | Antigravity | Implémenté & validé (`Duel Cosmique`) |
| `tests/test_core.c`, `tests/check_consoles.sh`, `tests/mock_sdk/*` | Antigravity | Implémenté & validé |

## 3. Contrats d'interface ajoutés (`src/core/`)
- `types.h` : `r3d_color_t`, `dcg_player_info_t`, constantes `DCG_MAX_PLAYERS=4`, `DCG_FIXED_DT=1/60`, `DCG_VIRTUAL_W=640`, `DCG_VIRTUAL_H=480`.
- `math3d.h` : `vec2_t`, `vec3_t`, `vec4_t`, `mat4_t` (column-major), `aabb_t`, collisions, `dcg_rng_t`.
- `input.h` : `dcg_button_t`, `dcg_pad_t`, `dcg_input_t`.
- `mesh.h` / `textures.h` / `font8x8.h` : générateurs 3D low-poly et textures RGBA8888 procédurales.
- `render3d.h` : API de rendu commune (`r3d_*`), banque d'assets (`r3d_assets_get()`), helpers 2D et `r3d_draw_fighter_pawn()`.
- `sw_pipeline.h` : pipeline T&L logiciel + near-plane clipping partagé DC/PS2.
- `audio.h` / `audio_synth.h` : 11 SFX synthétiques + mixeur 8 voix 22050 Hz mono.
- `platform.h` : cycle de vie plateforme, polling manettes, horloge ms, statut VMU.
- `minigame.h` : `dcg_minigame_t`, `dcg_minigame_ctx_t`, `dcg_minigame_result_t`, `dcg_compute_rankings_from_scores()`.
- `game.h` : machine à états complète (Titre, Menu, Intro 3-2-1, Jeu/Pause, Résultats, Podium 3D).

## 4. Matrice de vérification
| Cible / Suite | Commande | Résultat |
|---|---|---|
| PC (Makefile `-Werror`) | `make clean && make pc` | Vert (0 warning) |
| PC (CMake) | `cmake -B build-cmake && cmake --build build-cmake` | Vert |
| Tests unitaires & simulation | `make test` | Vert (4 mini-jeux + Party Tour complet jusqu'au Podium) |
| Smoke-test 3D OpenGL live | `xvfb-run -a ./build/pc/dreamcastagne --smoke-test 360` | Vert (`GL_NO_ERROR`, pixels 3D vérifiés sur Title + 4 mini-jeux + Podium) |
| Dreamcast (KOS mock `-Werror`) | `make check-consoles` | Vert |
| PlayStation 2 (ps2sdk mock `-Werror`) | `make check-consoles` | Vert |

## 5. Pistes d'extension sûres pour Claude Opus (zéro conflit)
Claude Opus peut démarrer de `main` sur une branche `feat/opus-*` pour enrichir le projet sans conflit :
1. **Nouveaux mini-jeux** : créer `src/minigames/mg_<nom>.c` et n'ajouter qu'une entrée dans `src/minigames/registry.c`.
2. **Optimisations console** :
   - Dreamcast : remplacer `mat4_mul_vec4` dans `sw_pipeline` par des intrinsèques SH-4 `ftrx` sous `#ifdef DCG_PLATFORM_DC`.
   - PS2 : ajouter un cache de textures VRAM (`GS_PSM_32` / `GS_PSM_16`) dans `src/platform/ps2/render3d_ps2.c` ou accélération VU0.
3. **Sauvegarde VMU Dreamcast & Carte Mémoire PS2** : records et statistiques de tournoi persistés via `platform_dc.c` / `platform_ps2.c`.
4. **Musique chiptune procédurale** : ajout d'un séquenceur léger dans `audio_synth.c` mixé avec les SFX.

## 6. Journal d'avancement
- **[2026-12-13] Phase 1** : Création de `ARCHITECTURE.md`, `COLLAB_STATUS.md`, `README.md`, `.gitignore`, et de tous les headers d'interface dans `src/core/`.
- **[2026-12-13] Phase 2 (`feat/ag-core-3d`)** : Implémentation de `math3d.c`, `input.c`, `mesh.c`, `textures.c`, `sw_pipeline.c`, `audio_synth.c`, `render3d_common.c` et `game.c`.
- **[2026-12-13] Phase 3 (`feat/ag-pc-backend`)** : Backend PC (`SDL2 + OpenGL`), `mg_arena_brawl` (Castagne Royale), `Makefile`, `CMakeLists.txt` et `tests/test_core.c`.
- **[2026-12-13] Phase 4 (`feat/ag-console-backends`)** : Backends **Dreamcast** (KallistiOS PVR + Maple/VMU + `snd_stream`) et **PlayStation 2** (ps2sdk GS/GIF/DMA + `libpad`/multitap + `audsrv`), `scripts/build_{dc,ps2}.sh` et `tests/check_consoles.sh`.
- **[2026-12-13] Phase 5 (`feat/ag-minigames`)** : Correctifs matériels (`opb_sizes` PVR, `GIF_FLG_REGLIST` PS2, séparation clavier J2), ajout de `mg_hyper_slalom` (Turbo Slalom), `mg_star_rush` (Pluie d'Etoiles) et `mg_space_duel` (Duel Cosmique).
- **[2026-12-13] Phase 6 (`main`)** : Validation complète (Makefile, CMake, tests unitaires/simulation des 4 mini-jeux, smoke-test OpenGL 360 frames, `check-consoles`) et intégration sur `main`.
- [2026-12-13] Claude #3 : build PS2 avec la vraie toolchain (conflit `ftoi4` corrigé), jobs CI `ps2` et `dreamcast` rendus bloquants (niveau L1)
- [2026-12-13] Claude #2 : PS2 `FlushCache(WRITEBACK_DCACHE)` avant l'envoi DMA du paquet GIF dans `r3d_end_frame` (niveau L1 via CI `ps2`)
- [2026-12-13] Claude #9 : PS2 framebuffer `GS_PSM_16S` au lieu de `GS_PSM_16`, compatible avec le Z-buffer 24 bits (GS manual §2.5.4) (niveau L1 via CI `ps2`)
- [2026-12-13] Claude #10 : PS2 multitap réel (XSIO2MAN/XMTAPMAN/XPADMAN + libmtap), joueurs 3 et 4, repli à 2 joueurs (niveau L1 via CI `ps2`)
- [2026-12-13] Claude #11 : PS2 son réel (rom0:LIBSD + audsrv.irx embarqué via bin2c, patch LMB), échantillons par frame selon PAL/NTSC (niveau L1 via CI `ps2`)
