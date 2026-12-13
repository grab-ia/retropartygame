# Pack de démarrage — Claude Code autonome sur DreamCastagne

## Contenu

| Fichier | Rôle |
|---|---|
| `AGENTS.md` | Règles communes à Claude et Gemini : file de tâches, branches, niveaux de preuve L0–L3, revue croisée |
| `CLAUDE.md` | Importe `AGENTS.md` + `ARCHITECTURE.md`, ajoute les consignes propres à Claude |
| `.claude/settings.json` | Permissions (allow/deny), status line et hooks |
| `.claude/statusline.sh` | Affiche la conso 5 h / 7 j / contexte et l'enregistre pour le garde-fou |
| `.claude/hooks/usage-guard.sh` | **Coupe Claude au-delà de 80 %** de la fenêtre 5 h (et 95 % de la semaine) |
| `.claude/hooks/usage-lib.sh` | Fonctions communes du garde-fou |
| `.claude/hooks/protect-git.sh` | Bloque push sur main, push forcé, merge, suppression de branches |
| `.claude/hooks/stop-checks.sh` | Empêche de finir avec des tests rouges ou du travail non poussé |
| `scripts/agent-loop.sh` | Boucle headless non-stop, avec pause automatique jusqu'au reset de la fenêtre |
| `scripts/agent-prompt.md` | Consigne donnée à chaque session de la boucle |
| `scripts/setup-github.sh` | Labels, protection de `main`, issues de départ (`--seed`) |
| `docker/agent.Dockerfile` | Conteneur isolé où tourne la boucle |
| `.github/workflows/ci.yml` | CI : PC complet + builds PS2 et Dreamcast avec les vraies toolchains |
| `.github/workflows/claude.yml` | `@claude` dans les issues/PR + revue auto des PR `feat/ag-*` |
| `.github/ISSUE_TEMPLATE/agent-task.md` | Modèle d'issue pour donner une tâche à un agent |

## Installation

1. **Pack installé** à la racine du repo (fichiers ci-dessus, lignes ajoutées au `.gitignore`, scripts exécutables).
   Ce guide est rangé dans `docs/`.
2. **Compte GitHub dédié à l'agent** (recommandé) : créez un compte bot, invitez-le en *Write* sur le repo,
   et générez un token fine-grained limité à ce repo (Contents, Issues, Pull requests : read/write).
   Sinon la protection de `main` (1 approbation requise) vous empêchera d'approuver les PR faites avec votre propre compte.
3. **Côté GitHub** (un admin, une seule fois) : `./scripts/setup-github.sh --seed`
4. **Secret pour les workflows** : lancez `claude setup-token` et enregistrez le résultat dans le secret
   `CLAUDE_CODE_OAUTH_TOKEN` du repo (ou utilisez `ANTHROPIC_API_KEY` et adaptez `claude.yml`).
   Installez aussi l'app GitHub Claude sur le repo (ou faites tout via `/install-github-app`).
5. **Antigravity** : ajoutez une règle de workspace lui demandant de suivre `AGENTS.md`, avec le label `agent:gemini`
   et les branches `feat/ag-*`.
6. **Lancer la boucle** sur ta machine ou ton homelab :

```bash
docker build -f docker/agent.Dockerfile -t dreamcastagne-agent .
git clone https://github.com/grab-ia/retropartygame.git agent-work   # clone dédié à l'agent
# CLAUDE_CODE_OAUTH_TOKEN : abonnement (ou ANTHROPIC_API_KEY + AGENT_MAX_BUDGET_USD=5 avec une clé API)
# GH_TOKEN : token du compte bot
docker run -d --name claude-agent --restart unless-stopped \
  -e CLAUDE_CODE_OAUTH_TOKEN=... \
  -e GH_TOKEN=... \
  -e CLAUDE_USAGE_THRESHOLD=80 \
  -v "$PWD/agent-work:/work" \
  dreamcastagne-agent
docker logs -f claude-agent        # suivi ; détail des sessions dans agent-work/.agent-logs/
```

## Le garde-fou à 80 %

- Claude Code expose la conso du plan (fenêtres 5 h et 7 jours, en %) à la **status line**, pour les abonnés Pro/Max/Ultra.
  `statusline.sh` l'enregistre dans `~/.claude/usage-guard/state.json`.
- Le hook `usage-guard.sh` s'exécute avant **chaque** action de Claude. Au-delà du seuil, il refuse l'action
  et arrête la session (`continue: false`) avec un message indiquant l'heure du reset.
- En mode headless (`claude -p`), il n'y a pas de status line : la boucle lit les événements `rate_limit_event`
  du flux `stream-json`, met à jour le même fichier d'état, coupe la session si besoin, puis **attend le reset**
  avant de relancer. Ces événements ne sont pas émis à chaque réponse : en headless, la coupure à 80 % pile n'est
  pas garantie. Avec une clé API, utilisez en plus `AGENT_MAX_BUDGET_USD`, qui plafonne le coût de chaque session.
- Réglages : `CLAUDE_USAGE_THRESHOLD` (défaut 80) et `CLAUDE_USAGE_THRESHOLD_7D` (défaut 95).

## Premier test conseillé

1. Lancez `claude` en interactif dans le repo, acceptez la confiance du dossier et vérifiez la status line.
2. Testez le garde-fou avec `CLAUDE_USAGE_THRESHOLD=1 claude` et une demande qui utilise des outils :
   Claude doit être arrêté dès que la status line a reçu la conso (après la première réponse).
3. Lancez ensuite la boucle sur une seule issue simple, et relisez sa PR avant de la laisser tourner la nuit.
