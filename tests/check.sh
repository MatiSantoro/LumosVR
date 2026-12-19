#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ -z "${JAVA_HOME:-}" && -d /opt/homebrew/opt/openjdk@21 ]]; then
    export JAVA_HOME=/opt/homebrew/opt/openjdk@21
fi
if [[ -n "${JAVA_HOME:-}" ]]; then export PATH="$JAVA_HOME/bin:$PATH"; fi
mkdir -p build/check
c++ -std=c++17 tests/gestures.cpp -o build/check/gestures
build/check/gestures
src=app/src/main/java/com/matiassantoro/lumosar
javac --release 17 -d build/check tests/stubs/android/util/Log.java "$src"/{LightProvider,DemoLights,Home,HueColor,ColorSample,SceneComposer,WizRules}.java tests/LightsTest.java
java -ea -cp build/check com.matiassantoro.lumosar.LightsTest
