#!/usr/bin/env bash
# Génère une image ISO PS2 bootable (SYSTEM.CNF + ELF) à partir de l'ELF PS2.
# Usage : scripts/build_ps2_iso.sh [elf_entree] [iso_sortie]
# Outils : xorriso, ou genisoimage/mkisofs en repli.
# Niveau de preuve de l'artefact : L1 (généré en CI) ; le boot exige un BIOS PS2 humain (L2/L3).
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
elf="${1:-$root/src/platform/ps2/dreamcastagne.elf}"
iso="${2:-$root/build/ps2/dreamcastagne-ps2.iso}"
boot_name="SLUS_000.00"   # serial fictif ; le BIOS lit BOOT2 dans SYSTEM.CNF
vmode="${PS2_VMODE:-NTSC}" # NTSC ou PAL

[ -s "$elf" ] || { echo "ERREUR: ELF PS2 introuvable ou vide: $elf (lancez make ps2)"; exit 1; }
case "$vmode" in NTSC|PAL) ;; *) echo "ERREUR: PS2_VMODE doit valoir NTSC ou PAL"; exit 1;; esac

# Contrôle d'architecture (e_machine 8 = MIPS), comme en CI.
m=$(od -An -t u2 -j 18 -N 2 "$elf" | tr -d ' ')
[ "$m" = "8" ] || { echo "ERREUR: ELF inattendu (e_machine=$m, attendu 8 = MIPS)"; exit 1; }

stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
cp "$elf" "$stage/$boot_name"
# SYSTEM.CNF : fins de ligne CRLF attendues par le BIOS.
printf 'BOOT2 = cdrom0:\\%s;1\r\nVER = 1.00\r\nVMODE = %s\r\n' "$boot_name" "$vmode" > "$stage/SYSTEM.CNF"

mkdir -p "$(dirname "$iso")"
rm -f "$iso"
if command -v xorriso >/dev/null 2>&1; then
    xorriso -as mkisofs -iso-level 1 -V DREAMCASTAGNE -o "$iso" "$stage"
elif command -v genisoimage >/dev/null 2>&1; then
    genisoimage -iso-level 1 -V DREAMCASTAGNE -o "$iso" "$stage"
elif command -v mkisofs >/dev/null 2>&1; then
    mkisofs -iso-level 1 -V DREAMCASTAGNE -o "$iso" "$stage"
else
    echo "ERREUR: installez xorriso (ou genisoimage/mkisofs)"; exit 1
fi
test -s "$iso"
ls -l "$iso"
