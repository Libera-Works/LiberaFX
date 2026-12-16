#ifndef LIBERAFX_INTEROP_CUSTOM_NODES_H
#define LIBERAFX_INTEROP_CUSTOM_NODES_H

/* #139 runtime custom nodes and full host options through the C ABI.

   Custom nodes: the C view of liberafx::CustomNodeDescriptor and CustomNodePolicy. Register them once, before the hosts
   that use them are created; hosts, host pools and effect worlds created afterwards see every registered node next to
   the project nodes compiled into the library. Registration is process-wide and permanent: a registered node's
   callbacks and context must stay valid until the library unloads. A type id can be registered once.

   Callbacks: function runs on scheduler workers for Parameter nodes (only when workerSafe is set may more than one
   instance run at once) and only from owner-thread dispatch for Signal nodes. Callbacks must not call back into the
   library, block, or allocate per call. */

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { LIBERA_CUSTOM_EXECUTION_PARAMETER = 1, LIBERA_CUSTOM_EXECUTION_SIGNAL = 2 };

/* #144 custom node ABI v2: typed values in float. Quaternion is FLOAT4; Int32 ports carry int32 bits. */
typedef enum LiberaVmType {
    LIBERA_VM_FLOAT = 1, LIBERA_VM_FLOAT2 = 2, LIBERA_VM_FLOAT3 = 3, LIBERA_VM_FLOAT4 = 4, LIBERA_VM_INT32 = 5,
    LIBERA_VM_MATRIX3X3 = 6, LIBERA_VM_MATRIX3X4 = 7, LIBERA_VM_MATRIX4X4 = 8
} LiberaVmType;
enum { LIBERA_CUSTOM_MAX_INPUTS = 16, LIBERA_CUSTOM_MAX_OUTPUTS = 8, LIBERA_CUSTOM_MAX_BRANCHES = 8 };

/* One value inside a packed float buffer: words = the type's word count (1..4, 9, 12, 16), offset in words. */
typedef struct LiberaValueSlot {
    uint8_t type;                  /* LiberaVmType */
    uint8_t isColor;
    uint16_t words;
    uint32_t offset;
} LiberaValueSlot;

/* One call. Input i starts at inputSlots[i].offset (a multiple of 4 words); a matrix is one row-major value. Fields
   marked out are read back after the callback returns. */
typedef struct LiberaCustomNodeInvocation {
    uint32_t structSize;
    uint32_t inputCount, outputCount;  /* up to 16 / 8 */
    uint32_t constantCount;            /* words in constants, same layout as inputs */
    const LiberaValueSlot* inputSlots;
    const LiberaValueSlot* outputSlots;
    const float* inputs;               /* 16-byte aligned */
    float* outputs;                    /* packed by outputSlots, 16-byte aligned */
    const float* constants;            /* the input defaults */
    void* state;                       /* stateBytes of per-instance state, stateAlignment aligned */
    uint64_t stateBytes;
    void* context;                     /* the descriptor's context */
    double time, effectTime, frameDelta;
    double realEffectTime, realInstanceAge, realFrameDelta;
    uint32_t hasTimeContext;
    uint32_t qualityTier;              /* the owning instance's live quality tier */
    const uint32_t* pointSetCounts;    /* two per Point Set (points, primitives) */
    uint32_t pointSetCountSize;
    /* out (Signal nodes): */
    uint32_t selectedBranch;           /* 0..branchCount-1, or 0xff for none */
    uint32_t deferSignal;
    double delaySeconds;
    uint32_t forceScope, enterPhase;
} LiberaCustomNodeInvocation;

typedef int32_t(LIBERA_INTEROP_CALL* LiberaCustomNodeFunction)(LiberaCustomNodeInvocation* invocation);
/* Optional SoA entry for the CPU particle batch path: one column pointer per input and output word, count each. */
typedef int32_t(LIBERA_INTEROP_CALL* LiberaCustomNodeBatchFunction)(LiberaCustomNodeInvocation* invocation,
    uint64_t count, const float* const* inputColumns, float* const* outputColumns);
typedef int32_t(LIBERA_INTEROP_CALL* LiberaCustomNodeInitialize)(void* state, uint64_t stateBytes, void* context);
typedef void(LIBERA_INTEROP_CALL* LiberaCustomNodeCleanup)(void* state, uint64_t stateBytes, void* context);

typedef struct LiberaCustomNodeDescriptor {
    uint32_t structSize;
    uint32_t abiVersion;           /* the node's own version, matched against packages */
    uint8_t typeId[16];
    uint32_t execution;            /* LIBERA_CUSTOM_EXECUTION_* */
    uint32_t inputCount;           /* 0..16 */
    uint32_t outputCount;          /* 1..8 for Parameter nodes, 0 for Signal nodes */
    uint32_t branchCount;          /* Signal nodes, 0..8 */
    uint8_t inputTypes[16];        /* LiberaVmType */
    uint8_t inputIsColor[16];      /* FLOAT4 only */
    uint8_t outputTypes[8];
    uint8_t outputIsColor[8];
    uint32_t stateAlignment;       /* 16..64, power of two; 0 = 16 */
    uint32_t reserved0;
    uint64_t stateBytes;
    LiberaCustomNodeFunction function;
    LiberaCustomNodeBatchFunction functionBatch; /* may be NULL */
    LiberaCustomNodeInitialize initialize; /* may be NULL */
    LiberaCustomNodeCleanup cleanup;       /* may be NULL */
    void* context;
    /* Policy: */
    uint32_t reusable;             /* state may be reused by a later instance after cleanup */
    uint32_t workerSafe;           /* callbacks may run on several workers at once */
    uint32_t parallelPreparation;  /* initialize/cleanup may run while hosts are prepared in parallel */
    uint32_t reserved;
} LiberaCustomNodeDescriptor;

/* All or nothing: INVALID_ARGUMENT for a malformed descriptor, BUSY for a type id already registered. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_custom_nodes_register(
    const LiberaCustomNodeDescriptor* descriptors, uint32_t count);
/* Registered nodes plus the project nodes compiled in. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_custom_nodes_count(uint32_t* outCount);

/* Every SpawnableHostOptions field. Zero keeps the C++ default for the limits marked so. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSpawnableHostOptions {
    uint32_t structSize;
    uint32_t maxActivePerTemplate;         /* 0 = 32 */
    uint64_t memoryBudgetBytesPerTemplate; /* 0 = 4 MiB */
    uint32_t eventCapacity;                /* 0 = 128 */
    uint32_t instructionBudget;            /* 0 = 10000 */
    uint32_t cpuParticleBatching;          /* 1 normally; 0 forces the interpreter (comparisons) */
    uint32_t cpuTopologyJournal;
    uint64_t cpuTopologyJournalCapacityPerSystem;
    uint64_t cpuTopologyMaxStreamsPerEpoch;      /* 0 = 128 */
    uint32_t cpuTopologyRequireCoordinator;      /* needs the journal */
    uint32_t topologyBackend;                    /* #88 LIBERA_TOPOLOGY_BACKEND_*: 0 Parent, 1 ComputeOnly */
    uint64_t cpuTopologyMaxCoordinators;         /* 0 = 128 */
    /* #151 / #251, read when structSize covers them (a caller built before passes the smaller size: one thread).
       The game's threads one CPU Particle system's Update may split over when the host is advanced on its own
       (a host in an effect world uses the world's threads); see LiberaEffectWorldOptions (LbInteropPlayback.h).
       Results are bit-identical for any value. */
    uint32_t lanes;            /* form A: 1 to 16 */
    uint32_t reserved;
    void* parallelFor;         /* form A: a LiberaParallelFor (LbInteropPlayback.h); NULL = none */
    void* parallelForUser;
    uint64_t workerThreads;    /* form B: a LiberaWorkerThreadsHandle; 0 = none */
} LiberaSpawnableHostOptions;
/* structSize of a caller built before lanes. */
#define LIBERA_SPAWNABLE_HOST_OPTIONS_SIZE_V1 64u

/* libera_spawnable_host_create with every option. options NULL = all defaults. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_create_ex(const uint8_t* bytes,
    uint64_t byteCount, const LiberaSpawnableHostOptions* options, LiberaSpawnableHostHandle* outHost);

#ifdef __cplusplus
}
#endif

#endif
