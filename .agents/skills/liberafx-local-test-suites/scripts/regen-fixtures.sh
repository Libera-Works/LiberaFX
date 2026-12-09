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
run --constraint-fixtures "$S/constraint"
run --procedural-fixtures "$S/procedural"
run --topology-fixtures "$S/topo"
run --scene-depth-fixtures "$S/sd"
run --world-field-fixtures "$S/wf"
run --post-process-fixtures "$S/pp"
run --fluid-2d-fixtures "$S/f2d"
run --model-draw "$S/model-draw"
run --gpu-model-fixture "$S/gpu-model.lfxp"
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
echo "Fixtures written to $S"
