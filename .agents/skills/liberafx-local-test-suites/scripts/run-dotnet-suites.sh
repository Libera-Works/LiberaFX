#!/usr/bin/env bash
# Run every .NET smoke suite except fixture writers and engine-bound switches.
# Usage (from the repository root): run-dotnet-suites.sh <results-dir> [--switch ...]
#   With switches after the results directory, only those run (Tools/Select-Tests.ps1 passes the
#   switches of the selected features); without them, every suite runs.
# Env: LIBERAFX_TEST_BIN, LIBERAFX_PREVIEW_NATIVE_LIBRARY (LIBERAFX_NATIVE_TEST_LIBRARY defaults to it),
#   LIBERAFX_DOTNET_JOBS (parallel suites, default 8; 1 = one at a time).
# Each suite gets its own data root under <results-dir>/data: suites that create projects collide
# in a shared one ("Project names must be unique"). Suites run in parallel (the real-window ones afterwards,
# one at a time); a suite that fails there is
# run again alone at the end. It is reported as "parallel-only" when it passes alone, so a clash between
# suites is visible instead of being counted as a pass.
set -u
out=${1:?results directory}
shift
B=${LIBERAFX_TEST_BIN:?set LIBERAFX_TEST_BIN}/CommentImageSmokeTests.exe
: "${LIBERAFX_PREVIEW_NATIVE_LIBRARY:?set LIBERAFX_PREVIEW_NATIVE_LIBRARY to a fresh liberafx_native.dll}"
export LIBERAFX_NATIVE_TEST_LIBRARY=${LIBERAFX_NATIVE_TEST_LIBRARY:-$LIBERAFX_PREVIEW_NATIVE_LIBRARY}
jobs=${LIBERAFX_DOTNET_JOBS:-8}
mkdir -p "$out"
rm -rf -- "${out:?}/data" "${out:?}/samples"
rm -f -- "${out:?}"/*.log "${out:?}/summary.txt" "${out:?}/parallel.txt"

# The live-game suites that take an isolated artifacts directory (suite_args passes one); the other live-game
# switches write fixtures for engine runs.
dir_switches="--live-game-asset-override --live-game-editor-ui"
all=$( (grep -o '"--[a-z0-9-]*"' Tests/Program.cs | tr -d '"' |
    grep -v "fixture\|save-sample\|godot\|unity\|unreal\|viewer-discovery\|real-rhi\|live-game\|write-authoring\|inspector-plugins-\|breakpoint\|engine-parity\|ui-review\|audit\|crash-report-extension\|regenerate\|past-assets-\|^--shader-sdk$";
    printf '%s\n' $dir_switches) | sort -u)
if [ $# -gt 0 ]; then
  selected=$(printf '%s\n' "$@" | sort -u)
  shader=$(printf '%s\n' "$selected" | grep -c '^--shader-sdk$')
  switches=$(printf '%s\n' "$selected" | grep -v '^--shader-sdk$' | grep -Fx -f <(printf '%s\n' $all))
else
  shader=1
  switches=$all
fi

win() { cygpath -w "$1" 2>/dev/null || echo "$1"; }

# Switches that take arguments get them here: without them the test program refuses to start (it used to fall back
# to its no-argument editor checks and report a pass for a suite that never ran). Outputs go to a new folder in
# the suite's own data root, so parallel suites never share a file.
suite_args() {
  local sw=$1 dir=$2
  case $sw in
    --all-documentation|--*-documentation|--authored-lifecycle|--authored-quality|--emission-graphs|\
    --fireworks-lifecycle|--model-draw|--model-material-animation|--standard-modules-ui|\
    --live-game-asset-override|--live-game-editor-ui)
      printf '%s\n' "$(win "$dir")\\output" ;;
    --spawnable-package-binary) printf '%s\n' "$(win "$dir")\\output\\spawnable.lfxp" ;;
    --extension-host) printf '%s\n' "$(win "$out/samples/add-comment")" ;;
  esac
}

run_one() {
  local sw=$1 name=${1#--} started=$SECONDS status=0
  local dir="$out/data/$name"
  mkdir -p "$dir"
  if [ "$sw" = "--language-startup" ]; then
    # One process per startup fixture: each reads the language file the process found at start.
    : > "$out/$name.log"
    for mode in ja invalid unsupported save-failure; do
      echo "== $sw $mode" >> "$out/$name.log"
      LIBERAFX_DATA_ROOT="$dir" timeout 600 "$B" "$sw" "$mode" < /dev/null >> "$out/$name.log" 2>&1 || status=$?
    done
  else
    local args=("$sw")
    mapfile -t -O 1 args < <(suite_args "$sw" "$dir")
    LIBERAFX_DATA_ROOT="$dir" timeout 600 "$B" "${args[@]}" < /dev/null > "$out/$name.log" 2>&1 || status=$?
  fi
  echo "$status $sw $((SECONDS - started))s"
}
export -f run_one suite_args win
export out B

# Suites that drive a real window with OS keyboard messages need the focus: they run one at a time after
# the parallel pass (a focus change from another suite's window loses their key presses).
serial_switches="--editor-appearance-audit --group-exposed-schema --inline-groups-ui --matrix-ui-review --sequence --spawnable-group --standard-modules-ui"
parallel=$(printf '%s\n' $switches | grep -vFx -f <(printf '%s\n' $serial_switches))
serial=$(printf '%s\n' $switches | grep -Fx -f <(printf '%s\n' $serial_switches))

started=$SECONDS
# --extension-host loads a real extension package: the Add Comment sample, built once before the suites start.
if printf '%s\n' $switches | grep -qx -- --extension-host; then
  dotnet build Samples/Extensions.AddComment/Extensions.AddComment.csproj -c Release \
    -o "$(win "$out/samples/add-comment")" > "$out/extension-sample-build.log" 2>&1 ||
    echo "extension sample build failed: see $out/extension-sample-build.log" >&2
fi
if [ -n "$parallel" ]; then
  printf '%s\n' $parallel | xargs -P "$jobs" -I{} bash -c 'run_one "$@"' _ {} >> "$out/parallel.txt"
fi
for sw in $serial; do
  run_one "$sw" >> "$out/parallel.txt"
done
# The shader SDK suite locates LiberaFx.slnx above its output, so it runs from the repository build.
if [ "$shader" -gt 0 ]; then
  mkdir -p "$out/data/shader-sdk"
  LIBERAFX_DATA_ROOT="$out/data/shader-sdk" timeout 900 dotnet run --project Tests/CommentImageSmokeTests.csproj -c Release -- --shader-sdk > "$out/shader-sdk.log" 2>&1
  echo "$? --shader-sdk" >> "$out/parallel.txt"
fi

# Failures from the parallel pass run again, one at a time.
touch "$out/parallel.txt"
while read -r status sw _; do
  if [ "$status" = "0" ]; then
    echo "0 $sw" >> "$out/summary.txt"
  elif [ "$sw" = "--shader-sdk" ]; then
    echo "$status $sw" >> "$out/summary.txt"
  else
    mv "$out/${sw#--}.log" "$out/${sw#--}.parallel.log"
    rm -rf -- "${out:?}/data/${sw#--}"
    read -r again _ _ < <(run_one "$sw")
    if [ "$again" = "0" ]; then
      echo "0 $sw parallel-only (failed in parallel, passed alone; see ${sw#--}.parallel.log)" >> "$out/summary.txt"
    else
      echo "$again $sw" >> "$out/summary.txt"
    fi
  fi
done < "$out/parallel.txt"

echo "suites: $(wc -l < "$out/summary.txt") in $((SECONDS - started))s with $jobs jobs"
echo "parallel-only:"
grep "parallel-only" "$out/summary.txt" || echo none
echo "failures:"
grep -v "^0 " "$out/summary.txt" || echo none
