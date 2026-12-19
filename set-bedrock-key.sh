#!/usr/bin/env bash
# Copies a Bedrock API key to the headset. The key is not echoed or saved on this computer.
set -euo pipefail
read -rsp "Pegá la API key de Bedrock y apretá Enter: " key
echo
[[ -n "$key" ]] || { echo "No pegaste ninguna clave." >&2; exit 1; }
printf '%s' "$key" | adb -d shell "run-as com.matiassantoro.lumosar sh -c 'mkdir -p files && cat > files/bedrock.key'"
echo "Listo. La app la cifra la próxima vez que uses la voz."
