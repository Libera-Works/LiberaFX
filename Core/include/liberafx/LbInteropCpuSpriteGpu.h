#ifndef LIBERAFX_INTEROP_CPU_SPRITE_GPU_H
#define LIBERAFX_INTEROP_CPU_SPRITE_GPU_H

/* #151 fix 2b through the C ABI: the C view of liberafx/LbCpuSpriteGpu.h (docs/design/cpu-particle-speed.md,
   "Fix 2b" and "Bounds"). A CPU Sprite Renderer whose draw has a GPU program draws through the engine's GPU sprite
   path: each frame the engine packs the live CPU particles (libera_cpu_sprite_gpu_pack) into the GPU particle layout
   and the program's CustomData words, uploads both and runs the Render-stage packet
   (LIBERA_DRAW_LIST_CPU_SPRITE_GPU_PACKET), the sort and the sprite instances on the GPU. Auto bounds are the box of
   the CPU positions grown by how far the drawn sprites reach past them. Every call is stateless and thread-safe. */

#include "liberafx/LbInterop.h"
#include "liberafx/LbInteropDrawDescription.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Words of one packed GPU particle (Core asserts that it is the record of gpu/LbGpuLayout.generated.h). */
#define LIBERA_CPU_SPRITE_GPU_PARTICLE_WORDS 20u

enum { LIBERA_CPU_SPRITE_GPU_INPUT_SEED = 0, LIBERA_CPU_SPRITE_GPU_INPUT_ID = 1, LIBERA_CPU_SPRITE_GPU_INPUT_NORMALIZED_AGE = 2,
    LIBERA_CPU_SPRITE_GPU_INPUT_ORIENTATION = 3, LIBERA_CPU_SPRITE_GPU_INPUT_CUSTOM = 4 };
/* How the Render Graph's Position output follows the particle (none: the scene-wide box unless Fixed). */
enum { LIBERA_CPU_SPRITE_GPU_POSITION_NONE = 0, LIBERA_CPU_SPRITE_GPU_POSITION_PARTICLE = 1,
    LIBERA_CPU_SPRITE_GPU_POSITION_DRAWN_PARTICLE = 2 };
/* What the Size output is: unknown, the particle size times the Draw scale, or sizeConstant. */
enum { LIBERA_CPU_SPRITE_GPU_SIZE_NONE = 0, LIBERA_CPU_SPRITE_GPU_SIZE_PARTICLE = 1, LIBERA_CPU_SPRITE_GPU_SIZE_CONSTANT = 2 };

/* One CustomData word range the program reads (LIBERA_DRAW_LIST_CPU_SPRITE_GPU_INPUTS). */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaCpuSpriteGpuInput {
    uint32_t source; /* LIBERA_CPU_SPRITE_GPU_INPUT_* */
    uint32_t index;  /* Particle Custom slot (custom only) */
    uint32_t offset; /* first word within the particle's customStride words */
    uint32_t width;  /* 4 for orientation, else 1 */
} LiberaCpuSpriteGpuInput;

/* A draw's GPU program; hasProgram 0 when the sprite stays on the CPU path (LIBERA_DRAW_STRING_GPU_RENDER_FALLBACK). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaDrawCpuSpriteGpu {
    uint32_t structSize;
    uint32_t hasProgram;
    uint32_t stride, instructions, registers; /* the Render-stage packet's output stride, instructions and registers */
    int32_t slots[6];                         /* sprite output offsets: position, right, up, size, color */
    uint32_t customStride, inputCount;
    uint32_t positionSource, sizeSource;      /* LIBERA_CPU_SPRITE_GPU_POSITION_*, LIBERA_CPU_SPRITE_GPU_SIZE_* */
    double sizeConstant[2];
} LiberaDrawCpuSpriteGpu;

/* A box (positions through instance rows); valid 0 when no position was finite. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaCpuSpriteGpuBox {
    double min[3];
    double max[3];
    uint32_t valid, reserved;
} LiberaCpuSpriteGpuBox;

LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_cpu_sprite_gpu(
    LiberaRenderDescriptionHandle description, uint32_t draw, LiberaDrawCpuSpriteGpu* info);

/* Packs count particles: particleWords gets LIBERA_CPU_SPRITE_GPU_PARTICLE_WORDS words each, customWords customStride
   floats each (may be null when customStride is 0), filled from inputs. custom holds the Particle Custom values,
   customSlots doubles each. randoms (may be null) replaces each particle's instance random (a Procedural Material
   sprite's material value standard[3]). LIBERA_INVALID_ARGUMENT when an input reads a slot past customSlots. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_pack(const LiberaCpuSpriteGpuInput* inputs,
    uint32_t inputCount, uint32_t customStride, const LiberaRenderParticle* particles, uint64_t count, const double* custom,
    uint32_t customSlots, uint32_t* particleWords, float* customWords, const float* randoms);

/* The box of the particles' positions through rows (3 x 4, row-major, column vectors). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_position_box(const LiberaRenderParticle* particles,
    uint64_t count, const double rows[12], LiberaCpuSpriteGpuBox* outBox);

/* How far the drawn instances (16 floats each: rows 0-2, colour) reach past positions, each placing the mesh box
   meshCentre +- meshExtent; negative when none is drawn. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_reach(const float* instances, uint64_t count,
    const double meshCentre[3], const double meshExtent[3], const LiberaCpuSpriteGpuBox* positions, double* outReach);

/* The CPU estimate of a one-quad sprite's reach for a draw's sizeSource / sizeConstant (negative when unknown). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_cpu_sprite_gpu_size_reach(uint32_t sizeSource,
    const double sizeConstant[2], const LiberaRenderParticle* particles, uint64_t count, double sizeScale, double lengthScale,
    double* outReach);

#ifdef __cplusplus
}
#endif

#endif
