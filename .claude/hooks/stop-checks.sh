#!/usr/bin/env bash
# Hook Stop : empêche Claude de terminer avec des tests rouges ou du travail non commité.
# Code de sortie 2 = Claude continue, avec le message stderr comme consigne.
set -u
input="$(cat)"
root="${CLAUDE_PROJECT_DIR:-$(pwd)}"
cd "$root" || exit 0

# shellcheck source=usage-lib.sh
. "$(dirname "$0")/usage-lib.sh"

# 1. Seuil de conso atteint : on laisse s'arrêter, sinon on gaspille ce qui reste.
usage_over_limit >/dev/null && exit 0

# 2. Anti-boucle : déjà relancé par un Stop hook, ou trop de relances dans cette session.
active="$(printf '%s' "$input" | jq -r '.stop_hook_active // false' 2>/dev/null)"
[ "$active" = "true" ] && exit 0
sid="$(printf '%s' "$input" | jq -r '.session_id // "unknown"' 2>/dev/null)"
counter="${TMPDIR:-/tmp}/claude-stop-checks-${sid}"
n="$(cat "$counter" 2>/dev/null || echo 0)"
if [ "$n" -ge 3 ]; then
  exit 0
fi

problems=""

# 3. Tests (seulement si du code a changé par rapport à main)
if ! git diff --quiet origin/main...HEAD -- src tests 2>/dev/null || ! git diff --quiet -- src tests; then
  if ! out="$(make test 2>&1)"; then
    problems+="- make test échoue :\n$(printf '%s' "$out" | tail -n 25)\n"
  fi
  if ! out="$(make check-consoles 2>&1)"; then
    problems+="- make check-consoles échoue :\n$(printf '%s' "$out" | tail -n 25)\n"
  fi
fi

# 4. Travail non commité
if [ -n "$(git status --porcelain --untracked-files=normal 2>/dev/null)" ]; then
  problems+="- Des fichiers ne sont pas commités. Commite-les (ou commit 'wip:') et pousse ta branche.\n"
fi

# 5. Commits locaux non poussés
branch="$(git rev-parse --abbrev-ref HEAD 2>/dev/null)"
if [ -n "$branch" ] && [ "$branch" != "main" ] && [ "$branch" != "HEAD" ]; then
  if ! git rev-parse --verify --quiet "origin/$branch" >/dev/null; then
    [ "$(git rev-list --count origin/main..HEAD 2>/dev/null || echo 0)" -gt 0 ] && \
      problems+="- La branche $branch n'est pas poussée : git push -u origin $branch\n"
  elif [ "$(git rev-list --count "origin/$branch..HEAD" 2>/dev/null || echo 0)" -gt 0 ]; then
    problems+="- Des commits de $branch ne sont pas poussés : git push\n"
  fi
fi

if [ -n "$problems" ]; then
  echo $((n + 1)) >"$counter"
  printf 'Avant de terminer, règle ces points (AGENTS.md §5 et §8) :\n%b' "$problems" >&2
  exit 2
fi
exit 0
