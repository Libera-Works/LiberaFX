#!/usr/bin/env bash
# Run every .NET smoke suite except fixture writers and engine-bound switches.
# Usage (from the repository root): run-dotnet-suites.sh <results-dir>
# Env: LIBERAFX_TEST_BIN, LIBERAFX_PREVIEW_NATIVE_LIBRARY (LIBERAFX_NATIVE_TEST_LIBRARY defaults to it).
# Each suite gets its own data root under <results-dir>/data: suites that create projects collide
# in a shared one ("Project names must be unique").
set -u
out=${1:?results directory}
B=${LIBERAFX_TEST_BIN:?set LIBERAFX_TEST_BIN}/CommentImageSmokeTests.exe
: "${LIBERAFX_PREVIEW_NATIVE_LIBRARY:?set LIBERAFX_PREVIEW_NATIVE_LIBRARY to a fresh liberafx_native.dll}"
export LIBERAFX_NATIVE_TEST_LIBRARY=${LIBERAFX_NATIVE_TEST_LIBRARY:-$LIBERAFX_PREVIEW_NATIVE_LIBRARY}
mkdir -p "$out"
rm -rf -- "${out:?}/data"
rm -f -- "${out:?}"/*.log "${out:?}/summary.txt"
for sw in $(grep -o '"--[a-z0-9-]*"' Tests/Program.cs | tr -d '"' | sort -u |
    grep -v "fixture\|save-sample\|godot\|unity\|unreal\|viewer-discovery\|real-rhi\|live-game\|write-authoring\|inspector-plugins-\|breakpoint\|engine-parity\|review\|audit\|crash-report-extension\|regenerate\|^--shader-sdk$"); do
  mkdir -p "$out/data/${sw#--}"
  LIBERAFX_DATA_ROOT="$out/data/${sw#--}" timeout 600 "$B" "$sw" > "$out/${sw#--}.log" 2>&1
  echo "$? $sw" >> "$out/summary.txt"
done
# The shader SDK suite locates LiberaFx.slnx above its output, so it runs from the repository build.
mkdir -p "$out/data/shader-sdk"
LIBERAFX_DATA_ROOT="$out/data/shader-sdk" timeout 900 dotnet run --project Tests/CommentImageSmokeTests.csproj -c Release -- --shader-sdk > "$out/shader-sdk.log" 2>&1
echo "$? --shader-sdk" >> "$out/summary.txt"
echo "failures:"
grep -v "^0 " "$out/summary.txt" || echo none
