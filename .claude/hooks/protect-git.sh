#!/usr/bin/env bash
# Hook PreToolUse (Bash) : filet de sécurité sur les commandes git/gh dangereuses.
# Il complète les règles "deny" de settings.json et s'applique aussi en mode bypassPermissions.
# La vraie protection reste la protection de branche côté GitHub.
set -u
input="$(cat)"
cmd="$(printf '%s' "$input" | jq -r '.tool_input.command // empty' 2>/dev/null)"
[ -n "$cmd" ] || exit 0

deny() {
  jq -n --arg r "$1" '{hookSpecificOutput: {hookEventName: "PreToolUse", permissionDecision: "deny", permissionDecisionReason: $r}}'
  exit 0
}

# Normalise les espaces pour simplifier les motifs
c="$(printf '%s' "$cmd" | tr -s '[:space:]' ' ')"

case "$c" in
  *"git push"*" --force"*|*"git push"*" -f "*|*"git push"*" -f"|*"--force-with-lease"*)
    deny "Push forcé interdit (AGENTS.md §2)." ;;
  *"git push"*" main"*|*"git push"*":main"*|*"git push"*" master"*)
    deny "Push direct sur main interdit : passe par une PR (AGENTS.md §2)." ;;
  *"gh pr merge"*)
    deny "Le merge des PR est réservé à l'humain (AGENTS.md §2)." ;;
  *"git branch -D"*|*"git push"*" --delete"*|*"git push"*" :"*)
    deny "Suppression de branche interdite pour l'agent." ;;
  *"git reset --hard origin"*|*"git clean -fdx"*)
    deny "Commande destructrice : commite d'abord ton travail ou demande à l'humain." ;;
esac

# Push sans refspec alors que la branche courante est main
case "$c" in
  *"git push"*)
    branch="$(git -C "${CLAUDE_PROJECT_DIR:-.}" rev-parse --abbrev-ref HEAD 2>/dev/null)"
    if [ "$branch" = "main" ] || [ "$branch" = "master" ]; then
      deny "Tu es sur $branch : crée une branche feat/opus-<n>-<slug> avant de pousser."
    fi ;;
esac
exit 0
