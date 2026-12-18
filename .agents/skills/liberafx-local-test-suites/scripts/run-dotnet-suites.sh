#!/usr/bin/env bash
# Run every .NET smoke suite except fixture writers and engine-bound switches.
# Usage (from the repository root): run-dotnet-suites.sh <results-dir> [--switch ...]
#   With switches after the results directory, only those run (Tools/Select-Tests.ps1 passes the
#   switches of the selected features); without them, every suite runs.
# Env: LIBERAFX_TEST_BIN, LIBERAFX_PREVIEW_NATIVE_LIBRARY (LIBERAFX_NATIVE_TEST_LIBRARY defaults to it),
#   LIBERAFX_DOTNET_JOBS (parallel suites, default 8; 1 = one at a time).
# Speed (#176): the slowest suites start first (dotnet-suite-times.txt next to this script; each run writes
# <results-dir>/times.txt in the same format, copy it over to refresh), and --shader-sdk runs from the built
# test binary alongside them instead of a `dotnet run` rebuild at the end.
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

# --vm-ir-* are measurement tools (#270) that write into a folder they are given; they are not tests.
# The live-game suites that take an isolated artifacts directory (suite_args passes one); the other live-game
# switches write fixtures for engine runs.
dir_switches="--live-game-asset-override --live-game-editor-ui"
all=$( (grep -o '"--[a-z0-9-]*"' Tests/Program.cs | tr -d '"' |
    grep -v "fixture\|save-sample\|godot\|unity\|unreal\|viewer-discovery\|real-rhi\|live-game\|write-authoring\|inspector-plugins-\|breakpoint\|engine-parity\|ui-review\|audit\|crash-report-extension\|regenerate\|past-assets-\|^--vm-ir-\|^--shader-sdk$\|^--all-documentation$";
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

# No suite needs the OS focus or mouse any more: the UI suites raise Avalonia input events in process (Tests/InProcessInput.cs).
# Only the audit that reads pixels back from its window keeps running alone, in case it is ever selected by name.
serial_switches="--editor-appearance-audit"
parallel=$(printf '%s\n' $switches | grep -vFx -f <(printf '%s\n' $serial_switches))
# Longest first, so the slow suites do not start last and leave the other jobs idle at the end. A suite missing
# from the times file counts as slow (new suites start early).
times_file=$(dirname "$0")/dotnet-suite-times.txt
parallel=$(for sw in $parallel; do
    t=$(awk -v s="$sw" '$2 == s { print $1; exit }' "$times_file" 2>/dev/null)
    echo "${t:-9999} $sw"
  done | sort -rn | cut -d' ' -f2)
serial=$(printf '%s\n' $switches | grep -Fx -f <(printf '%s\n' $serial_switches))

started=$SECONDS
# --extension-host loads a real extension package: the Add Comment sample, built once before the suites start.
if printf '%s\n' $switches | grep -qx -- --extension-host; then
  dotnet build Samples/Extensions.AddComment/Extensions.AddComment.csproj -c Release \
    -o "$(win "$out/samples/add-comment")" > "$out/extension-sample-build.log" 2>&1 ||
    echo "extension sample build failed: see $out/extension-sample-build.log" >&2
fi
# The shader SDK suite runs alongside the others: the built test binary finds the repository from the working
# directory (the repository root) and compiles the HLSL outputs on its own threads.
if [ "$shader" -gt 0 ]; then
  mkdir -p "$out/data/shader-sdk"
  ( s=$SECONDS; status=0
    LIBERAFX_DATA_ROOT="$out/data/shader-sdk" timeout 900 "$B" --shader-sdk < /dev/null > "$out/shader-sdk.log" 2>&1 || status=$?
    echo "$status --shader-sdk $((SECONDS - s))s" > "$out/shader-sdk.status" ) &
  shader_pid=$!
fi
if [ -n "$parallel" ]; then
  printf '%s\n' $parallel | xargs -P "$jobs" -I{} bash -c 'run_one "$@"' _ {} >> "$out/parallel.txt"
fi
for sw in $serial; do
  run_one "$sw" >> "$out/parallel.txt"
done
if [ "$shader" -gt 0 ]; then
  wait "$shader_pid"
  cat "$out/shader-sdk.status" >> "$out/parallel.txt" 2>/dev/null || echo "1 --shader-sdk" >> "$out/parallel.txt"
fi
# The documentation captures must not write the same screenshot name (docs/site/images is one folder). This
# replaces --all-documentation, which ran all seven captures a second time only to check that.
doc_dirs=$(ls -d "$out"/data/*-documentation/output 2>/dev/null)
if [ "$(printf '%s\n' $doc_dirs | grep -c .)" -gt 1 ]; then
  dupes=$(for d in $doc_dirs; do ls "$d" | grep -i '\.png$' | sort -u; done | sort | uniq -di)
  if [ -n "$dupes" ]; then
    echo "1 --documentation-names" >> "$out/parallel.txt"
    printf 'Screenshot names written by more than one documentation capture:\n%s\n' "$dupes" > "$out/documentation-names.log"
  else
    echo "0 --documentation-names" >> "$out/parallel.txt"
  fi
fi

# Failures from the parallel pass run again, one at a time.
touch "$out/parallel.txt"
while read -r status sw _; do
  if [ "$status" = "0" ]; then
    echo "0 $sw" >> "$out/summary.txt"
  elif [ "$sw" = "--shader-sdk" ] || [ "$sw" = "--documentation-names" ]; then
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

awk '$3 ~ /s$/ { t = $3; sub(/s$/, "", t); print t, $2 }' "$out/parallel.txt" | sort -rn > "$out/times.txt"
echo "suites: $(wc -l < "$out/summary.txt") in $((SECONDS - started))s with $jobs jobs"
echo "parallel-only:"
grep "parallel-only" "$out/summary.txt" || echo none
echo "failures:"
grep -v "^0 " "$out/summary.txt" || echo none
