# CLAUDE.md — DreamCastagne

@AGENTS.md
@ARCHITECTURE.md

## Spécifique à Claude Code
- Tu es l'agent **Claude** : label `agent:claude`, branches `feat/opus-<n>-<slug>`, tu relis les PR marquées `needs-review:claude`.
- Lis `COLLAB_STATUS.md` au début de chaque session (il change souvent, il n'est donc pas importé ici).
- Utilise `gh` pour les issues, PR, revues et l'état de la CI (`gh pr checks`).
- Les jobs CI `dreamcast` et `ps2` compilent avec les **vraies** toolchains : c'est la seule preuve de niveau L1.
  Tu n'as pas ces toolchains en local ; pousse ta branche et lis les logs avec `gh run view --log-failed`.
- Un hook coupe la session quand la conso du plan dépasse le seuil (80 % par défaut). Si ça arrive au milieu
  d'une tâche, la session suivante reprendra : laisse toujours la branche dans un état commité et poussé.
- Un hook de fin relance `make test` et `make check-consoles` : ne termine pas avec des tests rouges.

## Pièges connus de ce projet
- PS2 : `FlushCache(0)` obligatoire avant tout envoi DMA d'un paquet en RAM cachée ; PCSX2 masque ce bug.
- PS2 : le multitap demande `mtapInit` + `mtapPortOpen`, charger `MTAPMAN` ne suffit pas.
- PS2 : `audsrv` nécessite de charger `libsd` + `audsrv.irx` (embarqués dans l'ELF).
- Dreamcast : les dimensions de texture PVR doivent être des puissances de 2 (8 à 1024).
