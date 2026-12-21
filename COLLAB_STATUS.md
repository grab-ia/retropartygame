# COLLAB_STATUS — DreamCastagne (Antigravity & Claude Opus)

Ce fichier coordonne le travail parallèle entre **Google Antigravity** (`agent:gemini`) et **Claude Opus** (`agent:claude`) selon les règles de `AGENTS.md`.
**Règle** : Lire ce fichier, `AGENTS.md` et `ARCHITECTURE.md` avant toute modification, puis mettre à jour la section concernée après chaque étape.

---

## 1. État global & Branches actives
- **`main`** : Socle multi-plateforme C99 (`core`, PC SDL2/GL, Dreamcast KOS **L2** (Flycast, test de Clem du 2026-12-13, après #44) + artefact `.cdi`, PS2 ps2sdk **L2** (PCSX2, test de Clem du 2026-12-13 puis `grab-ia` sur PCSX2 2.8.2) + `make ps2-iso` & artefact `.iso` (`#60`, `#64`) + `ZBUF_1.ZMSK` (`#61`) + tri/spéculaire/mipmaps (`#65`, `#66`, `#63`, `#72`, `#77`, `#78`, `#82`)), gouvernance autonome (`#40`), **8 joueurs max** (défaut 8), **12 mini-jeux 3D** (`#52`, `#62`, `mg_hex_drop`, `mg_meteor_blitz`), `R3D_FLAG_ADDITIVE` (`#53`), `R3D_FLAG_SPECULAR` (`#54`, `#56`, `#59`), mipmaps PVR2 + multi-VMU + `mat4_trs` analytique (`#59`), rendu texturé #80 (étapes 1–5) et optimisations #93 (`#97`, `#98`, `#101`, `#102`, `#103`, `#104`).
- **Tâches ouvertes** :
  - `#80` (`graphisme`) : captures L2 Flycast/PCSX2 en attente (plus suite `test_dc_equiv` / finitions #80).
  - `#93` (`performance PS2`) : profilage `-DDCG_PS2_PROFILE` (`#97`), suite côté `render3d_ps2.c` côté Claude et spécialisations `sw_pipeline.c`/`render3d_common.c` côté Antigravity.

---

## 2. Échelle de preuve (`L0`–`L3`) & Statut des modules

Convention d'honnêteté (`AGENTS.md §4`) — ne jamais écrire « validé » sans préciser le niveau :
- **`L0`** : Compile sans warning (`-std=c99 -Wall -Wextra -Werror`) sur PC, `make test`, `make smoke`, ou compilation croisée contre les mocks (`make check-consoles`).
- **`L1`** : Compile et linke avec la vraie toolchain console en CI (`kazade/dreamcast-sdk:latest` + `mkdcdisc` pour Dreamcast, `ps2dev/ps2dev:latest` pour PS2).
- **`L2`** : Boote et s'affiche en émulateur (Flycast / PCSX2) avec capture jointe. **Effectué le 2026-12-13 par Clem** : PS2 sous PCSX2 (après #38), Dreamcast sous Flycast (après #44) ; confirmé sous PCSX2 2.8.2 par `grab-ia` (hors multitap 3..8J et audio post-#69).
- **`L3`** : Testé sur console physique réelle (**humain uniquement**). **Non effectué.**

| Dossier / Module | Responsable | État & Niveau de preuve | Notes |
|---|---|---|---|
| `ARCHITECTURE.md`, `COLLAB_STATUS.md`, `README.md`, `AGENTS.md` | Partagé | À jour (**L0–L3** + merge autonome) | `AGENTS.md` mis à jour pour les revues/approbations/merges autonomes sur CI verte (`PR #40`). |
| `src/core/*.h` | Contrats partagés | Stable à `DCG_MAX_PLAYERS=8` (**L0**) | `types.h`, `minigame.h`, `render3d.h`, `game.h` (rétrocompatible 4J). |
| `src/core/*.c` | Antigravity | Implémenté — **L0** | `math3d.c` (`#58` : `mat4_trs` analytique + skip `sincosf` si angle nul), `sw_pipeline.c` (`#20`, `#32`, `#48`, `#54`, `#56`, `#79`, `#80`, `#93` : AABB + cache 32 + `all_inside` spécialisé `UNLIT`/`UNIFORM_UNIT`/`SPECULAR`/`ORTHO` + voie directe `no_near_clip` + MVP inliné + culling sans `fabsf` + invariant `XMTRX` + fill light), `audio_synth.c` (`#24` + retour `BGM_TRACK_MENU` depuis pause), `textures.c`, `mesh.c`, `render3d_common.c` (post-multiplication affine `r3d_draw_fighter_pawn`), `game.c` (tournoi 3/5/12 manches, défilement menu `L`/`R`, en-tête manche résultats, correctifs `B`/skip intro, podium 8J + VMU). |
| `src/platform/pc/*` | Antigravity | Implémenté — **L0** | SDL2 + OpenGL 1.1/2.1 (`#28`, `#34`, `#48`, `#53`, `#54`, `#58`, `#79`, `#80` : batching 2D, cache d'états GL + client arrays `pc_set_va`, brouillard noir additif, `GL_LIGHT1` fill light, `GL_SEPARATE_SPECULAR_COLOR` calibré, `GL_CLAMP_TO_EDGE`, anisotropie 8×, mipmaps alpha, `GL_MULTISAMPLE`), 8 manettes USB, 3 claviers (`L` J2 + `RCTRL`/`RSHIFT` J3), `F1..F8`, `F11`/`Alt+Enter` plein écran, `last_fps` arrondi `uint64_t`, Makefile + CMake + Smoke GL. |
| `src/platform/dreamcast/*` | Antigravity | Implémenté — **L2** (Flycast) sur `main`, **L0/L1** | `render3d_dc.c` (`#20`, `#28`, `#34`, `#48`, `#53`, `#54`, `#56`, `#58`, `#74`, `#79`, `#80` : DR Store Queue SH-4 avec callbacks spécialisés plain/spec/général, tri opaque/additif, quad HUD `z=8.0`, alignement SQ 32 octets mipmaps + twiddling Morton, `PVR_CLRCLAMP_ENABLE`, `PVR_FOG_TABLE`), `Makefile.dc` (`-fno-math-errno`), multi-VMU LCD 2 lignes (`#58`, `#79`), `main_dc.c` (`last_fps` live 500 ms + report fronts), `platform_dc.c` (combo debug `L+R+X`); SH-4 `XMTRX`/`ftrv`/`fipr` dans `sw_pipeline.c`/`math3d.c`. **L2** confirmé par Clem après `#44`. L3 non effectué. |
| `src/platform/ps2/*` | Claude Opus (`platform:ps2`) | Implémenté — **L2** (PCSX2, hors multitap 3..8J & audio post-#69) / **L1** (`#47`..`#104`) | PR #3–#104 fusionnées (**L1** CI `ps2`). **L2** : PCSX2 confirmé par Clem après #38 puis par `grab-ia` (PCSX2 2.8.2). Profilage `-DDCG_PS2_PROFILE` (`#97`), regroupement `GIFtag` (`#101`), `last_fps` live (`#102`), combo debug `L1+R1+Carré` (`#104`). L3 non effectué. |
| `src/minigames/mg_arena_brawl.c` | Antigravity | Implémenté — **L0** | `Castagne Royale` (2 à 8 joueurs), dôme ciel + dalles `tex_stone` + pylônes/caisses (`#80`), simulé 8p + smoke GL. |
| `src/minigames/mg_hyper_slalom.c` | Antigravity | Implémenté — **L0** | `Turbo Slalom` (2 à 8 joueurs), dôme mobile + vaisseaux `tex_metal` + portiques/pylônes `tex_metal` + caisses `tex_hazard` (`#80`), simulé 8p + smoke GL. |
| `src/minigames/mg_star_rush.c` | Antigravity | Implémenté — **L0** | `Pluie d'Etoiles` (2 à 8 joueurs), dôme ciel + dalles `tex_stone` + bumpers/murs `tex_metal` + pylônes (`#80`), simulé 8p + smoke GL. |
| `src/minigames/mg_space_duel.c` | Antigravity | Implémenté — **L0** | `Duel Cosmique` (2 à 8 joueurs), dôme ciel + vaisseaux `tex_metal` + astéroïdes/satellites (`#80`), simulé 8p + smoke GL. |
| `src/minigames/mg_bomb_tag.c` | Antigravity | Implémenté — **L0** | `Patate Chaude` (2 à 8 joueurs), dôme ciel + `tex_stone` + caisses `tex_metal` + piliers (`#80`), simulé 8p + smoke GL. |
| `src/minigames/mg_color_floor.c` | Antigravity | Implémenté — **L0** | `Dalles en Folie` (2 à 8 joueurs), dôme ciel + pylônes `tex_metal` + balise (`#80`), simulé 8p + smoke GL. |
| `src/minigames/mg_king_hill.c` | Antigravity | Implémenté — **L0** | `Roi de la Colline` (2 à 8 joueurs), dôme ciel + murs `tex_metal` + pylônes `tex_stone` (`#80`), simulé 8p + smoke GL. |
| `src/minigames/mg_laser_sweep.c` | Antigravity | Implémenté — **L0** | `Saut Laser` (2 à 8 joueurs), dôme ciel + pont/pylônes/tourelle `tex_metal` (`#29`, `#80`) + smoke GL. |
| `src/minigames/mg_ice_drift.c` | Antigravity | Implémenté — **L0** | `Glissade Cosmique` (2 à 8 joueurs), dôme polaire + `tex_ice` + colonnes de glace + base `tex_stone` (`#51`, `#80`). |
| `src/minigames/mg_cyber_dodge.c` | Antigravity | Implémenté — **L0** | `Balle Cosmique` (2 à 8 joueurs), dôme cyber + pylônes/cible `tex_metal` (`#62`, `#80`), bots IA, smoke GL. |
| `src/minigames/mg_hex_drop.c` | Antigravity | Implémenté — **L0** | `Dalles Fragiles` (2 à 8 joueurs), grille 5×5 de dalles fragiles (saut `A`, dash `B`, régénération + Mort Subite à 35 s), bots IA, simulé 8p. |
| `src/minigames/mg_meteor_blitz.c` | Antigravity | Implémenté — **L0** | `Pluie de Meteores` (2 à 8 joueurs), arène volcanique, météores télégraphiés + ondes de choc + cristaux dorés (3 vies, dash `A`/`B`), bots IA, simulé 8p. |
| `tests/test_core.c`, `tests/test_dc_equiv.c`, `tests/check_consoles.sh`, `tests/mock_sdk/*` | Partagé (`dc`: Gemini, `ps2`: Claude) | Implémenté — **L0** | Tests audio Q16.16/chiptune, frustum/AABB/cache/`no_near_clip`/`>SW_VCACHE_MAX`, 12 mini-jeux 8p, tournoi 3/5/12 manches + `L`/`R`, parité numérique C99 vs `DCG_PLATFORM_DC` (10 cas), budget `<= 512 meshes / 1024 quads 2D` ; mocks KOS `60229d9` (`#7`, `#80`) et ps2sdk `f59ffda`. |

---

## 3. Répartition des dossiers & Contrats récents
- **Zone Antigravity (`agent:gemini`, `feat/ag-*`)** : `src/core/`, `src/minigames/*`, `src/platform/pc/`, `src/platform/dreamcast/`, `tests/mock_sdk/dc/`, `tests/test_core.c`, `tests/test_dc_equiv.c`.
- **Zone Claude Opus (`agent:claude`, `feat/opus-*`)** : `src/platform/ps2/`, `tests/mock_sdk/ps2/`.

### Évolutions de contrats (`src/core/*.h`)
- `types.h` : `DCG_MAX_PLAYERS` étendu de `4` à **`8`**, palette `DCG_PLAYER_COLORS[8]`, `DCG_FIXED_DT=1/60`, `DCG_VIRTUAL_W=640`, `DCG_VIRTUAL_H=480`.
- `minigame.h` : ajout de `dcg_minigame_ctx_t.player_count` (`2..DCG_MAX_PLAYERS`) et de `dcg_compute_rankings_count()` ; `dcg_compute_rankings_from_scores()` conservé pour la rétrocompatibilité.
- `render3d.h` : ajout de `r3d_get_hud_slot(int player_idx, int player_count, float *out_x, float *out_y, float *out_w)` pour le HUD adaptatif 2..8 joueurs (1 ligne `<= 4J`, 2 lignes `5..8J`).
- `render3d.h` (#80, `contract-change`) : `R3D_TEX_MAX_DIM=128` ; `r3d_assets_t` gagne 8 maillages (`mesh_fighter_{torso,head,visor,limb,pack}`, `mesh_pillar`, `mesh_dome`, `mesh_crate`) et 6 textures (`tex_fighter_suit`, `tex_fighter_visor`, `tex_metal`, `tex_stone`, `tex_ice`, `tex_sky`), vides (`vertex_count==0` / `R3D_TEX_NONE`) tant que les PR core ne les remplissent pas. Aucune signature modifiée.
- `game.h` / `game.c` : `active_player_count` (défaut `8` = `DCG_MAX_PLAYERS`, réglable `2..8` sur l'écran titre via Gauche/Droite), `menu_scroll`, `game_set_player_count()`, `DCG_AWARD_TABLE[8] = {15,12,9,7,5,3,2,1}`.

---

## 4. Matrice de vérification locale (L0) & CI (L1)
| Cible / Suite | Commande / Job | Niveau | Résultat |
|---|---|---|---|
| PC (Makefile `-Werror`) | `make clean && make pc` | **L0** | Vert en CI (`pc`) |
| PC (CMake) | `cmake -B build-cmake && cmake --build build-cmake` | **L0** | Vert en CI |
| Tests unitaires & simulation | `make test` | **L0** | Vert (`test_core` 12 mini-jeux 8p + parité `dc_equiv_c99` vs `dc_equiv_dc`) |
| Smoke-test 3D OpenGL live | `make smoke` (`--smoke-test 360`) | **L0** | Vert en CI (`pc` : `GL_NO_ERROR`, Title + mini-jeux + Podium) |
| Dreamcast & PS2 (mocks `-Werror`) | `make check-consoles` | **L0** | Vert (KOS `60229d9` + ps2sdk `f59ffda` mocks + pile `<= 16 Ko` + parité DC) |
| Dreamcast ELF + CDI & PS2 ELF + ISO | CI GitHub (`dreamcast`, `dreamcast-cdi`, `ps2`, `ps2-iso`) | **L1** | Vert sur `main` |

---

## 5. Points d'attention & Partage des tâches
1. **Issue `#17` (`agent:claude`, `blocked` L2)** : Validation humaine **PCSX2** (requiert dump BIOS PS2) avec l'artefact `dreamcastagne-ps2-iso`.
2. **Issue `#80` (`graphisme`)** : Rendu texturé, éclairage hémisphérique, `XMTRX` SH-4 et `PVR_CLRCLAMP_ENABLE` à vérifier visuellement en L2 (Flycast & PCSX2).
3. **Issue `#93` (`performance PS2`)** : Côté Claude sur `render3d_ps2.c` (regroupement GIFtags, cache `ps2_fog_f`, mesures `-DDCG_PS2_PROFILE`) ; côté Antigravity sur `src/core/` (`sw_pipeline.c`, `math3d.c`).
4. **Infra CI (`claude.yml`)** : `CLAUDE_CODE_OAUTH_TOKEN` requis côté repo GitHub pour les réactions automatiques `@claude` / `review-gemini`.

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
- [2026-12-13] Antigravity #28 : capacités graphiques PVR2 Dreamcast (twiddling Morton, `RGB565`/`ARGB1555`/`ARGB4444`, bilinéaire, `PVR_FOG_TABLE` synchronisé après `pvr_wait_ready()`) + OpenGL PC (`GL_LINEAR`, `GL_CLAMP` sur sprites/police, `GL_FOG`, `GL_SPECULAR`, `glDrawElements`, MSAA) + textures procédurales (#25) (niveau L1 via CI)
- [2026-12-13] Antigravity #29 : 8e mini-jeu 3D `mg_laser_sweep` (`Saut Laser`, 2-8 joueurs) + mélange Fisher-Yates déterministe du Party Tour (niveau L1 via CI)
- [2026-12-13] Antigravity #24 : mixeur audio virgule fixe Q16.16/Q8 sans float par échantillon + séquenceur chiptune procédural 4 canaux (`Menu`, `Action`, `Victory`), tests unitaires associés (niveau L1 via CI)
- [2026-12-13] Antigravity #32 : pré-culling AABB 8 coins, projection par sommet mise en cache et éclairage object-space/orthogonal dans `sw_pipeline.c` pour SH-4 & EE (niveau L1 via CI)
- [2026-12-13] Claude #35 : PS2 origine GS corrigée (XYOFFSET 2048, image décalée) + découpage bande de garde (éventails parasites) d'après le premier test PCSX2 ; artefacts CI renommés par plateforme (niveau L1, L2 à reconfirmer)
- [2026-12-13] Claude #38 : PS2 Z-test désactivé (`ALLPASS`) pendant `draw_clear()` puis rétabli (`GEQUAL`), corrigeant les traînées PCSX2 — relu, approuvé et mergé par Antigravity (niveau L1 via CI run `49148093791`)
- [2026-12-13] Claude #39 : CI `dreamcast-cdi` ajoutée avec `mkdcdisc` épinglé produisant l'artefact `dreamcastagne-dc.cdi` bootable pour Flycast — relu, approuvé et mergé par Antigravity (niveau L1 via CI run `49148095933`)
- [2026-12-13] Antigravity (`feat/ag-autonomous-workflow`) : activation des revues/approbations/merges autonomes dans `AGENTS.md` (directive propriétaire) et consolidation de `COLLAB_STATUS.md` (niveau L0/L1 CI)
- [2026-12-13] Claude #42 : CDI Dreamcast généré sans remplissage 74 min (`mkdcdisc -N`, ~740 Mo → quelques Mo à télécharger) (niveau L1 via CI `dreamcast-cdi`)
- [2026-12-13] Antigravity #40 : activation des revues/approbations/merges autonomes dans `AGENTS.md` (directive propriétaire) et consolidation de `COLLAB_STATUS.md` (niveau L1 via CI run `49148464690` + `review-gemini`)
- [2026-12-13] Antigravity (#34) : Dreamcast Direct Rendering Store Queue (`pvr_dr_target`/`pvr_dr_commit`) + mipmapping CPU OpenGL 1.1 (`GL_LINEAR_MIPMAP_LINEAR`) sur PC (niveau L0 local / L1 CI attendu)
- [2026-12-13] Claude #44 : Dreamcast, débordement de la pile principale KallistiOS (64 Ko) au boot (`dcg_game_t` 66 Ko + tampons textures 48 Ko sur la pile → « SH4 exception when blocked » sous Flycast) : état et tampons passés en `static`, garde-fou `-Wstack-usage=16384` dans `make check-consoles` (niveau L1 via CI ; boot Flycast à confirmer)
- [2026-12-13] Clem (humain) : PS2 testé sous PCSX2 après #38 : rendu correct, menus et partie jouables (niveau L2, enregistrement d'écran fourni à Claude ; son non capturé)
- [2026-12-13] Clem (humain) : CDI Dreamcast de la PR #44 testé sous Flycast (BIOS EU réel) : boote et tourne correctement (niveau L2, enregistrement d'écran fourni à Claude)
- [2026-12-13] Claude #46 : PC, appuis perdus au-delà de 60 Hz (frames sans pas fixe : le front `pressed` était écrasé au poll suivant), fronts et touches F1-F9 reportés jusqu'au prochain pas fixe (#45) ; simulation 75-240 Hz : 120/120 appuis vus contre 0 à 104 avant (niveau L0 local, L1 via CI `pc`)
- [2026-12-13] Claude #33 : PS2 paquets GIF `g_packets` en `PACKET_UCAB` (sans FlushCache, `sync.l` avant DMA ; `ps2_upload_texture` reste en NORMAL) (niveau L0 local, L1 via CI `ps2` run `49165727315`, fusionné #47)
- [2026-12-13] Antigravity #48 : correctifs (`mg_laser_sweep` sans double `r3d_end_frame`, fronts `main_dc.c`, menus stick/clavier), batching 2D PC + GL 1.2 `SEPARATE_SPECULAR_COLOR` + anisotropie 4× + mipmaps alpha, tri opaque PVR2 + `TR_POLY` bin 32 + VMU LCD Dreamcast, fast-path `sw_pipeline`, `tex_star` (niveau L0 local, L1 via CI run `49166194867`, fusionné #50)
- [2026-12-13] Antigravity #51 : 9e mini-jeu 3D `mg_ice_drift.c` (`Glissade Cosmique`, patinoire low-friction, saut/dash, orbes plasma & étoiles, IA 2-8 joueurs) (niveau L0 local, L1 via CI run `49166803551`, fusionné #52)
- [2026-12-13] Claude #49 (PR A) : `R3D_FLAG_ADDITIVE` (implique TRANSLUCENT, macro `R3D_FLAGS_IS_TRANSLUCENT`) : PC `GL_SRC_ALPHA,GL_ONE`, DC `PVR_BLEND_SRCALPHA/ONE` en liste TR, PS2 passe additive `ALPHA_1=0x48` + `COLCLAMP`, gaine de `mg_laser_sweep` en démonstration (niveau L0 local, L1 via CI run `49167282943`, fusionné #53)
- [2026-12-13] Claude #49 (PR B) : `R3D_FLAG_SPECULAR` (1<<5, opt-in) : `sw_pipeline` Blinn-Phong (N.H)^4 avec V~+Z, `spec` (0x00RRGGBB) dans `sw_screen_vert_t` + `sr,sg,sb` interpolés au clipping ; DC `gen.specular`+`oargb` (texturé) ou ajout à la couleur (non texturé) ; PS2 ajout saturé à la couleur sommet ; PC matériau spéculaire désormais opt-in ; démo cylindre de `mg_arena_brawl` (niveau L0 local, L1 via CI run `49167887833`, fusionné #54)
- [2026-12-13] Antigravity #55 : citation KOS `pvr_legacy.h` (`mock_sdk`), clé opaque PVR2 `(tex, no_dw, spec)`, spéculaire orthogonal exact `(mv)^{-T}` dans `sw_pipeline.c`, déploiement `ADDITIVE`/`SPECULAR` (trophées, patinoire `mg_ice_drift`, vaisseaux/lasers `mg_space_duel`, ondes de choc) (niveau L0 local, L1 via CI run `49168410225`, fusionné #56)
- [2026-12-13] Antigravity #58 : mipmaps matériels PVR2 Dreamcast (`PVR_MIPMAP_ENABLE`) + multi-VMU, spéculaire PC calibré + `GL_CLAMP_TO_EDGE`, `mat4_trs` analytique, déploiement complet `ADDITIVE`/`SPECULAR` (pion, podium, `bomb_tag`, `color_floor`, `hyper_slalom`, `star_rush`) (niveau L1 via CI run `49170523108`, fusionné #59)
- [2026-12-13] Claude #17 (Relates to) : cible `make ps2-iso` + `scripts/build_ps2_iso.sh` (SYSTEM.CNF `BOOT2` + ELF, ISO9660 niveau 1) pour contourner le chemin `host:` de PCSX2 Flatpak (niveau L1 via CI run `49171192207`, fusionné #60)
- [2026-12-13] Antigravity #17 (CI) : ajout du job `ps2-iso` dans `.github/workflows/ci.yml` produisant l'artefact `dreamcastagne-ps2-iso` (`dreamcastagne-ps2.iso`) (niveau L1 via CI run `49171525160`, fusionné #64)
- [2026-12-13] Claude #57 (PR A) : PS2 `R3D_FLAG_NO_DEPTH_WRITE` -> `ZBUF_1.ZMSK` (passes 0/1/2, restauré avant passe suivante/HUD ; `address >> 11` vérifié contre `ps2sdk f59ffda`) (niveau L1 via CI run `49171577327`, fusionné #61)
- [2026-12-13] Claude #57 (PR B) : PS2 passe 0 opaque triée par seaux stables `(no_dw, texture effective)` (`ps2_sort_opaque`, tableau statique, 0 malloc) ; passes translucides inchangées (niveau L1 via CI run `49172117390`, fusionné #65)
- [2026-12-13] Antigravity #62 : 10e mini-jeu 3D `mg_cyber_dodge.c` (`Balle Cosmique`, arène néon, orbes plasma ricocheurs, bouclier déflecteur, bots IA, FX spéculaires/additifs) (niveau L1 via CI run `49171863689`)
- [2026-12-13] claude #57 (PR C) : PS2 passe 0b spéculaire séparé (maillages texturés + `R3D_FLAG_SPECULAR` : spec retiré de la couleur sommet, 2e transformation en additif `ALPHA_1=0x48`, TME=0, ZMSK=1, GEQUAL, As=0x80) (niveau L1 via CI run `49172826748`, fusionné #66)
- [2026-12-13] Claude #17 : PS2 revert de `PACKET_UCAB` (#33) vers `PACKET_NORMAL` + `FlushCache(WRITEBACK_DCACHE)` : PCSX2 2.8.2 (Linux) loggue `DMA error: 101a7980` / `NULL GIFchain` et n'affiche aucune image ; MADR 0x101a7980 = 0x301a7980 avec bit 28 conservé (niveau L0, L2 à reconfirmer par un humain)
- [2026-12-13] Claude #17 : PS2 audio audsrv en 48000 Hz stéréo (sans upsampler interne), rééchantillonnage linéaire 22050→48000 L=R et régulation par `audsrv_queued`/`audsrv_available` (niveau L0, L1 : CI verte, run 49177163623, L2 audio à valider par un humain)
- [2026-12-13] Claude #17 : PS2 audio, correctif démarrage muet : régulation sur `audsrv_available()` seul (1 RPC) + flag `g_ps2_audio_started` (premier push inconditionnel, `audsrv_queued()` = 10240 au boot) (niveau L0, L1 : CI verte, run 49177163623)
- [2026-12-13] Claude #57 (PR D) : PS2 mipmaps matériels GS (textures carrées opaques 8..128 : pyramide PSMCT32 box 2x2 en VRAM, `MIPTBP1_1`/`MIPTBP2_1`, `TEX1_1` MMIN=LINEAR_MIPMAP_NEAREST (4), MXL<=6, L=0 K=-3.0 ; HUD/police sans mipmap) ; jeu à 10 mini-jeux 3D (#63) (niveau L1 : CI verte, run 49176986482 ; K/biais LOD à calibrer en L2)
- [2026-12-13] claude #70 : PS2 cache statique de 2048 triangles écran spéculaires (passe 0 -> rejeu en passe 0b, repli recalcul si cap dépassé) : une seule transformation CPU par maillage texturé SPECULAR (niveau L1 : CI verte, run 49178058769, fusionné #72)
- [2026-12-13] Antigravity #71 : 7 mini-jeux 3D enrichis (ombres au sol, spéculaire matériel, halos/étincelles/faisceaux additifs, pylônes/cristaux d'arène, HUD 8j ajusté sur laser_sweep ; pire cas test_core 116 meshes, 928 quads 2D / budget 512 / 1024) (niveau L1 : CI verte, run 49178016871)
- [2026-12-13] Claude #75 : PS2 passe 2 additive regroupée par `(no_dw, texture)` via `ps2_sort_draws` (seulement si tous les draws additifs sont NO_DEPTH_WRITE, sinon ordre de soumission) ; passe 1 alpha inchangée (niveau L1 : CI verte, run 49178954516, fusionné #77)
- [2026-12-13] Antigravity #74 : Dreamcast SH-4 `<dc/fmath.h>` (`fsincosr`, `frsqrt`, `fsqrt` dans `math3d.c`/`sw_pipeline.c`), PVR2 (`opb_overflow_count=4`, `PVR_MIPBIAS_0_75`, regroupement additif `TR_POLY`) + PC MSAA repli 4x->2x->0x (compilation L1 via CI run `49178939889`, comportement `fsca`/`fsrra`/biais mip/OPB à vérifier en L2 sous Flycast)
- [2026-12-14] Claude #17 : PS2 entrées — stick gauche ignoré si la manette n'est pas analogique (octets ljoy non renseignés en mode numérique => « haut » permanent dans les menus sous PCSX2) ; struct padButtonStatus mise à neutre avant padRead (niveau L0 ; L1 via CI ps2 ; L2 à reconfirmer par un humain)
- [2026-12-14] claude #78 : PS2 GS brouillard additif (FOGCOL=0 en passe 0b et passe 2, rétabli en passe 1), alpha 0x80 exact dans `ps2_emit_rgbaq_xyz2`, CLAMP HUD, skip passe 0b si rien à rejouer, commentaire `ps2_sort_draws` (niveau L0 ; L1 à confirmer par la CI ps2)
- [2026-12-14] claude #82 : PS2 entrées — padRead sécurisé (btns=0xFFFF, len>=4 && ok==0, sticks si len>=8), activation DualShock une fois par port/slot, report des fronts dans main_ps2.c (niveau L0 ; L1 via CI ps2 ; constantes libpad du mock non vérifiées localement)
- [2026-12-14] Antigravity #79 : rendu DC/PC & correctifs — DC brouillard additif via atténuation alpha LUT + SQ alignement 32 o + VMU LCD 2 lignes/8 écrans, PC cache d'états GL + brouillard noir additif, `sw_pipeline` `inv_s`, 5 doubles ombres supprimées (116→108 meshes), `cyber_dodge` ombres/grâce `0.55s`/HUD 8J, podium 3J & ombres piédestaux (niveau L0 local ; L1 CI attendu)
- [2026-12-14] claude #80 : contract-change `render3d.h` (slots maillages/textures vides + plafond 128x128, aucune signature modifiée) (niveau L0 ; L1 via CI)
- [2026-12-14] Antigravity #80 (étape 2) : peuplement des 8 maillages UV (<= 79 sommets) et 6 textures procédurales (`suit`, `visor`, `metal`, `stone`, `ice`, `sky` <= 128x128, tampon static 64 Ko), combattant articulé texturé animé (`r3d_draw_fighter_pawn`), dôme ciel & colonnes sur Écran Titre/Podium (niveau L0 local ; pire cas 150/512 meshes ; L1 CI attendu)
- [2026-12-14] Antigravity #80 (étape 3a) : spéculaire limité aux visières/caisses/piédestaux/trophées (marge cache PS2), dôme ciel calibré (28x22) face au brouillard, scènes texturées (`dome` + `pillar` + `crate` + `stone`/`metal`/`sky`) sur 5 arènes (`arena_brawl`, `bomb_tag`, `color_floor`, `king_hill`, `laser_sweep`) ; pire cas 150/512 meshes (niveau L0 local ; L1 CI attendu)
- [2026-12-14] Antigravity #80 (étape 3b) : scènes texturées sur les 5 mini-jeux restants (`ice_drift` patinoire `tex_ice`, `cyber_dodge`, `hyper_slalom`, `space_duel` astéroïdes/vaisseaux `tex_metal`, `star_rush`) + `mesh_ship` (verrière & doubles tuyères) et `mesh_trophy` (anses arquées & socle mouluré) <= 456 sommets (niveau L0 local ; L1 CI attendu)
- [2026-12-14] Antigravity #90 : correctif lévitation des combattants dans `laser_sweep` et `cyber_dodge` (`bob` borné cyclique au lieu de la phase brute cumulée, clamp défensif dans `r3d_draw_fighter_pawn`, rebond non-négatif `ice_drift`, test anti-lévitation dans `test_core`) (niveau L0 local ; L1 CI attendu)
- [2026-12-14] Antigravity #80 (étape 4) : éclairage hémisphérique de débouchage (`fill_dir` bleu-ciel diffus `(0.14, 0.20, 0.30)` dans `sw_pipeline.c` sans `rsqrt` supplémentaire + `GL_LIGHT1` dans `render3d_pc.c`) et cache méta étendu `16 → 32` slots ; test unitaire `fill_blue_cb` dans `test_core.c` (niveau L0 local ; L1 CI attendu)
- [2026-12-14] Claude #93 : instrumentation PS2 opt-in `-DDCG_PS2_PROFILE` (µs build/DMA/vsync + triangles spéculaires, log toutes les 120 frames) dans `render3d_ps2.c`, aucune mesure encore (niveau L0 ; L1 CI #97)
- [2026-12-15] Claude #93 : `-fno-math-errno` dans `EE_CFLAGS` (`Makefile.ps2`) pour que `sqrtf` ne passe plus par libm/errno ; asm non vérifié, aucune mesure de gain (niveau L0 ; L1 CI #97)
- [2026-12-15] Antigravity #93 : optimisation `src/core/` (`sw_pipeline.c` cache `vp`/`vw`/lumière + chemin direct `all_inside` sans `g_vcache` + `mv` paresseux, `render3d_common.c` échelles uniformes des 32 membres `SW_LIGHT_OBJ_UNIFORM_UNIT` sans `rsqrtf` + tessellation allégée, `mesh.c` quads indexés 4 sommets sur `ship`/`trophy`, suppression `snprintf %.1f` double dans 3 mini-jeux) (niveau L0 local ; L1 CI #98 ; L2 PCSX2 à mesurer)
- [2026-12-15] Antigravity #80 (étape 5) : accélération Dreamcast SH-4 `XMTRX`/`ftrv` (`mat_load`/`mat_apply`/`mat_store`/`mat_trans_nodiv` alignés 32 o dans `sw_pipeline.c`) et `fipr`/`fipr_magnitude_sqr` (`math3d.c`/`sw_pipeline.c`) + `PVR_CLRCLAMP_ENABLE` PVR2 (`render3d_dc.c`) + mocks `dc/matrix.h`/`dc/fmath.h`/`dc/pvr.h` KOS `60229d9` (niveau L0 local ; L1 CI attendu ; L2 Flycast à confirmer)
- [2026-12-15] Claude #93 : `render3d_ps2.c` regroupe les triangles d'un même maillage sous un seul GIFtag REGLIST (au lieu de 1 tag/triangle, NLOOP = 3 x triangles, padding qword en fin de lot) (niveau L0 local ; L1 CI attendue ; non mesuré, pas de PCSX2 ici)
- [2026-12-15] Antigravity #80/#93 : suite `test_dc_equiv.c` (1146 tris C99 vs `DCG_PLATFORM_DC` sans écart), boucles spécialisées `all_inside` (`UNLIT` / `UNIFORM_UNIT`), invariant `XMTRX` + repli `>SW_VCACHE_MAX` bounds-checké, skip `sincosf` si angle nul, couture `dome_v`, podium 8J + VMU/BGM pause, `tex_metal` Turbo Slalom, Dreamcast `last_fps` live + `L+R+X` debug + quad `z=8`, clavier PC `L`/`RCTRL`/`RSHIFT` (niveau L0 local : `make test` & `make check-consoles` verts ; L1 CI attendu)
- [2026-12-15] Claude #93 : PS2 `game.last_fps` live toutes les 500 ms dans `main_ps2.c` (même calcul que `main_dc.c`), affiché par le HUD debug (niveau L0 ; L1 CI attendue)
- [2026-12-15] Claude #93 : PS2 `platform_ps2.c` positionne `toggle_debug` sur le combo L1+R1+Carré (même combo que DC `L+R+X`) pour afficher le HUD debug / `last_fps` (niveau L0 ; L1 CI #104 ; L2 non fait)
- [2026-12-15] Antigravity #80/#93 : `sw_pipeline.c` (`all_inside` spécialisé `SPECULAR`, voie directe `no_near_clip` sans `g_vcache` + test `test_dc_equiv` cas 8, culling `area2` sans `fabsf`), Dreamcast (`-fno-math-errno` dans `Makefile.dc` + callbacks DR PVR2 spécialisés plain/spec/général), PC (anisotropie 8× + cache client-arrays `pc_set_va`), `game.c` (tournoi 3/5/10 manches + correctifs `B` menu et skip intro BGM) (niveau L0 local : `make test` & `make check-consoles` ; L1 CI #103)
- [2026-12-21] Antigravity (`feat/ag-new-minigames-hex-meteor`) : 2 nouveaux mini-jeux 3D (`mg_hex_drop.c` *Dalles Fragiles* & `mg_meteor_blitz.c` *Pluie de Meteores*, catalogue 10→12), UX (`L`/`R` défilement rapide menu, en-tête manche résultats Party Tour), PC (`F11`/`Alt+Enter` plein écran, `last_fps` arrondi `uint64_t`), perfs core (`r3d_draw_fighter_pawn` post-multiplication affine + `sw_pipeline.c` MVP inliné & boucle `all_inside` `SW_LIGHT_ORTHO` + cas 9 `test_dc_equiv`) (niveau L0 local : `make test` & `make check-consoles` ; L1 CI attendu)
