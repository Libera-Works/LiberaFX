#ifndef LIBERAFX_INTEROP_MATH_H
#define LIBERAFX_INTEROP_MATH_H

/* #144 cross-platform determinism check (docs/design/vm-typed-values.md, "Determinism rules"). Runs Core's
   deterministic math functions and every VM table operation over fixed inputs and compares the result bits with the
   golden values recorded when the library was written. An engine build whose flags (fast-math, FMA contraction) or
   platform change the results reports matches = 0. Takes a few milliseconds; call it from tests, not per frame. */

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LiberaMathDeterminismReport {
    uint64_t functions;          /* combined digest of the deterministic math functions */
    uint64_t operations;         /* combined digest of the VM table operations */
    uint64_t expectedFunctions;
    uint64_t expectedOperations;
    uint32_t contractionOff;     /* 1 when a * b + c gave the unfused bits in float and double */
    uint32_t matches;            /* 1 when every value above is as expected */
} LiberaMathDeterminismReport;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_math_determinism_check(LiberaMathDeterminismReport* report);

/* #291 (docs/design/shared-contracts.md section 4): Core's own value computations for tools. The converter and its
   tests call these instead of re-implementing the maths, so a folded constant, a preview or a baked table gets the
   runtime's bits. Pure functions: any thread. */

/* One VM table operation (Editor/Assets/Vm/Operations.json, liberafx/LbVmOperations.generated.h). Strings are static. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaVmOperationInfo {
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
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_vm_operation_info(uint16_t op, LiberaVmOperationInfo* info);

/* Evaluates `op` for `lanes` independent sets of inputs, as the VM does (liberafx::vm::evaluateReference): lane p reads
   inputWords words at inputs + p * inputWords (the inputs in order, each kLbVmTypeWords long; Int32 as its bit pattern
   in a float word) and writes resultWords words at result + p * resultWords. Float results follow IEEE (a non-finite
   result is returned, not refused). LIBERA_INVALID_ARGUMENT for an unknown op, a null pointer or a word count that
   does not match the operation; LIBERA_ARITHMETIC_OVERFLOW when an Int32 operation divides by zero or overflows, with
   *failedLane (optional) set to the first such lane and that lane's result all zero (later lanes are still written). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_vm_evaluate(uint16_t op, const float* inputs,
    uint32_t inputWords, float* result, uint32_t resultWords, uint32_t lanes, uint32_t* failedLane);

/* An authored F-Curve key, as the editor stores it (weighted cubic segments included; the package holds them split
   into unweighted keys). interpolation: 0 constant, 1 linear, 2 cubic. Weights in 0.01 .. 0.99, 1/3 is unweighted. */
typedef struct LiberaCurveKey {
    double time;
    double value;
    double inSlope;
    double outSlope;
    double inWeight;
    double outWeight;
    uint32_t interpolation;
    uint32_t reserved;
} LiberaCurveKey;

/* The authored curve's value at each of `count` times (keys in time order, at most 10000; two keys may share a
   time, a jump: the segment that ends there gives the value at that time). Before the first key the
   first value, after the last the last value; a constant segment holds its left value up to (not including) the right
   key's time. This is the evaluation the editor bakes F-Curve tables (LUT) from and previews with. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_curve_sample(const LiberaCurveKey* keys, uint32_t keyCount,
    const double* times, double* values, uint32_t count);

/* The keys with each weighted cubic segment (a cubic key whose out weight, or whose next key's in weight, is not 1/3)
   split into 16 unweighted cubic segments, as packages hold F-Curves (the CPU program, the GPU render graph and live
   parameter changes all read the split keys). Each authored key is written as it is, with its index in sourceKeys;
   the 15 keys added per weighted segment lie on its Bezier at even steps of the curve parameter, with the Bezier's
   slope (clamped to +-1e6) as both slopes, weights 1/3 and sourceKeys UINT32_MAX. *expandedCount is always set to the
   number of keys the expansion has (at most keyCount * 16); with capacity 0 and null outputs that is all the call
   does. LIBERA_INVALID_ARGUMENT for more than 10000 keys, an interpolation over 2, a null pointer or too small a
   capacity. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_curve_expand_weighted(const LiberaCurveKey* keys,
    uint32_t keyCount, LiberaCurveKey* expanded, uint32_t* sourceKeys, uint32_t capacity, uint32_t* expandedCount);

/* A stateless built-in node of Core (the arithmetic, scalar, noise and other nodes in Core's own table), called once
   as the VM calls it. typeId: the node type's 16 bytes in the order the UUID text writes them. inputs: each input's
   words in order (kLbVmTypeWords of its type, Int32 as bits); outputs likewise. The time context is zero and the
   quality tier Low. LIBERA_NODE_NOT_FOUND for an unknown type or a node with state or branches;
   LIBERA_INVALID_ARGUMENT when a word count does not match the node; otherwise the node's own result (for example
   LIBERA_NON_FINITE). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_builtin_node_evaluate(const uint8_t typeId[16],
    const float* inputs, uint32_t inputWords, float* outputs, uint32_t outputWords);

/* The shared random rule (docs/design/shared-random.md, Core/Source/Math/LbRandomMath.h). */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_word(uint32_t seed, uint32_t sampleIndex, uint32_t stream);
LIBERA_INTEROP_API double LIBERA_INTEROP_CALL libera_random_unit(uint32_t seed, uint32_t sampleIndex, uint32_t stream);
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_instance_system_seed(uint32_t systemSeed, uint32_t instanceSeed);
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_particle_seed(uint32_t systemSeed, uint64_t id);

/* #291: one operation of the GPU interpreter that reads only its operands, computed by the shader source itself
   (GpuShared/GpuInterpreterCore.lsl LiberaGpuPureOperation with GpuSupport.lsl, LiberaMath.lsl and Random.lsl, compiled
   into this library): the GPU's value, which the tools and the engine GPU references compare with. instruction: the
   packet's eight words (op | type << 16, destination, a, b, c, d, aux, integer); an operand reference carries its
   value type in bits 24-27. operands: a, b, c and d, four words each. constants: the packet's constant pool (Curve LUT
   reads its table there). LIBERA_INVALID_ARGUMENT for an operation that needs the particle, the globals, the outputs
   or a resource. A GPU may round differently (fused multiply-add, approximate reciprocal square root), so compare
   with a tolerance, not bits. A tools-only export: built when the library is built from a checkout (the .lsl sources
   are there); an engine SDK's copy of Core does not export it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_pure_operation(const uint32_t instruction[8],
    const uint32_t operands[16], const uint32_t* constants, uint32_t constantWords, uint32_t result[4]);

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaMathDeterminismReport) == 40 && LIBERA_INTEROP_ALIGNOF(LiberaMathDeterminismReport) == 8);
LIBERA_INTEROP_ASSERT(sizeof(LiberaVmOperationInfo) == 40 && LIBERA_INTEROP_ALIGNOF(LiberaVmOperationInfo) == 8);
LIBERA_INTEROP_ASSERT(sizeof(LiberaCurveKey) == 56 && LIBERA_INTEROP_ALIGNOF(LiberaCurveKey) == 8);
#endif

#ifdef __cplusplus
}
#endif

#endif
