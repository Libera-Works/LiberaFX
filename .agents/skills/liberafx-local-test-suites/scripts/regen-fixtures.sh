#!/usr/bin/env bash
# Regenerate every compiler fixture the engine suites and the native ctest consume into one folder.
# Usage: regen-fixtures.sh <out-dir>
# Env: LIBERAFX_TEST_BIN (folder with CommentImageSmokeTests.exe), LIBERAFX_DATA_ROOT, LIBERAFX_PREVIEW_NATIVE_LIBRARY.
# <out-dir> is also the native ctest's LIBERAFX_RUNTIME_FIXTURE_ROOT: batch, fallback, int32, debugger and render-graph
# are written the way .github/workflows/build.yml writes them. Each step's full output is kept in <out-dir>/_logs.
# Exits 1 and names every failed step when any generator or tool (the converter build included) fails.
set -u
S=${1:?output directory}
B=${LIBERAFX_TEST_BIN:?set LIBERAFX_TEST_BIN}/CommentImageSmokeTests.exe
: "${LIBERAFX_DATA_ROOT:?set an isolated LIBERAFX_DATA_ROOT}"
if [ ! -f "$B" ]; then echo "regen-fixtures: $B does not exist; build Tests/CommentImageSmokeTests.csproj first." >&2; exit 2; fi
rm -rf -- "${S:?}"
mkdir -p "$S/_logs"
FAILED=()
STEP=0
# check <label> <command...>: runs one step, keeps its output in _logs, prints its last lines, records a failure.
check() {
  local label=$1; shift
  STEP=$((STEP + 1))
  local log
  log="$S/_logs/$(printf '%02d' "$STEP")-$(printf '%s' "$label" | tr -c 'A-Za-z0-9._-' '_' | cut -c1-60).log"
  echo "== $label"
  "$@" > "$log" 2>&1
  local status=$?
  grep -v "^\s*at System\.\|^\s*at Avalonia" "$log" | tail -n 2
  if [ "$status" -ne 0 ]; then
    echo "!! FAILED (exit $status): $label (log: $log)" >&2
    FAILED+=("$label (exit $status)")
  fi
}
run() { check "$*" timeout 900 "$B" "$@"; }
run --particle-sprite "$S/particle-sprite"
run --real-rhi-fixtures "$S/rhi"
run --cpu-particle-fixture "$S/cpu"
run --particle-goal-fixtures "$S/goal"
run --spawn-timing-fixtures "$S/spawn-timing"
run --finish-fixtures "$S/finish"
run --fixed-step-fixtures "$S/fixed-step"
run --morph-color-fixtures "$S/morph"
run --constraint-fixtures "$S/constraint"
run --procedural-fixtures "$S/procedural"
run --topology-fixtures "$S/topo"
run --scene-depth-fixtures "$S/sd"
run --world-field-fixtures "$S/wf"
run --emitter-delta-fixtures "$S/emitter-delta"
run --gpu-modules-fixtures "$S/gpu-modules"
run --visual-check-fixtures "$S/visual-check"
run --moving-home-fixtures "$S/moving-home"
run --shared-chandelier-fixtures "$S/shared-chandelier"
run --engine-content-fixtures "$S/engine-content"
run --two-point-transform "$S/two-point"
# #151 Libera.GPU.CpuSprites.Parity reads the 1k fountain (also the LiberaComparison.* benchmark fixtures).
run --engine-comparison-fixtures "$S/comparison"
run --solar-system "$S/solar"
run --post-process-fixtures "$S/pp"
run --render-target-fixtures "$S/rt"
run --draw-order-fixtures "$S/draw-order"
run --effect-node-fixtures "$S/effect-node"
run --bounds-fixtures "$S/bounds"
run --units-fixtures "$S/units"
run --fluid-2d-fixtures "$S/f2d"
run --model-draw "$S/model-draw"
run --gpu-model-fixture "$S/gpu-model.lfxp"
run --gpu-particle-sort-fixture "$S/gpu-particle-sort.json"
run --gpu-procedural-model-fixture "$S/gpu-procedural-model.lfxp"
run --driven-model-material-fixture "$S/driven-gpu-model.lfxp"
run --metaball-fixture "$S/metaball"
run --gpu-constraint-fixtures "$S/gpu-constraint"
run --direct-draw-fixture "$S/direct-model.lfxp" model
run --direct-draw-fixture "$S/direct-ribbon.lfxp" ribbon
run --direct-draw-fixture "$S/direct-sprite.lfxp" sprite
LIBERAFX_AUTHORING_SAMPLE_FIXTURES="$S/samples" run --particle-samples
LIBERAFX_PARTICLE_MATERIAL_FIXTURES="$S/pm" run --cpu-particles
run --preview-debug "$S/preview"
run --authored-quality "$S/quality"
run --live-game-fixtures "$S/live"
run --authored-lifecycle "$S/lifecycle"
run --spawnable-hierarchy-fixtures "$S/hier"
LIBERAFX_INSTANCE_GAMEIO_FIXTURES="$S/gameio" run --game-io
run --spawnable-package-binary "$S/spawnable/spawnable.lfxp"
run --spawnable-adapter-fixtures "$S/adapter"
run --spawnable-hierarchy-extra-fixtures "$S/hier-extra"
run --point-set-fixtures "$S/point-set"
run --asset-pick "$S/asset-pick"
run --unity-gpu-fixtures "$S/unity-gpu"
run --model-material-animation "$S/model-material"
run --billboard-groups "$S/billboard"
run --signal-timeline "$S/timeline"
run --fireworks-fixtures "$S/fireworks"
# #280: the Unreal skeletal check reads UnrealAnimatedSkeletalSpaces.lfxp, bound to a bone of the engine's tutorial
# mannequin (run-ue-tests.ps1 passes that mesh and clip), so it always runs.
LIBERAFX_SKELETAL_FIXTURES="$S/skeletal" \
LIBERAFX_UNREAL_TEST_BONE_PATH="${LIBERAFX_UNREAL_TEST_BONE_PATH:-Root/pelvis/thigh_r/calf_r/foot_r}" \
  run --source-batch-contracts
# Native ctest fixtures (Runtime/CMakeLists.txt), as build.yml writes them.
run --particle-benchmark-fixtures "$S/batch"
run --cpu-particle-fixture "$S/fallback"
LIBERAFX_INT32_FIXTURE_DIR="$S/int32" run --int32
run --debugger-fixtures "$S/debugger"
run --render-graph "$S/render-graph"
run --runtime-enum-branches "$S/enum-branch"
run --fluid-3d-fixtures "$S/f3d"
# Fixtures made by other tools (Godot smokes, Unity GPU checks).
# A Windows path in Git Bash (pwd -W): pwsh and dotnet get it as is, also with MSYS_NO_PATHCONV=1.
REPO=$(cd "$(dirname "$0")/../../../.." && { pwd -W 2>/dev/null || pwd; })
mkdir -p "$S/ribbon" "$S/clock"
check "ribbon fixture" pwsh -NoProfile -File "$REPO/Runtime/Integrations/Godot/Tests/CreateRibbonSmokeFixture.ps1" -BasePackage "$S/spawnable/spawnable.adapter.lfxp" -OutputPackage "$S/ribbon/ribbon.lfxp"
check "camera-failure-plane fixture" pwsh -NoProfile -File "$REPO/Runtime/Integrations/Godot/Tests/CreateRibbonSmokeFixture.ps1" -BasePackage "$S/spawnable/spawnable.adapter.lfxp" -OutputPackage "$S/ribbon/camera-failure-plane.lfxp" -CameraFacing -IncludeModel
check "converter: clock" dotnet run --project "$REPO/Tools/Converter" -- convert "$REPO/Runtime/Integrations/Godot/Tests/clock.lfxproj" "$S/clock/clock.lfxp"
check "gpu-core export" dotnet run --project "$REPO/Converter/Gpu.Tests" -- --export "$S/gpu-core"
check "gpu-fluid export" dotnet run --project "$REPO/Converter/Gpu.Tests" -- --export-fluid "$S/gpu-fluid"
if [ "${#FAILED[@]}" -ne 0 ]; then
  echo "regen-fixtures: ${#FAILED[@]} step(s) failed; the fixtures in $S are incomplete:" >&2
  printf '  - %s\n' "${FAILED[@]}" >&2
  exit 1
fi
echo "Fixtures written to $S"
