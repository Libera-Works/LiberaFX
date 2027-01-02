#ifndef LIBERAFX_BASE_H
#define LIBERAFX_BASE_H

/* LIBERA FX C interface: What every entry shares: export and calling macros, handles, result codes, values, the ABI version. */

#include <stddef.h>
#include <stdint.h>

#if defined(_MSC_VER)
#define LIBERA_INTEROP_ALIGN(bytes) __declspec(align(bytes))
#else
#define LIBERA_INTEROP_ALIGN(bytes) __attribute__((aligned(bytes)))
#endif

/* One macro stands before every function of the C interface. Who uses Core, or builds it as static code, sets nothing: then it
   is empty, and the same header links with the static library and with the DLL.
   LIBERA_INTEROP_BUILD is for the build of the DLL alone, and exports the functions. A shared module of your own that
   contains Core defines LIBERA_INTEROP_API as its export macro instead. */
#if defined(LIBERA_INTEROP_BUILD) && defined(LIBERA_INTEROP_API)
#error "LIBERA FX: set LIBERA_INTEROP_BUILD (Core is built as liberafx_native) or LIBERA_INTEROP_API (your own module exports Core), not both. A static build sets neither."
#endif
#if defined(_WIN32)
#define LIBERA_INTEROP_CALL __cdecl
#else
#define LIBERA_INTEROP_CALL
#endif
#if defined(LIBERA_INTEROP_BUILD) && defined(_WIN32)
#define LIBERA_INTEROP_API __declspec(dllexport)
#elif defined(LIBERA_INTEROP_BUILD)
#define LIBERA_INTEROP_API __attribute__((visibility("default")))
#elif !defined(LIBERA_INTEROP_API)
#define LIBERA_INTEROP_API
#endif

/* Every entry checks the layout of its records with LIBERA_INTEROP_ASSERT (C++ and C11; older C skips the checks).
   The records are host ABI records, not packed bytecode/wire overlays: each entry keeps #pragma pack(8) around them,
   whatever packing the includer uses. They are not SIMD vectors: values need 8-byte alignment, atlas/vertices 4. */
#if !defined(LIBERA_INTEROP_ASSERT) && defined(__cplusplus)
#define LIBERA_INTEROP_ASSERT(expression) static_assert(expression, "LiberaFx ABI layout")
#define LIBERA_INTEROP_ALIGNOF(type) alignof(type)
#elif !defined(LIBERA_INTEROP_ASSERT) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define LIBERA_INTEROP_ASSERT(expression) _Static_assert(expression, "LiberaFx ABI layout")
#define LIBERA_INTEROP_ALIGNOF(type) _Alignof(type)
#endif
#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)

typedef uint64_t LiberaProgram;
typedef uint64_t LiberaInstance;
typedef uint64_t LiberaGeneratorPool;
typedef uint64_t LiberaGeneratorInstance;
typedef uint64_t LiberaSpawnableHostHandle;
typedef uint64_t LiberaSpawnableHostPoolHandle;

typedef uint64_t LiberaEffectWorldHandle;

typedef uint32_t LiberaBinding;
typedef int32_t LiberaResult;
enum {
    LIBERA_OK = 0, LIBERA_INVALID_ARGUMENT = 1, LIBERA_INVALID_BINARY = 2,
    LIBERA_UNSUPPORTED_BINARY = 3, LIBERA_INSUFFICIENT_WORK = 4,
    LIBERA_BUSY = 5, LIBERA_QUEUE_REJECTED = 6, LIBERA_NOT_READY = 7,
    LIBERA_NODE_NOT_FOUND = 8, LIBERA_DIVIDE_BY_ZERO = 9, LIBERA_NON_FINITE = 10,
    LIBERA_INVALID_VALUE_TYPE = 11, LIBERA_UNKNOWN_CUSTOM_NODE = 12,
    LIBERA_INVALID_HANDLE = 13, LIBERA_INSTRUCTION_BUDGET_EXCEEDED = 14,
    LIBERA_OUT_OF_MEMORY = 15, LIBERA_INTERNAL_ERROR = 16,
    LIBERA_COUNTER_OVERFLOW = 17, LIBERA_ARITHMETIC_OVERFLOW = 18
};
typedef enum LiberaValueType {
    LIBERA_VALUE_TYPE_NONE = 0, LIBERA_VALUE_TYPE_FLOAT = 1, LIBERA_VALUE_TYPE_INT32 = 2,
    LIBERA_VALUE_TYPE_VECTOR2 = 3, LIBERA_VALUE_TYPE_VECTOR3 = 4,
    LIBERA_VALUE_TYPE_VECTOR4 = 5, LIBERA_VALUE_TYPE_COLOR = 6,
    LIBERA_VALUE_TYPE_ENUM = 7, LIBERA_VALUE_TYPE_MATRIX3X3 = 8,
    LIBERA_VALUE_TYPE_MATRIX3X4 = 9, LIBERA_VALUE_TYPE_MATRIX4X4 = 10, LIBERA_VALUE_TYPE_UNKNOWN = 255
} LiberaValueType;
/* #368, #562: the clocks of a scope (the effect or a Spawnable instance) at the last step, in seconds. "real": without the time scale. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaScopeClock {
    double age;                        /* what the scope has run: Time and Instance Age */
    double effectAge, realEffectAge, realAge;
    double frameDelta;                 /* of the last step */
    double normalizedAge;              /* 0..1 of the scope's Life Time; 0 without one */
} LiberaScopeClock;
/* #515: a scope that a Paused pin can hold (libera_spawnable_host_scope_pause). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaScopePause {
    double start;                      /* of the scope, in effect time; it moves on while the scope stands still */
    uint64_t picture;                  /* not 0: the scope stands still, and its picture is that of every frame with this number */
    uint32_t canPause;
    uint32_t reserved;
} LiberaScopePause;
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaValue {
    double x, y, z, w;
    uint32_t componentCount;
    uint32_t reserved;
} LiberaValue;

/* All lengths are element counts except byteCount. Pointers are borrowed only
   during the call, must address valid storage, and must not alias output arrays.
   IDs are 16 bytes in compiler/Guid big-endian order, not Windows GUID layout.
   Calls serialize internally; ordinary evaluation executes on the caller.
   Effect-world batches exclusively hand eligible Core work to joined lanes.
   Native work/default allocations are explicitly aligned to at least 16 bytes.
   No borrowed work/GPU buffer API is exposed. Output POD arrays need only their
   declared type alignment; never cast their lanes to aligned SIMD vectors.
   Buffers are allocated only during create. Bind tokens once before frame loops.
   Tokens are instance-local; never use them with another instance. */
LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_abi_version(void);

#pragma pack(pop)

#ifdef LIBERA_INTEROP_ASSERT
LIBERA_INTEROP_ASSERT(sizeof(LiberaValue) == 40 &&
    LIBERA_INTEROP_ALIGNOF(LiberaValue) == 8);
LIBERA_INTEROP_ASSERT(offsetof(LiberaValue, x) == 0 &&
    offsetof(LiberaValue, y) == 8 &&
    offsetof(LiberaValue, z) == 16 &&
    offsetof(LiberaValue, w) == 24 &&
    offsetof(LiberaValue, componentCount) == 32 &&
    offsetof(LiberaValue, reserved) == 36);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_BASE_H */
