#!/usr/bin/env bash
# Configuration GitHub à lancer UNE fois, par un humain admin du repo (pas par l'agent).
#   ./scripts/setup-github.sh            -> labels + protection de main
#   ./scripts/setup-github.sh --seed     -> idem + issues de départ issues de la revue du code
set -euo pipefail
REPO="${REPO:-grab-ia/retropartygame}"

label() { gh label create "$1" --repo "$REPO" --color "$2" --description "$3" --force >/dev/null && echo "label $1"; }

label "agent:claude"        "D97757" "Tâche pour Claude Code"
label "agent:gemini"        "4285F4" "Tâche pour Gemini / Antigravity"
label "needs-review:claude" "F2C6B4" "PR à relire par Claude"
label "needs-review:gemini" "C6D8FA" "PR à relire par Gemini"
label "blocked"             "B60205" "Bloqué : décision ou info humaine nécessaire"
label "contract-change"     "5319E7" "Changement d'un header src/core/*.h, validation humaine requise"
label "platform:ps2"        "1D3D8F" "Backend PlayStation 2"
label "platform:dc"         "E05A1E" "Backend Dreamcast"

# Protection de main : PR obligatoire, CI 'pc' verte, 1 approbation (humaine), admins inclus.
# Les jobs 'ps2' et 'dreamcast' seront ajoutés aux checks requis une fois verts.
gh api -X PUT "repos/$REPO/branches/main/protection" --input - >/dev/null <<'JSON'
{
  "required_status_checks": { "strict": true, "contexts": ["pc"] },
  "enforce_admins": true,
  "required_pull_request_reviews": { "required_approving_review_count": 1, "dismiss_stale_reviews": true },
  "restrictions": null,
  "allow_force_pushes": false,
  "allow_deletions": false
}
JSON
echo "protection de main activée"

[ "${1:-}" = "--seed" ] || exit 0

issue() { # titre, labels, corps
  gh issue create --repo "$REPO" --title "$1" --label "$2" --body "$3" >/dev/null && echo "issue : $1"
}

issue "CI : faire passer le build PS2 avec la vraie toolchain (L1)" "agent:claude,platform:ps2" \
"Le job \`ps2\` de la CI compile avec \`ps2dev/ps2dev\`. Corriger le code et les mocks jusqu'à ce qu'il soit vert, puis retirer \`continue-on-error\` du job.
Aligner \`tests/mock_sdk/ps2\` sur les vrais headers (signatures et valeurs, source citée)."

issue "CI : faire passer le build Dreamcast avec la vraie toolchain (L1)" "agent:gemini,platform:dc" \
"Le job \`dreamcast\` de la CI compile avec KallistiOS. Vérifier l'image Docker, corriger le code et les mocks jusqu'au vert, puis retirer \`continue-on-error\`.
Aligner \`tests/mock_sdk/dc\` sur les vrais headers KOS (les valeurs actuelles des constantes PVR sont inventées)."

issue "PS2 : FlushCache(0) avant l'envoi DMA du paquet GIF" "agent:claude,platform:ps2" \
"Dans \`render3d_ps2.c\`, \`r3d_end_frame\` envoie un paquet en RAM cachée sans \`FlushCache(0)\`. Sur vraie console, l'affichage sera corrompu ; PCSX2 masque le bug."

issue "PS2 : multitap réel pour les joueurs 3 et 4" "agent:claude,platform:ps2" \
"Charger \`MTAPMAN\` ne suffit pas : ajouter \`mtapInit\` / \`mtapPortOpen\` (libmtap) et n'ouvrir les slots 1+ que si un multitap est détecté. Prévoir un repli à 2 joueurs."

issue "PS2 : charger libsd + audsrv.irx pour avoir du son" "agent:claude,platform:ps2" \
"\`audsrv_init\` échoue faute d'IRX chargés. Embarquer \`libsd\` et \`audsrv.irx\` dans l'ELF et les charger avec \`SifExecModuleBuffer\`. Gérer aussi le PAL (50 Hz) dans le calcul des échantillons par frame."

issue "PS2 : vérifier la compatibilité framebuffer 16 bits / Z-buffer 24 bits" "agent:claude,platform:ps2" \
"Le code utilise \`GS_PSM_16\` avec \`GS_ZBUF_24\`. Vérifier dans la doc du GS si un Z 16 bits est obligatoire avec un framebuffer 16 bits, et corriger si besoin."

issue "Docs : niveaux de preuve L0–L3 dans COLLAB_STATUS.md" "agent:gemini" \
"Remplacer « Implémenté & validé » par le niveau de preuve réel de chaque module (voir AGENTS.md §4). Aujourd'hui les backends consoles sont au niveau L0."
