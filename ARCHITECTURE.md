# ARCHITECTURE — DreamCastagne

## 1. Principes directeurs
- **Langage** : C99 strict (`-std=c99 -Wall -Wextra -Werror`). Aucune extension POSIX (`M_PI`, `strdup`, `usleep`) dans `src/core/` ou `src/minigames/`.
- **Zéro asset externe** : Tous les maillages low-poly (`mesh.c`), textures RGBA8888 (`textures.c`, `font8x8.h`) et effets sonores (`audio_synth.c`) sont générés en mémoire au démarrage.
- **Zéro allocation dynamique en jeu** : Pas de `malloc`/`free` dans `update()` ni `render()`. Les mini-jeux utilisent un buffer d'état statique borné (`DCG_MINIGAME_STATE_MAX = 65536` octets) et les backends consoles utilisent des files de commandes statiques.
- **Séparation stricte des couches** :
  - `src/core/` : Types, maths 3D, collisions, RNG, entrées abstraites, pipeline T&L logiciel (`sw_pipeline`), synthé SFX, maillages/textures procéduraux, état global du party game (`game.c`).
  - `src/minigames/` : Mini-jeux indépendants implémentant `dcg_minigame_t` (`init`, `update`, `render`, `cleanup`) + registre central (`registry.c`).
  - `src/platform/pc/` : SDL2 + OpenGL 1.1/2.1 compatibilité (Linux & Windows).
  - `src/platform/dreamcast/` : KallistiOS (SH-4 + PowerVR2 + Maple/VMU + `snd_stream`).
  - `src/platform/ps2/` : ps2dev (`ps2sdk` : EE + GS via GIF/DMA + `libpad`/multitap + `audsrv`).
  - `tests/` : Tests unitaires & simulation headless (`test_core.c`) + mock headers KOS/ps2sdk (`mock_sdk/`) pour validation continue sur PC.

---

## 2. Contrats de rendu 3D & HUD 2D

### Coordonnées & Matrices
- **Repère monde** : main droite (OpenGL classique) : `+X` droite, `+Y` haut, `+Z` avant/vers caméra selon l'orientation ; par convention dans DreamCastagne, les vaisseaux et personnages regardent vers `+Z` pour `yaw = 0` (`forward = (sin(yaw), 0, cos(yaw))`).
- **Matrices** : `mat4_t` stocké en **column-major** (`m[col * 4 + row]`), directement compatible `glLoadMatrixf` et `sw_pipeline`.
- **Clip space** : `mat4_perspective` projette dans `[-w, +w]` (`z` dans `[-1, 1]` après division).

### Pipeline logiciel partagé (`sw_pipeline`)
- Sur **PC**, OpenGL 1.1/2.1 effectue T&L, clipping et éclairage `GL_LIGHT0` matériellement (ou via driver Mesa).
- Sur **Dreamcast** et **PlayStation 2**, `sw_pipeline_transform_mesh()` exécute :
  1. Multiplication `MVP = proj * view * model` et transformation des normales dans l'espace monde.
  2. Éclairage directionnel Lambert + ambiant par sommet (`v.color * tint * (ambient + diffuse * max(0, dot(N, L)))`), ou couleur brute si `R3D_FLAG_UNLIT`.
  3. **Clipping exact contre le near-plane** (`cw >= znear` et `cz >= -cw`) produisant 0, 1 ou 2 triangles — indispensable sur Dreamcast PowerVR qui utilise `1/W` comme profondeur et corrompt l'image si un sommet passe derrière `w <= 0`.
  4. Division perspective -> coordonnées écran (`640x480` sur DC, `640x448` sur PS2) et `inv_w = 1/cw`.
  5. Backface culling 2D par produit vectoriel écran (désactivé si `R3D_FLAG_DOUBLE_SIDED`).

### Spécificités consoles
- **Dreamcast (`render3d_dc.c`)** :
  - Textures converties en `PVR_TXRFMT_ARGB4444 | PVR_TXRFMT_NONTWIDDLED`.
  - Listes séparées `PVR_LIST_OP_POLY` (3D opaque, `z = inv_w`) et `PVR_LIST_TR_POLY` (3D translucide puis quads HUD 2D avec `z = 8.0f + idx * 0.001f`, supérieur à `1 / znear` max pour `znear >= 0.3f`).
- **PlayStation 2 (`render3d_ps2.c`)** :
  - Double-buffering `640x448` `GS_PSM_16S` + Z-buffer `GS_ZBUF_24` (même groupe de formats, GS manual §2.5.4), paquets GIF envoyés via `DMA_CHANNEL_GIF` (`GIF_FLG_PACKED` pour les registres `AD`, `GIF_FLG_REGLIST` 1 qword/sommet `RGBAQ+XYZ2` pour la géométrie).
  - Alpha GS normalisé sur `[0..128]` (`a >> 1`).
  - **Rendu de texte 2D PS2** : Pour garantir une lisibilité immédiate et éviter la gestion complexe de pages CLUT VRAM en v1, lorsque `r3d_draw_quad_2d` reçoit `tex == assets->tex_font`, `render3d_ps2.c` décode directement le glyphe dans `DCG_FONT8X8` et émet des `PRIM_SPRITE` non texturés (groupés par runs horizontaux). Les autres textures 3D restent en Gouraud coloré haute lisibilité ; un cache VRAM texturé pourra être ajouté ultérieurement sans modifier le contrat `render3d.h`.

### Coordonnées virtuelles 2D (`r3d_begin_2d`)
- Tous les appels 2D (`r3d_draw_quad_2d`, `r3d_draw_text_2d`, etc.) utilisent un espace virtuel fixe **`640 x 480`** (origine en haut à gauche), mis à l'échelle automatiquement sur chaque plateforme.
- L'atlas de police (`128 x 64`) contient 16 colonnes x 8 lignes de glyphes `8x8` couvrant ASCII `32..127` (`font8x8.h`, bit 7 = pixel le plus à gauche).

---

## 3. Contrat Audio
- `audio_synth.c` génère au démarrage 11 SFX rétro en PCM 16-bit mono `22050 Hz` (< 160 Ko de RAM totale) via oscillateurs (carré, triangle, sinus, bruit LFSR) et mixe jusqu'à 8 voix simultanées avec pitch fractionnaire.
- Chaque plateforme branche simplement son driver sur `audio_mixer_render(int16_t *out, int frames)` :
  - PC : callback SDL2 Audio (`SDL_LockAudioDevice` autour de `audio_mixer_play`).
  - Dreamcast : `snd_stream` avec `audio_update()` appelant `snd_stream_poll`.
  - PS2 : `audsrv_play_audio` par trame (repli silencieux si IRX absent).

---

## 4. Contrat Mini-Jeux (`src/core/minigame.h`)
Tout mini-jeu exporte un `const dcg_minigame_t` enregistré dans `src/minigames/registry.c` :
- `init(dcg_minigame_ctx_t *ctx)` : remet l'état à zéro dans `ctx->state` (`<= 65536` octets).
- `update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt)` : tick fixe `1/60s` ; positionne `ctx->result.finished = true` et remplit `rank[DCG_MAX_PLAYERS]` / `award_points[DCG_MAX_PLAYERS]` pour `ctx->player_count` joueurs (`2..8`, via `dcg_compute_rankings_count` ou `dcg_compute_rankings_from_scores`).
- `render(const dcg_minigame_ctx_t *ctx)` : passe 3D (`r3d_set_camera`, `r3d_set_light`, `r3d_draw_mesh`) puis passe HUD (`r3d_begin_2d`, ..., `r3d_end_2d`).
- `cleanup(dcg_minigame_ctx_t *ctx)` : libération éventuelle (aucune si état pur dans `ctx->state`).

---

## 5. Collaboration parallèle (Antigravity & Claude Opus)
- **Avant toute modification**, lire `ARCHITECTURE.md` et `COLLAB_STATUS.md`, et vérifier `git status` / `git log -n 10`.
- **Branches** : Antigravity utilise `feat/ag-*`, Claude Opus peut utiliser `feat/opus-*` ou des dossiers dédiés déclarés dans `COLLAB_STATUS.md`.
- **Commits atomiques** préfixés par domaine : `docs:`, `core:`, `pc:`, `dc:`, `ps2:`, `minigame:`, `test:`.
- **Contrats gelés** : Les headers de `src/core/` font foi. Toute modification de signature dans `src/core/*.h` doit être documentée dans `COLLAB_STATUS.md`.
