#!/usr/bin/env bash
# Boucle autonome de Claude Code (mode headless), à lancer dans le conteneur isolé (docker/agent.Dockerfile).
#
# Variables :
#   CLAUDE_USAGE_THRESHOLD     seuil de la fenêtre 5 h en %  (défaut 80)
#   CLAUDE_USAGE_THRESHOLD_7D  seuil hebdomadaire en %       (défaut 95)
#   AGENT_MAX_TURNS            tours max par session         (défaut 150)
#   AGENT_MAX_BUDGET_USD       plafond $ par session, uniquement avec une clé API (vide = pas de plafond)
#   AGENT_IDLE_SLEEP           pause quand il n'y a rien à faire, en s (défaut 1800)
#   AGENT_PAUSE                pause entre deux sessions, en s (défaut 60)
#   AGENT_MODEL                modèle (vide = défaut de Claude Code)
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
# shellcheck source=../.claude/hooks/usage-lib.sh
. "$ROOT/.claude/hooks/usage-lib.sh"

MAX_TURNS="${AGENT_MAX_TURNS:-150}"
IDLE_SLEEP="${AGENT_IDLE_SLEEP:-1800}"
PAUSE="${AGENT_PAUSE:-60}"
LOG_DIR="$ROOT/.agent-logs"
mkdir -p "$LOG_DIR"

log() { printf '[%s] %s\n' "$(date '+%F %T')" "$*" | tee -a "$LOG_DIR/loop.log"; }

for bin in claude gh jq git; do
  command -v "$bin" >/dev/null || { log "ERREUR : $bin introuvable"; exit 1; }
done

# Attend la réinitialisation de la fenêtre si le seuil est dépassé.
wait_for_budget() {
  local hit reset now delay
  while hit="$(usage_over_limit)"; do
    reset="${hit##*$'\t'}"
    now="$(date +%s)"
    delay=$(( reset - now + 120 ))
    [ "$delay" -lt 60 ] && delay=60
    log "Pause : ${hit%%$'\t'*}. Reprise vers $(usage_fmt_time $((now + delay)))."
    sleep "$delay"
  done
}

# Y a-t-il quelque chose à faire ? (PR à corriger, revue, issue libre)
has_work() {
  local n
  n="$(gh pr list --author @me --state open --json number --jq 'length' 2>/dev/null || echo 1)"
  [ "$n" -gt 0 ] && return 0
  n="$(gh pr list --label needs-review:claude --state open --json number --jq 'length' 2>/dev/null || echo 1)"
  [ "$n" -gt 0 ] && return 0
  n="$(gh issue list --label agent:claude --state open --search 'no:assignee -label:blocked' --json number --jq 'length' 2>/dev/null || echo 1)"
  [ "$n" -gt 0 ]
}

# Surveille le flux stream-json : enregistre les rate_limit_event et coupe la session au-delà du seuil.
watch_stream() {
  local pid="$1" logfile="$2" line info pct status reset
  tail -n +1 -F --pid="$pid" "$logfile" 2>/dev/null | while IFS= read -r line; do
    case "$line" in *'"rate_limit_event"'*) ;; *) continue ;; esac
    info="$(printf '%s' "$line" | jq -c 'select(.type == "rate_limit_event") | .rate_limit_info' 2>/dev/null)" || continue
    [ -n "$info" ] || continue
    # utilization peut être une fraction (0–1) ou un pourcentage : on normalise en %.
    pct="$(printf '%s' "$info" | jq -r '(.utilization // empty) | if . <= 1 then . * 100 else . end' 2>/dev/null)"
    status="$(printf '%s' "$info" | jq -r '.status // ""')"
    reset="$(printf '%s' "$info" | jq -r '.resetsAt // 0')"
    # resetsAt peut arriver en millisecondes : on ramène en secondes.
    [ "${reset:-0}" -gt 100000000000 ] 2>/dev/null && reset=$(( reset / 1000 ))
    usage_merge "$(jq -nc --arg s "$status" --argjson r "${reset:-0}" --arg p "${pct:-}" \
      '{stream: ({status: $s, resets_at: $r, source: "stream"} + (if $p == "" then {} else {used_percentage: ($p|tonumber)} end))}')"
    log "rate_limit_event : status=$status utilisation=${pct:-?}% reset=$(usage_fmt_time "${reset:-0}")"
    if usage_over_limit >/dev/null; then
      log "Seuil dépassé pendant la session : arrêt de Claude (pid $pid)."
      kill -INT "$pid" 2>/dev/null || true
      sleep 20
      kill -TERM "$pid" 2>/dev/null || true
      break
    fi
  done
}

log "Démarrage de la boucle agent (seuil 5 h : ${USAGE_THRESHOLD} %, 7 j : ${USAGE_THRESHOLD_7D} %)."

while true; do
  wait_for_budget

  git fetch --all --prune --quiet || true
  if ! has_work; then
    log "Rien à faire. Nouvelle vérification dans ${IDLE_SLEEP} s."
    sleep "$IDLE_SLEEP"
    continue
  fi

  session_log="$LOG_DIR/session-$(date +%Y%m%d-%H%M%S).jsonl"
  args=(-p "$(cat "$ROOT/scripts/agent-prompt.md")"
        --output-format stream-json --verbose
        --max-turns "$MAX_TURNS"
        --permission-mode bypassPermissions)
  [ -n "${AGENT_MAX_BUDGET_USD:-}" ] && args+=(--max-budget-usd "$AGENT_MAX_BUDGET_USD")
  [ -n "${AGENT_MODEL:-}" ] && args+=(--model "$AGENT_MODEL")

  log "Nouvelle session → $session_log"
  claude "${args[@]}" >"$session_log" 2>&1 &
  pid=$!
  watch_stream "$pid" "$session_log" &
  watcher=$!

  set +e
  wait "$pid"; rc=$?
  set -e
  kill "$watcher" 2>/dev/null || true

  result="$(jq -r 'select(.type == "result") | "\(.subtype // "?") · \(.num_turns // "?") tours · $\(.total_cost_usd // "?")"' "$session_log" 2>/dev/null | tail -n 1)"
  log "Session terminée (code $rc) ${result:+— $result}"

  if grep -q 'RIEN_A_FAIRE' "$session_log" 2>/dev/null; then
    sleep "$IDLE_SLEEP"
  else
    sleep "$PAUSE"
  fi
done
