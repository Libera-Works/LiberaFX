#ifndef LIBERAFX_VM_H
#define LIBERAFX_VM_H

/* LIBERA FX C interface: The program, instance and generator level: values, parameters, evaluation, scheduled events, VM operations. */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
enum { LIBERA_GENERATOR_SPAWN = 1, LIBERA_GENERATOR_STOP = 2, LIBERA_GENERATOR_DESTROY = 3 };

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGeneratorCapture {
    uint8_t nodeId[16];
    uint32_t inputSlot, component;
    double value;
} LiberaGeneratorCapture;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGeneratorEvent {
    uint32_t kind, reserved;
    uint8_t containerId[16];
    LiberaGeneratorInstance instanceId;
    double startTime;
    uint64_t seed;
} LiberaGeneratorEvent;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaGeneratorSignalEvent {
    uint8_t containerId[16];
    LiberaGeneratorInstance instanceId;
    uint8_t nodeId[16];
    double time;
    uint64_t seed;
} LiberaGeneratorSignalEvent;

typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGeneratorLifecycle {
    uint8_t onStartNodeId[16], lifeNodeId[16];
    uint32_t flags, instructionBudget;
} LiberaGeneratorLifecycle;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLifetimeSample {
    double age, remaining, normalizedAge;
    uint32_t expired, infinite;
} LiberaLifetimeSample;

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaScheduledEvent {
    double time;
    uint64_t token;
} LiberaScheduledEvent;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_instance_create(
    LiberaProgram program, LiberaInstance* outInstance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_instance_release(LiberaInstance instance);
/* Set before each evaluation for Effect Age and Delta Time nodes. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_instance_set_time_context(
    LiberaInstance instance, double effectTime, double frameDelta);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_instance_set_quality(
    LiberaInstance instance, uint8_t availability, uint8_t tier, uint8_t source, uint64_t frameSerial);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_bind_value(
    LiberaInstance instance, const uint8_t nodeId[16], LiberaBinding* outBinding);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_bind_parameter(
    LiberaInstance instance, const uint8_t nodeId[16], uint32_t inputSlot,
    uint32_t component, LiberaBinding* outBinding);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_value_type(
    LiberaInstance instance, LiberaBinding binding, LiberaValueType* outType);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_parameter_type(
    LiberaInstance instance, LiberaBinding binding, LiberaValueType* outType);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_value_read_int32(
    LiberaInstance instance, LiberaBinding binding, int32_t* outValue);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_parameter_get_int32(
    LiberaInstance instance, LiberaBinding binding, int32_t* outValue);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_parameter_set_int32(
    LiberaInstance instance, LiberaBinding binding, int32_t value);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_parameter_get(
    LiberaInstance instance, LiberaBinding binding, double* outValue);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_parameter_set(
    LiberaInstance instance, LiberaBinding binding, double value);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_values_read(
    LiberaInstance instance, const LiberaBinding* bindings, uint32_t count, LiberaValue outValues[]);
/* Validates all tokens before updating. On failure output is unspecified; do not
   render stale/partial data. Zero count permits update without reading outputs. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_evaluate(
    LiberaInstance instance, double time, const LiberaBinding* bindings,
    uint32_t count, LiberaValue outValues[]);
/* Opt-in root lifetime. infinite must be 0 or 1; duration is ignored if 1.
   elapsed is scaled seconds since start. OnStart is optional. Output is valid
   only on success; the deadline is reported once after the clamped evaluation.
   Stop never reports expiry. Restart requires a new instance.
   A host must keep the parent alive until children and queued continuations
   complete; use drain for subsequent updates and finish only when quiescent.
   These primitives do not manage child pools or dispatch Destroy automatically.
   Configure game IO before this call, if needed. A previous raw evaluation or
   game_io_start prevents managed playback. Once start is attempted, use these
   lifetime calls instead of raw evaluate, game_io_start/update, or raw signal
   dispatch. Managed game input signals use the last successfully evaluated age.
   values_read and game IO event draining remain available. A failed evaluation,
   property publication or OnStart is terminal; create a fresh instance. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_start(
    LiberaInstance instance, double duration, uint32_t infinite,
    const uint8_t onStartNodeId[16], uint32_t instructionBudget, LiberaLifetimeSample* outSample);
/* Capture a finite scalar duration from the initial evaluation, before OnStart.
   The captured value is not affected by subsequent property changes. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_start_captured(
    LiberaInstance instance, const uint8_t lifeNodeId[16],
    const uint8_t onStartNodeId[16], uint32_t instructionBudget, LiberaLifetimeSample* outSample);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_advance(
    LiberaInstance instance, double elapsed, LiberaLifetimeSample* outSample);
/* After deadline, keep the parent active while owned work completes. Do not
   report final destruction until all children and continuations have finished. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_drain(LiberaInstance instance, double elapsed);
/* Bounded owner-thread continuation queue. Advance/drain must not skip the
   next scheduled time; take consumes a due event before the host delivers it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_schedule(
    LiberaInstance instance, double time, uint64_t token);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_next_scheduled(
    LiberaInstance instance, LiberaScheduledEvent* outEvent, uint32_t* outHasEvent);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_take_scheduled(
    LiberaInstance instance, LiberaScheduledEvent* outEvent, uint32_t* outHasEvent);
/* Deferred signal continuations use the instance's local effect time. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_next_deferred_signal(
    LiberaInstance instance, double* outTime, uint32_t* outHasSignal);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_dispatch_deferred_signal(
    LiberaInstance instance, double time, uint32_t instructionBudget);
/* Mark the owner for natural termination; scheduled work still drains before Destroy. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_request_natural_end(LiberaInstance instance);
/* Dispatch natural root Destroy at most once after owned work is quiescent. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_destroy(
    LiberaInstance instance, const uint8_t nodeId[16], uint32_t instructionBudget);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_finish(LiberaInstance instance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_stop(LiberaInstance instance);

/* Manual, synchronous runtime-only instance pool. The program is retained until
   pool release. Captures override template defaults at spawn, not live bindings.
   The event queue must be drained; full queues reject spawn/stop/reset. Event kind
   1 is spawn and 2 is stop. Configured lifecycle pools additionally emit 3
   (local Destroy) only on natural lifetime expiry. Drain and route Destroy
   before finalize; the frozen instance remains readable until then.
   All IDs are scoped to this pool and never reused.
   Evaluations use time minus spawn time, independent for each instance. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_pool_create(
    LiberaProgram program, const uint8_t containerId[16], uint32_t maxActive,
    uint64_t memoryBudgetBytes, uint32_t eventCapacity, LiberaGeneratorPool* outPool);
/* Extended queue capture limit is 1..256 scalar lanes; legacy create uses 16. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_pool_create_ex(
    LiberaProgram program, const uint8_t containerId[16], uint32_t maxActive,
    uint64_t memoryBudgetBytes, uint32_t eventCapacity, uint32_t maxCaptureLanes,
    LiberaGeneratorPool* outPool);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_pool_release(LiberaGeneratorPool pool);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_spawn(
    LiberaGeneratorPool pool, double time, const LiberaGeneratorCapture* captures,
    uint32_t count, LiberaGeneratorInstance* outInstance);
/* enqueue is allocation-free and snapshots at most 16 scalar components.
   process runs on the owner thread; failed commands remain queued for retry. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_enqueue_spawn(
    LiberaGeneratorPool pool, double time, const LiberaGeneratorCapture* captures, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_enqueue_spawn_ex(
    LiberaGeneratorPool pool, double time, const LiberaGeneratorCapture* captures, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_process_spawns(
    LiberaGeneratorPool pool, uint32_t maxCommands, uint32_t* outProcessed);
enum { LIBERA_LIFECYCLE_ON_START = 1, LIBERA_LIFECYCLE_LIFE = 2, LIBERA_LIFECYCLE_DEFERRED_SIGNALS = 4 };
/* Configure an empty pool. After spawn, apply Live inputs, then start exactly
   once. Life is a scalar duration in seconds; zero expires after OnStart. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_configure_lifecycle(
    LiberaGeneratorPool pool, const LiberaGeneratorLifecycle* lifecycle);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_start(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_finalize(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_stop(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_reset(LiberaGeneratorPool pool);
/* Host supplies only lanes configured Live; captured lanes are not changed. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_set_live(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance,
    const LiberaGeneratorCapture* values, uint32_t count);
/* Apply CaptureAtSpawn lanes to a materialized instance before start. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_set_captured(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance,
    const LiberaGeneratorCapture* values, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_set_signal_outputs(
    LiberaGeneratorPool pool, const uint8_t* nodeIds, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_dispatch_signal(
    LiberaGeneratorPool pool, const uint8_t nodeId[16], double time, uint32_t instructionBudget);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_next_signal_event(
    LiberaGeneratorPool pool, LiberaGeneratorSignalEvent* outEvent, uint32_t* outHasEvent);
/* Supply effect elapsed time and the game frame's delta before each evaluation. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_set_time_context(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double effectTime, double frameDelta);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_evaluate(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double time);
/* Due times use the containing effect clock; elapsed returns the actual local
   evaluation age, including draining past the lifetime deadline. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_next_deferred_signal(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double* outTime, uint32_t* outHasSignal);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_dispatch_deferred_signal(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double time, uint32_t instructionBudget);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_elapsed(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double* outElapsed);
/* At-most-once natural owner end request at the instance's last evaluated global time. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_owner_destroy(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, const uint8_t nodeId[16],
    double time, uint32_t instructionBudget);
/* Last successful sample; infinite lifetimes report infinite remaining and normalizedAge 0. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_lifetime(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, LiberaLifetimeSample* outSample);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_value(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, const uint8_t nodeId[16],
    LiberaValue* outValue);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_generator_next_event(
    LiberaGeneratorPool pool, LiberaGeneratorEvent* outEvent, uint32_t* outHasEvent);
/* Load a v3 parent using package-provided per-container descriptors. The pools
   are retained by the program; release handles independently. Dispatch only
   enqueues captures; call generator_process_spawns outside the callback. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_dispatch_signal(
    LiberaInstance instance, const uint8_t nodeId[16], double time, uint32_t instructionBudget);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_dispatch_signal(
    LiberaInstance instance, const uint8_t nodeId[16], double time, uint32_t instructionBudget);

/* #291 (docs/design/shared-contracts.md section 4): Core's own value computations for tools. The converter and its
   tests call these instead of re-implementing the maths, so a folded constant, a preview or a baked table gets the
   runtime's bits. Pure functions: any thread. */

/* One VM table operation (Editor/Assets/Vm/Operations.json, liberafx/engine/Vm/LbVmOperations.generated.h). Strings are static. */
typedef struct LiberaVmOperationInfo {
    const char* id;            /* "AddF3" */
    const char* operation;     /* "Add" */
    uint8_t inputCount;
    uint8_t outputCount;
    uint8_t inputWords;        /* words of all inputs, in order */
    uint8_t resultWords;       /* words of the result record */
    uint8_t inputTypes[4];     /* LiberaVmType */
    uint8_t outputTypes[4];
    uint8_t outputOffsets[4];  /* word offset of each output in the result record */
    uint8_t batch;
    uint8_t reserved[3];
} LiberaVmOperationInfo;

/* The number of opcodes: table operations are 1 .. count - 1 (0 is None). */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_vm_operation_count(void);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_vm_operation_info(uint16_t op, LiberaVmOperationInfo* outInfo);

/* Evaluates `op` for `lanes` independent sets of inputs, as the VM does (liberafx::vm::evaluateReference): lane p reads
   inputWords words at inputs + p * inputWords (the inputs in order, each kLbVmTypeWords long; Int32 as its bit pattern
   in a float word) and writes resultWords words at result + p * resultWords. Float results follow IEEE (a non-finite
   result is returned, not refused). LIBERA_INVALID_ARGUMENT for an unknown op, a null pointer or a word count that
   does not match the operation; LIBERA_ARITHMETIC_OVERFLOW when an Int32 operation divides by zero or overflows, with
   *outFailedLane (optional) set to the first such lane and that lane's result all zero (later lanes are still written). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_vm_evaluate(uint16_t op, const float* inputs,
    uint32_t inputWords, float result[], uint32_t resultWords, uint32_t lanes, uint32_t* outFailedLane);

/* A stateless built-in node of Core (the arithmetic, scalar, noise and other nodes in Core's own table), called once
   as the VM calls it. typeId: the node type's 16 bytes in the order the UUID text writes them. inputs: each input's
   words in order (kLbVmTypeWords of its type, Int32 as bits); outputs likewise. The time context is zero and the
   quality tier Low. LIBERA_NODE_NOT_FOUND for an unknown type or a node with state or branches;
   LIBERA_INVALID_ARGUMENT when a word count does not match the node; otherwise the node's own result (for example
   LIBERA_NON_FINITE). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_builtin_node_evaluate(const uint8_t typeId[16],
    const float* inputs, uint32_t inputWords, float outputs[], uint32_t outputWords);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaGeneratorCapture) == 32 &&
    LIBERA_INTEROP_ALIGNOF(LiberaGeneratorCapture) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaGeneratorCapture, nodeId) == 0 &&
    offsetof(LiberaGeneratorCapture, inputSlot) == 16 &&
    offsetof(LiberaGeneratorCapture, component) == 20 &&
    offsetof(LiberaGeneratorCapture, value) == 24);
LIBERA_INTEROP_ASSERT(sizeof(LiberaGeneratorEvent) == 48 &&
    LIBERA_INTEROP_ALIGNOF(LiberaGeneratorEvent) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaGeneratorEvent, containerId) == 8 &&
    offsetof(LiberaGeneratorEvent, instanceId) == 24 &&
    offsetof(LiberaGeneratorEvent, startTime) == 32 &&
    offsetof(LiberaGeneratorEvent, seed) == 40);
LIBERA_INTEROP_ASSERT(sizeof(LiberaGeneratorSignalEvent) == 56 &&
    LIBERA_INTEROP_ALIGNOF(LiberaGeneratorSignalEvent) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaGeneratorSignalEvent, instanceId) == 16 &&
    offsetof(LiberaGeneratorSignalEvent, nodeId) == 24 &&
    offsetof(LiberaGeneratorSignalEvent, time) == 40 &&
    offsetof(LiberaGeneratorSignalEvent, seed) == 48);
LIBERA_INTEROP_ASSERT(sizeof(LiberaGeneratorLifecycle) == 40 &&
    LIBERA_INTEROP_ALIGNOF(LiberaGeneratorLifecycle) == 4);
LIBERA_INTEROP_ASSERT(offsetof(LiberaGeneratorLifecycle, flags) == 32 &&
    offsetof(LiberaGeneratorLifecycle, instructionBudget) == 36);
LIBERA_INTEROP_ASSERT(sizeof(LiberaLifetimeSample) == 32 &&
    LIBERA_INTEROP_ALIGNOF(LiberaLifetimeSample) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaLifetimeSample, age) == 0 &&
    offsetof(LiberaLifetimeSample, remaining) == 8 &&
    offsetof(LiberaLifetimeSample, normalizedAge) == 16 &&
    offsetof(LiberaLifetimeSample, expired) == 24 &&
    offsetof(LiberaLifetimeSample, infinite) == 28);
LIBERA_INTEROP_ASSERT(sizeof(LiberaVmOperationInfo) == (sizeof(void*) == 8 ? 40 : 28) &&
    LIBERA_INTEROP_ALIGNOF(LiberaVmOperationInfo) == sizeof(void*));
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_VM_H */
