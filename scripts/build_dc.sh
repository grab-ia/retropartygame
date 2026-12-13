#!/usr/bin/env bash
set -euo pipefail

if [ -z "${KOS_BASE:-}" ]; then
    echo "ERREUR: KOS_BASE n'est pas defini. Sourcez \$KOS_BASE/environ.sh avant de lancer make dc."
    exit 1
fi

cd "$(dirname "$0")/../src/platform/dreamcast"
make -f Makefile.dc "$@"
