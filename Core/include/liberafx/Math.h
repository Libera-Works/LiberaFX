#ifndef LIBERAFX_MATH_H
#define LIBERAFX_MATH_H

/* LIBERA FX C interface: Coordinate bases, curves, random numbers and the determinism check. */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
typedef struct LiberaCoordinateBasis {
    int32_t axisX, axisY, axisZ;
    double unitsPerMetre;
} LiberaCoordinateBasis;
/* Signed host axes for effect X/right,Y/up,Z/forward. Unity={1,2,3,1},
   Unreal (Z up, X forward)={2,3,1,100}, Godot={1,2,-3,1}. Spatial kinds: position=0,
   physical vector=1, direction=2, normal=3, angular vector=4, transform=5,
   canonical-vertex draw transform=6 (3 values each, 16 for a transform), rotation=7 (#375: a quaternion x, y, z, w),
   length=8 (#375: 1 to 4 distances). Numeric colours are not spatial values. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_coordinate_convert(
    const LiberaCoordinateBasis* basis, uint32_t kind, uint32_t toHost,
    const double* source, uint32_t width, double destination[]);

typedef struct LiberaMathDeterminismReport {
    uint64_t functions;          /* combined digest of the deterministic math functions */
    uint64_t operations;         /* combined digest of the VM table operations */
    uint64_t expectedFunctions;
    uint64_t expectedOperations;
    uint32_t contractionOff;     /* 1 when a * b + c gave the unfused bits in float and double */
    uint32_t matches;            /* 1 when every value above is as expected */
} LiberaMathDeterminismReport;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_math_determinism_check(LiberaMathDeterminismReport* outReport);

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
    const double* times, double values[], uint32_t count);

/* The keys with each weighted cubic segment (a cubic key whose out weight, or whose next key's in weight, is not 1/3)
   split into 16 unweighted cubic segments, as packages hold F-Curves (the CPU program, the GPU render graph and live
   parameter changes all read the split keys). Each authored key is written as it is, with its index in sourceKeys;
   the 15 keys added per weighted segment lie on its Bezier at even steps of the curve parameter, with the Bezier's
   slope (clamped to +-1e6) as both slopes, weights 1/3 and sourceKeys UINT32_MAX. *outExpandedCount is always set to the
   number of keys the expansion has (at most keyCount * 16); with capacity 0 and null outputs that is all the call
   does. LIBERA_INVALID_ARGUMENT for more than 10000 keys, an interpolation over 2, a null pointer or too small a
   capacity. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_curve_expand_weighted(const LiberaCurveKey* keys,
    uint32_t keyCount, LiberaCurveKey expanded[], uint32_t sourceKeys[], uint32_t capacity, uint32_t* outExpandedCount);

/* The shared random rule (docs/design/shared-random.md, Core/Source/Math/LbRandomMath.h). */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_word(uint32_t seed, uint32_t sampleIndex, uint32_t stream);
LIBERA_INTEROP_API double LIBERA_INTEROP_CALL libera_random_unit(uint32_t seed, uint32_t sampleIndex, uint32_t stream);
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_instance_system_seed(uint32_t systemSeed, uint32_t instanceSeed);
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_particle_seed(uint32_t systemSeed, uint64_t id);
/* #416 (docs/design/game-seed.md): the shared source of a running game is a game seed and a counter. The seed of the play
   number `counter` (from 0); a game that sets no seed uses the initial one, the same on every machine and start. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_initial_game_seed(void);
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_play_seed(uint32_t gameSeed, uint32_t counter);
/* The same for truly random plays, which have a source and a counter of their own. start: one number from the operating
   system, asked once; or the game seed, when these plays are to repeat too. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_random_truly_random_seed(uint32_t start, uint32_t counter);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaMathDeterminismReport) == 40 &&
    LIBERA_INTEROP_ALIGNOF(LiberaMathDeterminismReport) == 8);
LIBERA_INTEROP_ASSERT(sizeof(LiberaCurveKey) == 56 &&
    LIBERA_INTEROP_ALIGNOF(LiberaCurveKey) == 8);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_MATH_H */
