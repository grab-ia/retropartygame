#!/usr/bin/env bash
# Fonctions partagées par usage-guard.sh, statusline.sh et scripts/agent-loop.sh.
# L'état est commun à toutes les sessions du même compte, car les limites sont par compte.

USAGE_STATE="${CLAUDE_USAGE_STATE:-$HOME/.claude/usage-guard/state.json}"
USAGE_THRESHOLD="${CLAUDE_USAGE_THRESHOLD:-80}"        # fenêtre 5 h (la « session »)
USAGE_THRESHOLD_7D="${CLAUDE_USAGE_THRESHOLD_7D:-95}"  # fenêtre hebdomadaire

# Fusionne un objet JSON dans le fichier d'état (écriture atomique).
usage_merge() {
  local patch="$1" cur tmp
  mkdir -p "$(dirname "$USAGE_STATE")"
  cur="{}"
  [ -s "$USAGE_STATE" ] && cur="$(cat "$USAGE_STATE" 2>/dev/null || echo '{}')"
  tmp="$(mktemp "${USAGE_STATE}.XXXXXX")"
  if jq -n --argjson a "$cur" --argjson b "$patch" '($a * $b) + {updated_at: (now|floor)}' >"$tmp" 2>/dev/null; then
    mv "$tmp" "$USAGE_STATE"
  else
    rm -f "$tmp"
  fi
}

# Heure lisible depuis un epoch (GNU date ou date BSD/macOS).
usage_fmt_time() {
  date -d "@$1" '+%d/%m %H:%M' 2>/dev/null || date -r "$1" '+%d/%m %H:%M' 2>/dev/null || echo "$1"
}

# Si une fenêtre encore active dépasse son seuil, affiche "raison<TAB>epoch_de_reset"
# et renvoie 0 ; sinon renvoie 1. Une fenêtre dont resets_at est passé est ignorée.
usage_over_limit() {
  local out
  [ -s "$USAGE_STATE" ] || return 1
  out="$(jq -r --argjson t5 "$USAGE_THRESHOLD" --argjson t7 "$USAGE_THRESHOLD_7D" '
    (now|floor) as $now
    | [ {name: "fenêtre 5 h",     w: .five_hour, t: $t5},
        {name: "fenêtre 7 jours", w: .seven_day, t: $t7},
        {name: "flux headless",   w: .stream,    t: $t5} ]
    | map(select(.w != null and ((.w.resets_at // 0) > $now)
                 and (((.w.used_percentage // 0) >= .t) or ((.w.status // "") == "rejected"))))
    | sort_by(-.w.resets_at)
    | if length == 0 then empty
      else .[0] | "\(.name) à \(.w.used_percentage // "?") % (seuil \(.t) %)\t\(.w.resets_at)"
      end
  ' "$USAGE_STATE" 2>/dev/null)"
  [ -n "$out" ] || return 1
  printf '%s\n' "$out"
}
