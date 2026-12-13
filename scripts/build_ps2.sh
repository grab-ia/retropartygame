#!/usr/bin/env bash
set -euo pipefail

if [ -z "${PS2SDK:-}" ]; then
    echo "ERREUR: PS2SDK n'est pas defini. Configurez l'environnement ps2dev avant de lancer make ps2."
    exit 1
fi

cd "$(dirname "$0")/../src/platform/ps2"
make -f Makefile.ps2 "$@"
