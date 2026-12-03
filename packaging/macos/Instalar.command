#!/bin/bash
# Browser Arena - instalador (macOS). Feche o Resolume antes de correr.
cd "$(dirname "$0")" || exit 1
DEST="$HOME/Documents/Resolume Arena/Extra Effects"
echo
echo " Browser Arena"
echo " -------------"
echo " Plugin: $DEST/BrowserArena.bundle"
echo
pkill -f "BrowserArenaEngine" 2>/dev/null
mkdir -p "$DEST" || exit 1
rm -rf "$DEST/BrowserArena.bundle"
cp -R "BrowserArena.bundle" "$DEST/" || { echo " ERRO ao copiar o plugin."; read -r -p " Enter para fechar"; exit 1; }
xattr -dr com.apple.quarantine "$DEST/BrowserArena.bundle" 2>/dev/null
echo " Instalado. Abra o Resolume Arena: o plugin aparece em Sources como \"Browser Arena\"."
echo " (Se nao aparecer, adicione a pasta acima em Preferences > Video > Extra Effects.)"
echo
read -r -p " Enter para fechar"
