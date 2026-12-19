#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
./build.sh
adb -d install -r app/build/outputs/apk/debug/app-debug.apk
adb -d shell am start -S -W -n com.matiassantoro.lumosar/.ProviderActivity
