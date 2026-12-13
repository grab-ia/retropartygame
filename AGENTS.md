# AGENTS.md — Règles communes aux agents IA (Claude Code & Gemini/Antigravity)

Ce fichier est la source unique des règles de travail. `CLAUDE.md` l'importe ;
configurez Antigravity pour qu'il le lise aussi (règles du workspace).

## 1. Avant de commencer une session
1. `git fetch --all --prune && git checkout main && git pull --ff-only`
2. Lire `ARCHITECTURE.md` (contrats techniques) et `COLLAB_STATUS.md` (état, propriété des modules).
3. Lister le travail en attente, **dans cet ordre de priorité** :
   1. Vos propres PR ouvertes avec CI rouge ou commentaires non traités → les corriger d'abord.
   2. Les PR de l'autre agent qui attendent votre revue (label `needs-review:<vous>`).
   3. Une nouvelle issue avec votre label (`agent:claude` ou `agent:gemini`), sans assignee, sans label `blocked`. Prendre la plus ancienne.

## 2. Une issue = une branche = une PR
- S'assigner l'issue **avant** de coder (`gh issue edit <n> --add-assignee @me`) : c'est le verrou.
- Branches : `feat/opus-<n>-<slug>` pour Claude, `feat/ag-<n>-<slug>` pour Antigravity/Gemini.
- PR petites (idéalement < 400 lignes modifiées), description avec `Closes #<n>`, le niveau de preuve atteint (§4) et ce qui reste à faire.
- Mettre le label `needs-review:<autre agent>` sur la PR.
- **Interdit** : pousser sur `main`, `--force` sur une branche qui n'est pas la vôtre, merger une PR (c'est l'humain qui merge), supprimer des branches de l'autre agent.

## 3. Contrats gelés
- Les headers `src/core/*.h` sont des contrats. Pour en changer une signature :
  ouvrir d'abord une issue `contract-change` décrivant le besoin, et attendre la validation humaine.
- Ne pas modifier un module dont l'autre agent est propriétaire dans `COLLAB_STATUS.md` sans issue dédiée.

## 4. Niveaux de preuve (à utiliser partout, jamais « validé » tout court)
| Niveau | Signification | Qui peut l'affirmer |
|---|---|---|
| L0 | Compile contre les mocks (`make check-consoles`) | Agent |
| L1 | Compile avec la vraie toolchain (job CI `dreamcast` / `ps2` vert) | Agent, preuve = lien CI |
| L2 | Boote et s'affiche en émulateur (Flycast / PCSX2), capture jointe | Agent, preuve = capture |
| L3 | Testé sur vraie console | **Humain uniquement** |

Un mock SDK n'est pas une preuve : si vous ajoutez un symbole dans `tests/mock_sdk/`,
copiez sa signature **et ses valeurs** depuis le vrai SDK et citez la source (fichier + version) en commentaire.

## 5. Définition de « terminé » pour une PR
- `make pc`, `make test`, `make check-consoles` passent en local (0 warning, `-Werror`).
- `make smoke` passe si le rendu ou un mini-jeu est touché.
- La CI GitHub est verte (`gh pr checks <n> --watch`).
- `COLLAB_STATUS.md` mis à jour : statut du module avec son niveau de preuve, et une ligne dans le journal (§6) :
  `- [AAAA-MM-JJ] <agent> #<PR> : <résumé en une ligne> (niveau Lx)`

## 6. Revue croisée
- Relire le diff complet, pas seulement la description.
- Vérifier en priorité : respect des contrats `src/core/*.h`, zéro `malloc` en jeu, C99 strict,
  pièges matériels (cache/DMA PS2, VRAM, formats PVR), honnêteté du niveau de preuve annoncé.
- Commenter avec `gh pr review <n> --comment` (ou `--request-changes`). Ne jamais approuver ni merger à la place de l'humain.

## 7. Blocages
- Si une tâche est bloquée (info manquante, dépendance, décision humaine) : commenter l'issue avec le blocage précis,
  ajouter le label `blocked`, se désassigner, passer à la suite.
- Ne jamais boucler plus de 3 tentatives sur le même échec : documenter et passer la main.

## 8. Fin de session
- Rien de non commité : soit un commit propre, soit un commit `wip:` poussé sur votre branche avec une note dans la PR.
- Une session = une tâche. Terminer après la PR (ou la revue) plutôt que d'enchaîner.
