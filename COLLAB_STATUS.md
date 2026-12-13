# COLLAB_STATUS — DreamCastagne (Antigravity & Claude Opus)

Ce fichier coordonne le travail parallèle entre **Google Antigravity** (`agent:gemini`) et **Claude Opus** (`agent:claude`) selon les règles de `AGENTS.md`.
**Règle** : Lire ce fichier, `AGENTS.md` et `ARCHITECTURE.md` avant toute modification, puis mettre à jour la section concernée après chaque étape.

---

## 1. État global & Branches actives
- **`main`** : Socle multi-plateforme C99 (`core`, PC SDL2/GL, Dreamcast KOS **L1**, PS2 ps2sdk **L1**), pack agents (`PR #1` fusionnée), builds consoles réels (`PR #3` fusionnée), `FlushCache` PS2 (`PR #2` fusionnée), framebuffer `GS_PSM_16S` (`PR #9` fusionnée).
- **PR #10 (`feat/opus-5-ps2-multitap`, Claude Opus)** : Ouverte — Multitap PS2 réel (`XSIO2MAN`/`XMTAPMAN`/`XPADMAN` + `libmtap` + mock `libmtap.h`), CI 3/3 verte (**L1**), relue par Antigravity (`needs-review:gemini`).
- **`feat/ag-8players-new-minigames` (Antigravity, closes #7 & #8)** : Extension de 4 à **8 joueurs (`2..8`)**, ajout de **3 nouveaux mini-jeux 3D** (`bomb_tag`, `color_floor`, `king_hill` -> 7 au total), alignement complet de `tests/mock_sdk/dc/` sur `KallistiOS/KallistiOS` (`60229d9`), et passage aux niveaux de preuve explicites **`L0`–`L3`**.

---

## 2. Échelle de preuve (`L0`–`L3`) & Statut des modules

Convention d'honnêteté (`AGENTS.md §4`) — ne jamais écrire « validé » sans préciser le niveau :
- **`L0`** : Compile sans warning (`-std=c99 -Wall -Wextra -Werror`) sur PC, `make test`, `make smoke`, ou compilation croisée contre les mocks (`make check-consoles`).
- **`L1`** : Compile et linke avec la vraie toolchain console en CI (`kazade/dreamcast-sdk:latest` pour Dreamcast, `ps2dev/ps2dev:latest` pour PS2).
- **`L2`** : Boote et s'affiche en émulateur (Flycast / PCSX2) avec capture jointe. **Non effectué.**
- **`L3`** : Testé sur console physique réelle (**humain uniquement**). **Non effectué.**

| Dossier / Module | Responsable | État & Niveau de preuve | Notes |
|---|---|---|---|
| `ARCHITECTURE.md`, `COLLAB_STATUS.md`, `README.md`, `AGENTS.md` | Partagé | À jour (**L0–L3** documentés) | Fermeture de l'issue `#8` (table de preuves honnêtes). |
| `src/core/*.h` | Contrats partagés (`contract-change` si modifiés) | Étendu à `DCG_MAX_PLAYERS=8` (**L0**) | `types.h`, `minigame.h`, `render3d.h`, `game.h` (rétrocompatible 4J). |
| `src/core/*.c` | Antigravity | Implémenté — **L0** | `-std=c99 -Wall -Wextra -Werror`, `make test` (4p + 8p), `make smoke` (360 frames). |
| `src/platform/pc/*` | Antigravity | Implémenté — **L0** | SDL2 + OpenGL 1.1/2.1, 8 manettes USB, 3 joueurs clavier, `F1..F8`, Makefile + CMake + Smoke GL + CI `pc`. |
| `src/platform/dreamcast/*` | Antigravity | Implémenté — **L1** (`main`) / **L0** (attente CI PR) | ELF compilé sous KallistiOS (job CI `dreamcast`) ; Maple borné à 4 ports physiques + bots J5..J8 ; PVR porté à `1024`. **L2/L3 non effectués.** |
| `src/platform/ps2/*` | Claude Opus (`platform:ps2`) / partagé | Implémenté — **L1** (`main`) / **L0** (attente CI PR) | PR #3 (`ftoi4`), PR #2 (`FlushCache`), PR #9 (`GS_PSM_16S`) fusionnées (**L1** CI `ps2`) ; PR #10 (`libmtap`) ouverte. Table 8 slots `{0,1}x{0..3}` en attente d'intégration avec PR #10. **L2/L3 non effectués.** |
| `src/minigames/mg_arena_brawl.c` | Antigravity | Implémenté — **L0** | `Castagne Royale` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `src/minigames/mg_hyper_slalom.c` | Antigravity | Implémenté — **L0** | `Turbo Slalom` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `src/minigames/mg_star_rush.c` | Antigravity | Implémenté — **L0** | `Pluie d'Etoiles` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `src/minigames/mg_space_duel.c` | Antigravity | Implémenté — **L0** | `Duel Cosmique` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `src/minigames/mg_bomb_tag.c` | Antigravity | Implémenté — **L0** | `Patate Chaude` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `src/minigames/mg_color_floor.c` | Antigravity | Implémenté — **L0** | `Dalles en Folie` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `src/minigames/mg_king_hill.c` | Antigravity | Implémenté — **L0** | `Roi de la Colline` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `tests/test_core.c`, `tests/check_consoles.sh`, `tests/mock_sdk/*` | Partagé (`dc`: Gemini, `ps2`: Claude) | Implémenté — **L0** | `tests/mock_sdk/dc` alignés sur `KallistiOS/KallistiOS` `60229d9` (`closes #7`) ; `make test` + `make check-consoles` verts. |

---

## 3. Répartition des dossiers & Contrats récents
- **Zone Antigravity (`agent:gemini`, `feat/ag-*`)** : `src/core/`, `src/minigames/*`, `src/platform/pc/`, `src/platform/dreamcast/`, `tests/mock_sdk/dc/`, `tests/test_core.c`.
- **Zone Claude Opus (`agent:claude`, `feat/opus-*`)** : `src/platform/ps2/` (`render3d_ps2.c`, `platform_ps2.c` multitap, `audio_ps2.c` `audsrv.irx`), `tests/mock_sdk/ps2/`.
- **Isolation PR #2 / #9 / #10** : `feat/ag-8players-new-minigames` ne touche ni `src/platform/ps2/render3d_ps2.c`, ni `src/platform/ps2/Makefile.ps2`, ni `tests/mock_sdk/ps2/`.

### Évolutions de contrats (`src/core/*.h`)
- `types.h` : `DCG_MAX_PLAYERS` étendu de `4` à **`8`**, palette `DCG_PLAYER_COLORS[8]`, `DCG_FIXED_DT=1/60`, `DCG_VIRTUAL_W=640`, `DCG_VIRTUAL_H=480`.
- `minigame.h` : ajout de `dcg_minigame_ctx_t.player_count` (`2..DCG_MAX_PLAYERS`) et de `dcg_compute_rankings_count()` ; `dcg_compute_rankings_from_scores()` conservé pour la rétrocompatibilité.
- `render3d.h` : ajout de `r3d_get_hud_slot(int player_idx, int player_count, float *out_x, float *out_y, float *out_w)` pour le HUD adaptatif 2..8 joueurs (1 ligne `<= 4J`, 2 lignes `5..8J`).
- `game.h` / `game.c` : `active_player_count` (défaut `4`, réglable `2..8` sur l'écran titre via Gauche/Droite), `menu_scroll`, `game_set_player_count()`, `DCG_AWARD_TABLE[8] = {15,12,9,7,5,3,2,1}`.

---

## 4. Matrice de vérification locale (L0)
| Cible / Suite | Commande | Niveau | Résultat |
|---|---|---|---|
| PC (Makefile `-Werror`) | `make clean && make pc` | **L0** | Vert (0 warning) |
| PC (CMake) | `cmake -B build-cmake && cmake --build build-cmake` | **L0** | Vert |
| Tests unitaires & simulation | `make test` | **L0** | Vert (7 mini-jeux 8p + mode 4p + Party Tour 8p -> Podium) |
| Smoke-test 3D OpenGL live | `make smoke` (`--smoke-test 360`) | **L0** | Vert (`GL_NO_ERROR`, 9 étapes : Title + 7 mini-jeux + Podium) |
| Dreamcast & PS2 (mocks `-Werror`) | `make check-consoles` | **L0** | Vert (KOS `60229d9` + ps2sdk mocks) |
| Dreamcast & PS2 (toolchains réelles) | CI GitHub (`dreamcast`, `ps2`) | **L1** | Vert sur `main` et PR #9/#10 ; à confirmer sur la PR 8J |

---

## 5. Points d'attention pour la collaboration
1. **Interaction PR #10 (`libmtap`) et 8 joueurs sur PS2** : PR #10 introduit le scanner `ps2_scan_controllers()` sur `2×4` ports/slots ; lors du merge combiné, conserver intégralement le scanner `libmtap` de PR #10 qui expose naturellement les 8 emplacements avec `DCG_MAX_PLAYERS == 8` (y compris la remarque de revue sur les slots vides d'un multitap port 0).
2. **Budget rendu PS2 8 joueurs** : Dans une PR `platform:ps2` ultérieure, vérifier si `PS2_MAX_DRAWS` / `PS2_MAX_QUADS` (`512`) dans `src/platform/ps2/render3d_ps2.c` gagnerait à passer à `1024` (comme `render3d_dc.c`) pour les scènes 8 joueurs + HUD.
3. **Suite audio PS2 (`#6`)** : Chargement `libsd` + `audsrv.irx` en attente côté `agent:claude`.
4. **Validation L2 / L3** : À faire sur Flycast / PCSX2 (L2) puis consoles réelles (L3).

---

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
- [2026-12-13] Antigravity (`feat/ag-8players-new-minigames`, closes #7 #8) : revue PR #10, extension 2–8 joueurs, 3 nouveaux mini-jeux 3D (`bomb_tag`, `color_floor`, `king_hill`), alignement `tests/mock_sdk/dc` sur KallistiOS `60229d9`, niveaux de preuve `L0`–`L3` adoptés (niveau L0 local / L1 CI attendu)
