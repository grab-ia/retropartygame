# COLLAB_STATUS — DreamCastagne (Antigravity & Claude Opus)

Ce fichier coordonne le travail parallèle entre **Google Antigravity** (`agent:gemini`) et **Claude Opus** (`agent:claude`) selon les règles de `AGENTS.md`.
**Règle** : Lire ce fichier, `AGENTS.md` et `ARCHITECTURE.md` avant toute modification, puis mettre à jour la section concernée après chaque étape.

---

## 1. État global & Branches actives
- **`main`** : Socle multi-plateforme C99 (`core`, PC SDL2/GL, Dreamcast KOS **L1**, PS2 ps2sdk **L1**) avec PRs fusionnées : **PR #1**–**#21**.
- **PR #24 (`feat/ag-19-fixed-point-chiptune`, closes #19)** : Ouverte — mixeur audio Q16.16/Q8 + séquenceur chiptune 4 canaux (CI 4/4 verte).
- **`feat/ag-25-console-gpu-graphics` (Antigravity, closes #25)** : Capacités graphiques matérielles Dreamcast PowerVR2 (twiddling Morton `RGB565`/`ARGB1555`/`ARGB4444`, `PVR_FILTER_BILINEAR`, `PVR_FOG_TABLE`) + PC OpenGL (`GL_LINEAR`, `GL_FOG`, `GL_SPECULAR`, `glDrawElements`, MSAA 4× avec repli) + textures procédurales affinées.
- **Backlog d'issues partagé** : `#17` (`agent:claude` — validation PCSX2 L2, `blocked` BIOS), `#18` (`agent:gemini` — validation Flycast L2), `#22` & `#23` (`agent:claude,platform:ps2` — GS VRAM textures/dithering/fog), `#26` (`agent:gemini` — 8e mini-jeu `Saut Laser`).
- **`main`** : Socle multi-plateforme C99 (`core`, PC SDL2/GL, Dreamcast KOS **L1**, PS2 ps2sdk **L1**) avec PRs fusionnées : **PR #1** (`AGENTS.md`, CI), **PR #3** (toolchain PS2 **L1**), **PR #2** (`FlushCache` PS2), **PR #9** (framebuffer `GS_PSM_16S`), **PR #10** (multitap réel `libmtap` `2×4`), **PR #11** (`rom0:LIBSD` + `audsrv.irx` PAL/NTSC), **PR #12** (2–8 joueurs, 7 mini-jeux 3D, mocks KOS `60229d9`, niveaux `L0`–`L3`), **PR #14** (`PS2_MAX_QUADS` 512→1024 + budget `make test`), **PR #20** (cache sommets + frustum culling 6 plans `sw_pipeline` + batching headers PVR), **PR #21** (`ps2` batching GIF REGLIST HUD).
- **`feat/ag-19-fixed-point-chiptune` (Antigravity, closes #19)** : Mixeur audio virgule fixe Q16.16/Q8 (zéro float par échantillon dans `audio_mixer_render`) + séquenceur chiptune procédural 4 canaux en entier pur (`Menu`, `Action`, `Victory`).
- **Backlog d'issues partagé** : `#17` (`agent:claude` — validation PCSX2 L2), `#18` (`agent:gemini` — validation Flycast L2 + twiddling textures), `#22` (`agent:claude,platform:ps2` — texturing matériel GS VRAM `TEX0_1`/`TEX1_1`/`STQ`), `#23` (`agent:claude,platform:ps2` — dithering `DIMX`/`DTHE` + fog GS `FOGCOL`/`XYZF2`).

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
| `src/core/*.h` | Contrats partagés | Stable à `DCG_MAX_PLAYERS=8` (**L0**) | `types.h`, `minigame.h`, `render3d.h`, `game.h` (inchangés sur PR `#25`). |
| `src/core/*.c` | Antigravity | Implémenté — **L0** | `sw_pipeline.c` (#20), `textures.c` (#25 : biseaux damier + halo grille), `-std=c99 -Wall -Wextra -Werror`, `make test`, `make smoke`. |
| `src/platform/pc/*` | Antigravity | Implémenté — **L0** | SDL2 + OpenGL 1.1/2.1 (#25 : `GL_LINEAR`, `GL_FOG`, `GL_SPECULAR`, `glDrawElements`, MSAA 4× avec repli), Makefile + CMake + Smoke GL. |
| `src/platform/dreamcast/*` | Antigravity | Implémenté — **L1** (`main`) / **L0** (attente CI PR `#25`) | `render3d_dc.c` (#25) : twiddling Morton `RGB565`/`ARGB1555`/`ARGB4444`, `PVR_FILTER_BILINEAR`, table fog PVR2 (`PVR_FOG_TABLE`), batching headers + vbuf 1 Mo. **L2/L3 non effectués.** |
| `src/platform/ps2/*` | Claude Opus (`platform:ps2`) | Implémenté — **L1** (`main`) | PR #3, #2, #9, #10, #11, #14, #21 (`hud_batch` GIF REGLIST) fusionnées (**L1** CI `ps2`). Zéro modification dans PR `#25`. **L2/L3 non effectués.** |
| `src/core/*.h` | Contrats partagés | Stable à `DCG_MAX_PLAYERS=8` (**L0**) | `types.h`, `minigame.h`, `render3d.h`, `game.h` (inchangés sur PR `#15`). |
| `src/core/*.c` | Antigravity | Implémenté — **L0** | `sw_pipeline.c` (#20), `game.c` (`#26` : shuffle Fisher-Yates déterministe du Party Tour), `-std=c99 -Wall -Wextra -Werror`, `make test`, `make smoke`. |
| `src/platform/pc/*` | Antigravity | Implémenté — **L0** | SDL2 + OpenGL 1.1/2.1, 8 manettes USB, 3 joueurs clavier, `F1..F8`, Makefile + CMake + Smoke GL + CI `pc`. |
| `src/platform/dreamcast/*` | Antigravity | Implémenté — **L1** (`main`) / **L0** (attente CI) | `render3d_dc.c` : batching headers PVR 2D/3D, `vertex_buf_size = 1 Mo`, signalement dépassements (`DC_MAX_DRAWS`/`DC_MAX_QUADS`), Maple 4 ports + bots J5..J8. **L2/L3 non effectués.** |
| `src/platform/ps2/*` | Claude Opus (`platform:ps2`) | Implémenté — **L1** (`main`) | PR #3, #2, #9, #10, #11, #14, #21 (`hud_batch`) fusionnées (**L1** CI `ps2`). Zéro modification dans PR `#26`. **L2/L3 non effectués.** |
| `src/core/*.h` | Contrats partagés | Stable à `DCG_MAX_PLAYERS=8` (**L0**) | `types.h`, `minigame.h`, `render3d.h`, `game.h` (inchangés sur PR `#19`). |
| `src/core/*.c` | Antigravity | Implémenté — **L0** | `sw_pipeline.c` (cache sommets + frustum 6 plans) ; `audio_synth.c` (#19 : Q16.16/Q8 + chiptune 4 canaux sans `float` ni `malloc`) ; `make test`, `make smoke`. |
| `src/platform/pc/*` | Antigravity | Implémenté — **L0** | SDL2 + OpenGL 1.1/2.1, 8 manettes USB, 3 joueurs clavier, `F1..F8`, Makefile + CMake + Smoke GL + CI `pc`. |
| `src/platform/dreamcast/*` | Antigravity | Implémenté — **L1** (`main`) | `render3d_dc.c` (#20) : batching headers PVR 2D/3D, `vertex_buf_size = 1 Mo`, Maple 4 ports + bots J5..J8. **L2/L3 non effectués.** |
| `src/platform/ps2/*` | Claude Opus (`platform:ps2`) | Implémenté — **L1** (`main`) | PR #3, #2, #9, #10, #11, #14, #21 (`hud_batch` GIF REGLIST) fusionnées (**L1** CI `ps2`). Zéro modification dans PR `#19`. **L2/L3 non effectués.** |
| `src/minigames/mg_arena_brawl.c` | Antigravity | Implémenté — **L0** | `Castagne Royale` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `src/minigames/mg_hyper_slalom.c` | Antigravity | Implémenté — **L0** | `Turbo Slalom` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `src/minigames/mg_star_rush.c` | Antigravity | Implémenté — **L0** | `Pluie d'Etoiles` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `src/minigames/mg_space_duel.c` | Antigravity | Implémenté — **L0** | `Duel Cosmique` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `src/minigames/mg_bomb_tag.c` | Antigravity | Implémenté — **L0** | `Patate Chaude` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `src/minigames/mg_color_floor.c` | Antigravity | Implémenté — **L0** | `Dalles en Folie` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `src/minigames/mg_king_hill.c` | Antigravity | Implémenté — **L0** | `Roi de la Colline` (2 à 8 joueurs), simulé 8p + smoke GL. |
| `tests/test_core.c`, `tests/check_consoles.sh`, `tests/mock_sdk/*` | Partagé (`dc`: Gemini, `ps2`: Claude) | Implémenté — **L0** | Mocks KOS `60229d9` complétés (`PVR_FOG_*`, `PVR_UVCLAMP_*`, `pvr_fog_table_*`), budget `102 meshes / 748 quads 2D` vs `512 / 1024`. |
| `src/minigames/mg_laser_sweep.c` | Antigravity | Implémenté — **L0** | `Saut Laser` (2 à 8 joueurs), 8e mini-jeu 3D (doubles faisceaux, ondes de choc, bots IA) + smoke GL. |
| `tests/test_core.c`, `tests/check_consoles.sh`, `tests/mock_sdk/*` | Partagé (`dc`: Gemini, `ps2`: Claude) | Implémenté — **L0** | Tests 8 mini-jeux 8p + shuffle Party Tour + budget console (`102 meshes, 751 quads 2D` vs `512 / 1024`) ; mocks KOS `60229d9` (`#7`) et ps2sdk `f59ffda`. |
| `tests/test_core.c`, `tests/check_consoles.sh`, `tests/mock_sdk/*` | Partagé (`dc`: Gemini, `ps2`: Claude) | Implémenté — **L0** | Tests audio Q16.16/Q8 + chiptune, frustum/cache, budget console (`102 meshes, 748 quads 2D` vs `512 / 1024`) ; mocks KOS `60229d9` (`#7`) et ps2sdk `f59ffda`. |

---

## 3. Répartition des dossiers & Contrats récents
- **Zone Antigravity (`agent:gemini`, `feat/ag-*`)** : `src/core/`, `src/minigames/*`, `src/platform/pc/`, `src/platform/dreamcast/`, `tests/mock_sdk/dc/`, `tests/test_core.c`.
- **Zone Claude Opus (`agent:claude`, `feat/opus-*`)** : `src/platform/ps2/`, `tests/mock_sdk/ps2/`.
- **Isolation** : `feat/ag-25-console-gpu-graphics` ne modifie **ni** `src/core/*.h`, **ni** `src/platform/ps2/`, **ni** `tests/mock_sdk/ps2/`.
- **Isolation** : `feat/ag-26-laser-sweep-party-shuffle` ne modifie **ni** `src/core/*.h`, **ni** `src/platform/ps2/`, **ni** `tests/mock_sdk/ps2/`.
- **Isolation** : `feat/ag-19-fixed-point-chiptune` ne modifie **ni** `src/core/*.h`, **ni** `src/platform/ps2/`, **ni** `tests/mock_sdk/ps2/`.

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
| Tests unitaires & simulation | `make test` | **L0** | Vert (frustum + 8 mini-jeux 8p + shuffle + budget `512 / 1024`) |
| Smoke-test 3D OpenGL live | `make smoke` (`--smoke-test 360`) | **L0** | Vert (`GL_NO_ERROR`, 10 étapes : Title + 8 mini-jeux + Podium) |
| Dreamcast & PS2 (mocks `-Werror`) | `make check-consoles` | **L0** | Vert (KOS `60229d9` + ps2sdk `f59ffda` mocks) |
| Dreamcast & PS2 (toolchains réelles) | CI GitHub (`dreamcast`, `ps2`) | **L1** | Vert sur `main` (#3/#9/#10/#11/#12/#14/#20/#21) ; attendu sur PR `#26` |
| Tests unitaires & simulation | `make test` | **L0** | Vert (audio Q16.16/chiptune + frustum + 7 mini-jeux 8p + budget `512 / 1024`) |
| Smoke-test 3D OpenGL live | `make smoke` (`--smoke-test 360`) | **L0** | Vert (`GL_NO_ERROR`, 9 étapes : Title + 7 mini-jeux + Podium) |
| Dreamcast & PS2 (mocks `-Werror`) | `make check-consoles` | **L0** | Vert (KOS `60229d9` + ps2sdk `f59ffda` mocks) |
| Dreamcast & PS2 (toolchains réelles) | CI GitHub (`dreamcast`, `ps2`) | **L1** | Vert sur `main` (#3/#9/#10/#11/#12/#14/#20/#21) ; attendu sur PR `#25` |
| Dreamcast & PS2 (toolchains réelles) | CI GitHub (`dreamcast`, `ps2`) | **L1** | Vert sur `main` (#3/#9/#10/#11/#12/#14/#20/#21) ; attendu sur PR `#19` |

---

## 5. Points d'attention & Partage des tâches
1. **Issue `#17` (`agent:claude`, `platform:ps2`, `blocked`)** : Validation **PCSX2** en attente de BIOS humain (**L2**).
2. **Issue `#18` (`agent:gemini`, `platform:dc`)** : Validation émulateur **Flycast** avec capture (**L2**) ; le twiddling PVR2 est intégré dans `#25`.
3. **Issues `#22` & `#23` (`agent:claude`, `platform:ps2`)** : Capacités matérielles GS PS2 (texturing VRAM + `DRAW_STQ2_REGLIST`, dithering 4×4 `DIMX`/`DTHE`, fog `FOGCOL`/`XYZF2`).
4. **Issue `#26` (`agent:gemini`)** : Nouveau 8e mini-jeu 3D `Saut Laser` + ordre aléatoire Party Tour.
2. **Issue `#18` (`agent:gemini`, `platform:dc`)** : Validation émulateur **Flycast** avec capture (**L2**).
3. **Issues `#22` & `#23` (`agent:claude`, `platform:ps2`)** : Texturing VRAM (`#22` / PR `#27`), dithering 4×4 `DIMX`/`DTHE` + fog GS (`#23`).
4. **Issue `#25` (`agent:gemini`, `platform:dc`)** : Exploiter matériel PVR2 Dreamcast & OpenGL PC (`PR #28`).
1. **Issue `#17` (`agent:claude`, `platform:ps2`)** : Validation émulateur **PCSX2** avec capture pour passer `src/platform/ps2/*` en niveau **L2**.
2. **Issue `#18` (`agent:gemini`, `platform:dc`)** : Validation émulateur **Flycast** avec capture (**L2**) + twiddling textures carrées 64×64 PVR2.
3. **Issues `#22` & `#23` (`agent:claude`, `platform:ps2`)** : Capacités graphiques matérielles GS PS2 — texturing VRAM (`TEX0_1`/`TEX1_1` bilinéaire + `DRAW_STQ2_REGLIST` + police VRAM), dithering Bayer 4×4 (`DIMX`/`DTHE` pour `GS_PSM_16S`) et brouillard matériel (`FOGCOL`/`XYZF2`).
4. **Infra CI (`claude.yml`)** : `CLAUDE_CODE_OAUTH_TOKEN` reste à configurer côté repo GitHub pour activer `@claude` et `review-gemini` automatiquement.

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
- [2026-12-13] Claude #10 : PS2 multitap réel (XSIO2MAN/XMTAPMAN/XPADMAN + libmtap), joueurs 3 et 4, repli à 2 joueurs (niveau L1 via CI `ps2`)
- [2026-12-13] Claude #11 : PS2 son réel (rom0:LIBSD + audsrv.irx embarqué via bin2c, patch LMB), échantillons par frame selon PAL/NTSC (niveau L1 via CI `ps2`)
- [2026-12-13] Antigravity #12 : extension 2–8 joueurs, 3 nouveaux mini-jeux 3D (`bomb_tag`, `color_floor`, `king_hill`), alignement `tests/mock_sdk/dc` sur KallistiOS `60229d9` (#7), niveaux de preuve `L0`–`L3` (#8) (niveau L1 via CI run `49141309605`)
- [2026-12-13] Claude #14 : PS2 `PS2_MAX_QUADS` 512 → 1024 (HUD 8 joueurs tronqué), dépassements signalés, budget de rendu vérifié par `make test` (niveau L1 via CI `ps2`)
- [2026-12-13] Antigravity #20 : cache sommets + frustum culling 6 plans dans `sw_pipeline`, batching headers PVR + signalement dépassements + vbuf 1 Mo dans `render3d_dc`, tests frustum/cache (#15) (niveau L1 via CI run `49142330390`)
- [2026-12-13] Claude #21 : PS2 sprites HUD regroupés sous un seul tag GIF REGLIST (2 qwords/sprite au lieu de 3, ~18,2k → ~12,1k qwords HUD au pire cas 8J) (niveau L1 via CI `ps2`)
- [2026-12-13] Claude #22 : PS2 texturing GS en VRAM (upload PSMCT32 par DMA, TEX0_1/TEX1_1 bilinéaire, STQ perspective ST→RGBAQ→XYZ2, police en sprites UV `FST=1` NEAREST) ; repli Gouraud/glyphes si upload impossible (niveau L0 local, L1 attendu via CI `ps2` ; L2 non effectué, `GRAPH_ALIGN_BLOCK` non revérifié contre le vrai SDK)
- [2026-12-13] claude #27 : ps2 texturing — CLAMP_1 réécrit, TEXFLUSH après upload, alpha (a+1)>>1, garde HUD (revue grab-ia) (niveau L0, L1 à relire en CI)
- [2026-12-13] Claude #23 : PS2 dithering matériel 4x4 (DIMX écrit en brut, DTHE=1 en 3D / 0 au HUD) + brouillard GS (FOGCOL=couleur de fond, PRIM.FGE=1, F de XYZF2 via LUT exp(-(0.018·d)²), F=255 = sans brouillard) (niveau L0 local, L1 attendu via CI `ps2` ; L2 non effectué)
- [2026-12-13] Claude #27 (fusion main) : texturing STQ rebranché sur la bande de garde de #35 (S/T/Q interpolés au découpage, origine `PS2_GS_ORIGIN` pour triangles et sprites UV) ; harnais 200k triangles texturés : 0 coordonnée hors bande, UV dans l'enveloppe (niveau L0, L1 via CI `ps2`)
- [2026-12-13] Claude #30 (fusion main) : brouillard XYZF2 appliqué après découpage en bande de garde (F calculé sur 1/w interpolé) (niveau L0, L1 via CI `ps2`)
- [2026-12-13] Antigravity #28 : capacités graphiques PVR2 Dreamcast (twiddling Morton, `RGB565`/`ARGB1555`/`ARGB4444`, bilinéaire, `PVR_FOG_TABLE` synchronisé après `pvr_wait_ready()`) + OpenGL PC (`GL_LINEAR`, `GL_CLAMP` sur sprites/police, `GL_FOG`, `GL_SPECULAR`, `glDrawElements`, MSAA) + textures procédurales (#25) (niveau L0 local / L1 CI attendu)
- [2026-12-13] Antigravity (#26) : 8e mini-jeu 3D `mg_laser_sweep` (`Saut Laser`, 2-8 joueurs) + mélange Fisher-Yates déterministe du Party Tour (niveau L0 local / L1 CI attendu)
- [2026-12-13] Antigravity (#19) : mixeur audio virgule fixe Q16.16/Q8 sans float par échantillon + séquenceur chiptune procédural 4 canaux (`Menu`, `Action`, `Victory`), tests unitaires associés (niveau L0 local / L1 CI attendu)
- [2026-12-13] Antigravity (#31) : pré-culling AABB 8 coins, projection par sommet mise en cache et éclairage object-space/orthogonal dans `sw_pipeline.c` pour SH-4 & EE (niveau L0 local / L1 CI attendu)
- [2026-12-13] Claude #35 : PS2 origine GS corrigée (XYOFFSET 2048, image décalée) + découpage bande de garde (éventails parasites) d'après le premier test PCSX2 ; artefacts CI renommés par plateforme (niveau L1, L2 à reconfirmer)
- [2026-12-13] Claude #38 : PS2 test Z désactivé pendant `draw_clear` (le clear échouait sous GEQUAL : HUD/3D des frames précédentes restaient affichés, 2e test PCSX2) (niveau L1 via CI `ps2`)
