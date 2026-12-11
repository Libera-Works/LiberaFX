#!/usr/bin/env bash
# Regenerate every compiler fixture the engine suites consume into one folder.
# Usage: regen-fixtures.sh <out-dir>
# Env: LIBERAFX_TEST_BIN (folder with CommentImageSmokeTests.exe), LIBERAFX_DATA_ROOT, LIBERAFX_PREVIEW_NATIVE_LIBRARY.
set -u
S=${1:?output directory}
B=${LIBERAFX_TEST_BIN:?set LIBERAFX_TEST_BIN}/CommentImageSmokeTests.exe
: "${LIBERAFX_DATA_ROOT:?set an isolated LIBERAFX_DATA_ROOT}"
rm -rf -- "${S:?}"
mkdir -p "$S"
run() { echo "== $*"; timeout 900 "$B" "$@" 2>&1 | grep -v "^\s*at System\.\|^\s*at Avalonia" | tail -n 2; }
run --particle-sprite "$S/particle-sprite"
run --real-rhi-fixtures "$S/rhi"
run --cpu-particle-fixture "$S/cpu"
run --particle-goal-fixtures "$S/goal"
run --morph-color-fixtures "$S/morph"
run --constraint-fixtures "$S/constraint"
run --procedural-fixtures "$S/procedural"
run --topology-fixtures "$S/topo"
run --scene-depth-fixtures "$S/sd"
run --world-field-fixtures "$S/wf"
run --post-process-fixtures "$S/pp"
run --render-target-fixtures "$S/rt"
run --draw-order-fixtures "$S/draw-order"
run --bounds-fixtures "$S/bounds"
run --fluid-2d-fixtures "$S/f2d"
run --model-draw "$S/model-draw"
run --gpu-model-fixture "$S/gpu-model.lfxp"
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
run --unity-gpu-fixtures "$S/unity-gpu"
run --model-material-animation "$S/model-material"
run --billboard-groups "$S/billboard"
run --signal-timeline "$S/timeline"
run --fireworks-fixtures "$S/fireworks"
LIBERAFX_SKELETAL_FIXTURES="$S/skeletal" run --source-batch-contracts
# Fixtures made by other tools (Godot smokes, Unity GPU checks).
REPO=$(cd "$(dirname "$0")/../../../.." && pwd)
mkdir -p "$S/ribbon" "$S/clock"
pwsh -NoProfile -File "$REPO/Runtime/Integrations/Godot/Tests/CreateRibbonSmokeFixture.ps1" -BasePackage "$S/spawnable/spawnable.adapter.lfxp" -OutputPackage "$S/ribbon/ribbon.lfxp" 2>&1 | tail -n 2
pwsh -NoProfile -File "$REPO/Runtime/Integrations/Godot/Tests/CreateRibbonSmokeFixture.ps1" -BasePackage "$S/spawnable/spawnable.adapter.lfxp" -OutputPackage "$S/ribbon/camera-failure-plane.lfxp" -CameraFacing -IncludeModel 2>&1 | tail -n 2
dotnet run --project "$REPO/Tools/Converter" -- convert "$REPO/Runtime/Integrations/Godot/Tests/clock.lfxproj" "$S/clock/clock.lfxp" 2>&1 | tail -n 2
dotnet run --project "$REPO/Gpu/LiberaGpu.Core.Tests" -- --export "$S/gpu-core" 2>&1 | tail -n 2
dotnet run --project "$REPO/Gpu/LiberaGpu.Core.Tests" -- --export-fluid "$S/gpu-fluid" 2>&1 | tail -n 2
echo "Fixtures written to $S"
