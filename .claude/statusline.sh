#!/usr/bin/env bash
# Status line : affiche la conso et l'enregistre pour le hook usage-guard.sh.
# Claude Code ne fournit `rate_limits` qu'aux abonnés Pro/Max/Ultra, après la première réponse.
input="$(cat)"
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=hooks/usage-lib.sh
. "$here/hooks/usage-lib.sh"

rl="$(printf '%s' "$input" | jq -c '.rate_limits // empty | {five_hour, seven_day} | with_entries(select(.value != null))' 2>/dev/null)"
if [ -n "$rl" ] && [ "$rl" != "{}" ]; then
  usage_merge "$(printf '%s' "$rl" | jq -c '. + {source: "statusline"}')"
fi

printf '%s' "$input" | jq -r --argjson t "$USAGE_THRESHOLD" '
  def pct(x): if x == null then "–" else "\(x | floor)%" end;
  (.rate_limits.five_hour.used_percentage) as $h
  | (if $h != null and $h >= $t then "⛔ " elif $h != null and $h >= ($t - 10) then "⚠️ " else "" end)
    + "[\(.model.display_name // "?")] 5h: \(pct($h)) · 7j: \(pct(.rate_limits.seven_day.used_percentage))"
    + " · ctx: \(pct(.context_window.used_percentage))"
' 2>/dev/null || echo "[statusline] jq manquant"
