# COLLAB_STATUS — DreamCastagne

Dernière mise à jour : 2026-12-13 (Phase 1 — Contrats d'interface & squelette initial par **Antigravity**)

## 1. État du dépôt & Branches actives
- **Branche principale (`main`)** : Initialisation de la documentation (`ARCHITECTURE.md`, `COLLAB_STATUS.md`, `README.md`) et des contrats d'interface gelés dans `src/core/*.h`.
- **Branche en cours (Antigravity)** : Création séquentielle des branches `feat/ag-core-3d` -> `feat/ag-pc-backend` -> `feat/ag-console-backends` -> `feat/ag-minigames` puis fusion propre dans `main`.

## 2. Propriété des modules (éviter les conflits Antigravity / Claude Opus)
| Dossier / Fichier | Responsable actuel | Statut |
|---|---|---|
| `ARCHITECTURE.md`, `COLLAB_STATUS.md`, `README.md` | Partagé (MAJ à chaque jalon) | Initialisé |
| `src/core/*.h` | Contrats gelés (Antigravity) | Défini (Phase 1) |
| `src/core/*.c` | Antigravity (`feat/ag-core-3d`) | Implémenté & compilé sans warning (`-Werror`) |
| `src/platform/pc/*` | Antigravity (`feat/ag-pc-backend`) | Implémenté & vérifié (Makefile + CMake + Smoke GL) |
| `src/platform/dreamcast/*` | Antigravity (`feat/ag-console-backends`) | Implémenté & vérifié (`check-consoles` KOS `-Werror`) |
| `src/platform/ps2/*` | Antigravity (`feat/ag-console-backends`) | Implémenté & vérifié (`check-consoles` ps2sdk `-Werror`) |
| `src/minigames/mg_arena_brawl.c` | Antigravity | Implémenté & validé en simulation + GL |
| `src/minigames/mg_hyper_slalom.c`, `mg_star_rush.c`, `mg_space_duel.c` | Antigravity | Prochaine étape (Phase 5) |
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

## 4. Pistes d'extension sûres pour Claude Opus (zéro conflit)
Une fois les implémentations fusionnées sur `main`, Claude Opus peut travailler librement en parallèle sur :
1. **Nouveaux mini-jeux** : créer `src/minigames/mg_<nom>.c` sur une branche `feat/opus-<nom>` et n'ajouter qu'une ligne dans `src/minigames/registry.c`.
2. **Optimisations console** :
   - Dreamcast : remplacer `mat4_mul_vec4` dans `sw_pipeline` par des intrinsèques SH-4 `ftrx` sous `#ifdef DCG_PLATFORM_DC`.
   - PS2 : ajouter un cache de textures VRAM (`GS_PSM_32` / `GS_PSM_16`) dans `src/platform/ps2/render3d_ps2.c` ou accélération VU0.
3. **Sauvegarde VMU Dreamcast & Carte Mémoire PS2** : records et statistiques de tournoi persistés via `platform_dc.c` / `platform_ps2.c`.
4. **Musique chiptune procédurale** : ajout d'un séquenceur léger dans `audio_synth.c` mixé avec les SFX.

## 5. Journal d'avancement
- **[2026-12-13] Phase 1** : Création de `ARCHITECTURE.md`, `COLLAB_STATUS.md`, `README.md`, `.gitignore`, et de tous les headers d'interface dans `src/core/`.
- **[2026-12-13] Phase 2 (`feat/ag-core-3d`)** : Implémentation complète de `math3d.c`, `input.c`, `mesh.c`, `textures.c`, `sw_pipeline.c`, `audio_synth.c`, `render3d_common.c` et `game.c`. Compilation C99 `-Werror` validée.
- **[2026-12-13] Phase 3 (`feat/ag-pc-backend`)** : Implémentation du backend PC (`SDL2 + OpenGL`), premier mini-jeu 3D `mg_arena_brawl` (Castagne Royale), `Makefile`, `CMakeLists.txt` et `tests/test_core.c`. Tests unitaires, simulation headless, CMake et `--smoke-test 180` sous Xvfb/Mesa passés.
- **[2026-12-13] Phase 4 (`feat/ag-console-backends`)** : Implémentation complète des backends **Dreamcast** (KallistiOS PVR + Maple/VMU + `snd_stream`) et **PlayStation 2** (ps2sdk GS/GIF/DMA + `libpad`/multitap + `audsrv`), scripts `scripts/build_{dc,ps2}.sh` et harnais `tests/check_consoles.sh` (`-Werror` vert sur les 2 SDK).
