#!/usr/bin/env bash
# Hook PreToolUse : arrête Claude Code quand la conso du plan dépasse le seuil.
# Seuils réglables : CLAUDE_USAGE_THRESHOLD (5 h, défaut 80), CLAUDE_USAGE_THRESHOLD_7D (défaut 95).
set -u
cat >/dev/null  # on ne lit pas l'entrée du hook, mais il faut la consommer

# shellcheck source=usage-lib.sh
. "$(dirname "$0")/usage-lib.sh"

command -v jq >/dev/null 2>&1 || exit 0   # sans jq, on ne bloque rien

hit="$(usage_over_limit)" || exit 0
reason="${hit%%$'\t'*}"
reset="${hit##*$'\t'}"
msg="Seuil de consommation atteint : ${reason}. Reprise possible après le $(usage_fmt_time "$reset"). Laisse la branche commitée et poussée."

jq -n --arg r "$msg" '{
  continue: false,
  stopReason: $r,
  hookSpecificOutput: {
    hookEventName: "PreToolUse",
    permissionDecision: "deny",
    permissionDecisionReason: $r
  }
}'
exit 0
