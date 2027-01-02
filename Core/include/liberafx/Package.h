#ifndef LIBERAFX_PACKAGE_H
#define LIBERAFX_PACKAGE_H

/* LIBERA FX C interface: Reading packages, bundles and libraries; asset overrides; runtime profiles (.lfxprofile). */

#include "liberafx/Base.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
/* Instances retain program ownership even after its public handle is released. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_program_release(LiberaProgram program);

/* The engine asset kinds a package references (LiberaLiveGameEngine.hasAsset, libera_package_engine_asset). */
enum {
    LIBERA_ENGINE_ASSET_MODEL = 0,
    LIBERA_ENGINE_ASSET_TEXTURE = 1,
    LIBERA_ENGINE_ASSET_MATERIAL = 2
};

typedef struct LIBERA_INTEROP_ALIGN(8) LiberaAssetOverrideInfo {
    uint32_t structSize;
    uint32_t reserved;
    uint8_t assetId[16];   /* big-endian GUID bytes */
    uint64_t byteCount;    /* the override package's size */
    uint64_t revision;     /* the registry revision that added it */
} LiberaAssetOverrideInfo;

/* How many overrides the process holds and the registry revision (changes on every add and revoke). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_asset_override_count(uint32_t* outCount,
    uint64_t* outRevision);
/* Copies the override package of the asset these package bytes belong to (the engine's own asset bytes).
   LIBERA_NODE_NOT_FOUND when there is none or the bytes carry no asset identity; LIBERA_INVALID_BINARY when the
   bytes are not a package. Fast while no override exists. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_asset_override_copy_for_package(const uint8_t* package,
    uint64_t packageByteCount, uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);
/* The same by asset identity (16 bytes, e.g. LiberaPackageInfo.assetId). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_asset_override_copy(const uint8_t* assetId,
    uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);
/* Nonzero when the game has this engine asset; kind and path as LiberaLiveGameEngine.hasAsset. */
typedef uint32_t(LIBERA_INTEROP_CALL* LiberaHasAsset)(void* user, uint32_t kind, const uint8_t* path, uint64_t pathLength);
/* Registers an override directly (the endpoint does this for editor transfers): the package checks of
   liberafx/engine/Host/LbAssetOverrides.h, with hasAsset (may be NULL) asked for each engine asset it references.
   engine: the game's engine id. On failure the reason is copied to error (same copy rule; 512 bytes suffice) and
   nothing changes. LIBERA_NODE_NOT_FOUND: a referenced engine asset is missing; LIBERA_QUEUE_REJECTED: limits. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_asset_override_register(const uint8_t* package,
    uint64_t byteCount, const uint8_t* engine, uint64_t engineLength, const uint8_t* label, uint64_t labelLength,
    LiberaHasAsset hasAsset,
    void* user, uint8_t outAssetId[16], uint8_t error[], uint64_t errorCapacity, uint64_t* outErrorBytes);
/* LIBERA_NODE_NOT_FOUND when the asset has no override. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_asset_override_revoke(const uint8_t* assetId);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_asset_override_revoke_all(uint32_t* outRemoved);
/* The overrides by index (0 .. count-1 of a snapshot taken by index 0), and each one's label. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_asset_override_info(uint32_t index,
    LiberaAssetOverrideInfo* out, uint8_t label[], uint64_t labelCapacity, uint64_t* outLabelBytes);

/* A copy of a package carrying assetId (16 bytes; all zero removes it), for tools and tests that stamp packages. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_with_asset_id(const uint8_t* package,
    uint64_t byteCount, const uint8_t* assetId, uint8_t destination[], uint64_t capacity, uint64_t* outByteCount);
/* The engine assets a package references: count, then each kind and path (copy rule) by index. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_engine_asset_count(const uint8_t* package,
    uint64_t byteCount, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_engine_asset(const uint8_t* package,
    uint64_t byteCount, uint32_t index, uint32_t* outKind, uint8_t path[], uint64_t capacity, uint64_t* outByteCount);

typedef uint64_t LiberaRuntimeProfileHandle;

enum {
    LIBERA_PROFILE_MAX_EFFECTS = 0,
    LIBERA_PROFILE_MAX_ACTIVE_PER_TEMPLATE = 1,
    LIBERA_PROFILE_MEMORY_PER_TEMPLATE_KIB = 2,
    LIBERA_PROFILE_PREPARED_HOST_POOL = 3,
    LIBERA_PROFILE_MAX_CPU_PARTICLES = 4,
    LIBERA_PROFILE_MAX_GPU_PARTICLES = 5,
    LIBERA_PROFILE_FLUID_MEMORY_MIB = 6,
    LIBERA_PROFILE_FIELD_MEMORY_MIB = 7,
    LIBERA_PROFILE_CONSTRAINT_ITERATIONS = 8,
    LIBERA_PROFILE_PREPARED_POOL_MEMORY_MIB = 9, /* #153: budget for every prepared host of a world's cache */
    LIBERA_PROFILE_PREPARED_POOL_IDLE_TRIM_SECONDS = 10, /* #153: automatic shrinking after idle seconds; unset = off */
    LIBERA_PROFILE_BUDGET_EFFECTS = 11, /* #233: live instances a world lets Run */
    LIBERA_PROFILE_SIGNAL_VALUES_PER_FRAME = 12, /* #257: valued signal firings an effect accepts per frame, 1 to 65536 */
    LIBERA_PROFILE_LIMIT_COUNT = 13
};

/* Parses UTF-8 text (at most 64 KiB). On LIBERA_INVALID_ARGUMENT, error (if given) receives "line N: …",
   NUL-terminated and truncated to errorCapacity. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_parse(
    const char* text, uint32_t length, LiberaRuntimeProfileHandle* outProfile, char* error, uint32_t errorCapacity);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_release(LiberaRuntimeProfileHandle profile);
/* #647 the one profile of the running game, whoever brings it. by: who brings it, a number of the engine (an effect); 0: the game
   itself, which always gets what it says. source: its file or asset, for the message. The first that brings one is its owner;
   another text is refused with LIBERA_BUSY while the owner lives, and message says so, once for each text. When the owner is gone its
   profile stays, until somebody brings another one. An empty text takes the own one away. LIBERA_INVALID_ARGUMENT: message has the
   line that is wrong, and nothing has changed. outProfile: the one in force now, or 0; it is not yours to release, and
   another number after every change. One thread. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_game_profile_offer(
    const char* text, uint32_t length, uint64_t by, const char* source, LiberaRuntimeProfileHandle* outProfile,
    char* message, uint32_t messageCapacity);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_game_profile_gone(uint64_t by);
/* The limit for a tier (0 Low … 4 Cinematic): *outFound = 0 when the profile leaves it at the built-in default. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_limit(
    LiberaRuntimeProfileHandle profile, uint32_t limit, uint8_t tier, uint64_t* outValue, uint8_t* outFound);
/* *outFound = 0 when the profile names no default tier. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_default_tier(
    LiberaRuntimeProfileHandle profile, uint8_t* outTier, uint8_t* outFound);
/* The profile name, NUL-terminated; *outBytes = length without the NUL (the needed capacity is bytes + 1). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_name(
    LiberaRuntimeProfileHandle profile, char* buffer, uint32_t capacity, uint32_t* outBytes);
/* Warnings (unknown sections or keys), one per line, NUL-terminated; *outBytes as for the name. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_runtime_profile_warnings(
    LiberaRuntimeProfileHandle profile, char* buffer, uint32_t capacity, uint32_t* outBytes);

/* #139: package metadata for C ABI hosts, read by the Core loader (no second header parser in the engine).
   structSize is the first field: set it to sizeof(LiberaPackageInfo) before the call. Core fills only the fields that
   fit in structSize, so a host built against an older, shorter struct keeps working when fields are added at the end. */
enum {
    LIBERA_PACKAGE_AUTO_DESTROY_WHEN_IDLE = 1u << 0,
    LIBERA_PACKAGE_HAS_DEFERRED_SIGNALS = 1u << 1,
    LIBERA_PACKAGE_HAS_ON_START = 1u << 2,
    LIBERA_PACKAGE_HAS_ON_DESTROY = 1u << 3,
    /* The root keeps itself alive while its particle emission can continue, so AutoDestroyWhenIdle does not end it
       at once. A host accepts AutoDestroyWhenIdle with GPU work at the root only with this or the next flag. */
    LIBERA_PACKAGE_ROOT_EMISSION_KEEP_ALIVE = 1u << 4,
    /* #290: every GPU particle system at the root has a known longest lifetime, so Finish and AutoDestroyWhenIdle
       keep the root until the last of them can have died. Clear: no GPU work at the root, or some without a bound. */
    LIBERA_PACKAGE_ROOT_GPU_LIFETIME_KNOWN = 1u << 5
};
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaPackageInfo {
    uint32_t structSize;
    uint32_t packageVersion;
    uint32_t templateCount;    /* child templates (the root is not counted) */
    uint32_t gameIoPortCount;  /* root Game I/O ports; names via libera_spawnable_host_copy_game_io_port_name */
    uint32_t flags;            /* LIBERA_PACKAGE_* */
    uint32_t targetEngineLength;
    /* The engine id the package was exported for (#97: "Unreal", "Unity", "Godot" or an engine definition's id),
       UTF-8, NUL-terminated; empty when the package is not engine-specific. A host refuses a package for another
       engine. */
    char targetEngine[68];
    /* #141: the saved editor asset the package was exported from (big-endian GUID bytes); all zero when it carries
       none. Asset overrides are keyed by it (liberafx/Package.h). */
    uint8_t assetId[16];
    /* #203: entries in the package's dependency table (libera_package_read_dependency); 0 when it carries none. */
    uint32_t dependencyCount;
    /* #215: the package's soft Point Set libraries, and how many of them are not registered (libera_library_register)
       right now. An instance of a package with missing libraries does not start: its creation returns
       LIBERA_NOT_READY, so the host loads the libraries first and creates the instance once missingLibraryCount is 0. */
    uint32_t softLibraryCount;
    uint32_t missingLibraryCount;
} LiberaPackageInfo;

/* #203 (docs/design/dependency-graph.md §7): one entry of a package's dependency table. structSize first, as above. */
enum {
    LIBERA_PACKAGE_DEPENDENCY_EMBEDDED_EFFECT = 1,
    LIBERA_PACKAGE_DEPENDENCY_RESOURCE = 2,
    LIBERA_PACKAGE_DEPENDENCY_READ = 3,
    LIBERA_PACKAGE_DEPENDENCY_PUBLISH = 4,
    /* #215/#227: a library asset (category 0 Sprite Animation, 5 Point Set); a hard one is inside the package. */
    LIBERA_PACKAGE_DEPENDENCY_LIBRARY = 5
};
enum { LIBERA_DEPENDENCY_HARD = 0, LIBERA_DEPENDENCY_SOFT = 1, LIBERA_DEPENDENCY_COPY = 2 };
enum {
    LIBERA_DEPENDENCY_CHANNEL_NONE = 0,
    LIBERA_DEPENDENCY_CHANNEL_PARTICLES = 1,
    LIBERA_DEPENDENCY_CHANNEL_FIELDS = 2,
    LIBERA_DEPENDENCY_CHANNEL_FLUIDS = 3,
    LIBERA_DEPENDENCY_CHANNEL_GAME = 4,
    LIBERA_DEPENDENCY_CHANNEL_POINTS = 5 /* #201 shared Point Sets */
};
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaPackageDependency {
    uint32_t structSize;
    uint8_t kind;      /* LIBERA_PACKAGE_DEPENDENCY_* */
    uint8_t strength;  /* LIBERA_DEPENDENCY_HARD / SOFT / COPY */
    uint8_t category;  /* LIBERA_DEPENDENCY_CHANNEL_* (reads and publishes) */
    uint8_t reserved;
    uint8_t id[16];    /* asset or resource id, big-endian GUID bytes; all zero for a channel or a path fallback */
    uint32_t nameLength;
    char name[516];    /* UTF-8, NUL-terminated: a channel's tag, a reference's display name (at most 512 bytes) */
} LiberaPackageDependency;

/* The questions about a package below find what Core has read already while somebody holds its plan (libera_effect_plan_hold) or plays it. Without,
   each call reads the whole package. How many packages this process has read so far, for a test of that: */
LIBERA_INTEROP_API uint64_t LIBERA_INTEROP_CALL libera_package_readings(void);

/* Reads an LFXP package's metadata. LIBERA_INVALID_BINARY / LIBERA_UNSUPPORTED_BINARY when the package does not load;
   LIBERA_INVALID_ARGUMENT for null pointers or a structSize smaller than the first field. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_read_info(
    const uint8_t* bytes, uint64_t byteCount, LiberaPackageInfo* outInfo);

/* Whether a game project may import the package (#647): it loads, it was exported for engine ("Unity", or your engine definition's id), and
   every scope reads. Otherwise *outBytes is the length of the reason without its NUL, and text receives it, NUL-terminated and cut to capacity. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_may_be_imported(
    const uint8_t* bytes, uint64_t byteCount, const char* engine, char* text, uint32_t capacity, uint32_t* outBytes);
/* Why LIBERA_PACKAGE_AUTO_DESTROY_WHEN_IDLE cannot end an effect with GPU work at the root without one of the two flags after it. */
LIBERA_INTEROP_API const char* LIBERA_INTEROP_CALL libera_package_no_longest_lifetime(void);

/* #416 (docs/design/game-seed.md): where the seed of a play comes from when the placed effect sets none. Read from the
   package's first 24 bytes, so an engine asks at the Play call. *outTakesShared: the play takes exactly one seed from the
   game's shared source (libera_random_play_seed), which goes to libera_spawnable_host_set_shared_seed, and with LIBERA_SEED_SHARED to
   set_seed as well; 0: it takes none.
   *outTakesTrulyRandom: the same for the truly random source; that number goes to libera_spawnable_host_set_truly_random_seed, and
   with LIBERA_SEED_TRULY_RANDOM to set_seed as well. LIBERA_INVALID_BINARY when it is no package. */
enum {
    LIBERA_SEED_FIXED = 0,       /* the effect's own number: do not set a seed */
    LIBERA_SEED_SHARED = 1,      /* the seed taken from the shared source */
    LIBERA_SEED_TRULY_RANDOM = 2 /* a seed that no other start of the game gives again */
};
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_seed_source(
    const uint8_t* bytes, uint64_t byteCount, uint32_t* outSource, uint8_t* outTakesShared, uint8_t* outTakesTrulyRandom);

/* #203: entry index (0 .. dependencyCount-1) of the package's dependency table. LIBERA_INVALID_ARGUMENT for null
   pointers, a structSize smaller than the first field or an index past the table. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_read_dependency(
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, LiberaPackageDependency* outDependency);

/* #424: root Game I/O port index (0 .. gameIoPortCount-1) of a package, read without a host: what an engine's editor shows of
   an effect that does not play. structSize first, as above. */
enum {
    LIBERA_GAME_IO_PORT_COLOR = 1u << 0,
    LIBERA_GAME_IO_PORT_BOOL = 1u << 1,         /* a number that is 0 or 1 */
    LIBERA_GAME_IO_PORT_WORLD = 1u << 2,        /* a place in the world */
    LIBERA_GAME_IO_PORT_SIGNAL_VALUE = 1u << 3, /* the value of the Signal of this name, right before it */
    /* An Input Property that a placed effect can give a value of its own (libera_spawnable_host_set_start_game_property): no
       global, none the engine fills in, no World Position and no Matrix. */
    LIBERA_GAME_IO_PORT_SETTABLE = 1u << 4
};
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaPackageGameIoPort {
    uint32_t structSize;
    uint8_t kind;  /* 0 Input Property, 1 Input Signal, 2 Output Property, 3 Output Signal, 4 Owner Matrix, 5 Post Process */
    uint8_t width; /* 1, 2, 3, 4 or 16; 0 for a Signal */
    uint8_t flags; /* LIBERA_GAME_IO_PORT_* */
    uint8_t reserved;
    double initial[16]; /* an Input Property's Initial value (a World Position: counted from the effect's place) */
    uint32_t nameLength;
    char name[132]; /* UTF-8, NUL-terminated, at most 128 bytes */
} LiberaPackageGameIoPort;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_read_game_io_port(
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, LiberaPackageGameIoPort* outPort);

/* #391 (docs/design/target-renderers.md, section 6): what a package needs of an engine's renderer, for the check at an import. renderer:
   its id as libera_spawnable_host_set_renderer takes it; what is off at the Feature Level the package gives it does not count. NULL or empty:
   all counts. */
#define LIBERA_PACKAGE_NEEDS_GPU_PARTICLES 1u
#define LIBERA_PACKAGE_NEEDS_FLUIDS 2u
#define LIBERA_PACKAGE_NEEDS_MOVING_TEXTURES 4u /* a Procedural Texture that changes while the effect plays */
#define LIBERA_PACKAGE_NEEDS_DEPTH_FADE 8u
#define LIBERA_PACKAGE_NEEDS_DECALS 16u
#define LIBERA_PACKAGE_NEEDS_POST_PROCESS 32u
#define LIBERA_PACKAGE_NEEDS_RENDER_TARGETS 64u
#define LIBERA_PACKAGE_NEEDS_SCENE_DEPTH 128u /* particles that collide with what the camera sees */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_read_needs(
    const uint8_t* bytes, uint64_t byteCount, const char* renderer, uint32_t* outNeeds);

/* #215/#244 (docs/design/shared-libraries.md §5.3): a soft Point Set library file (.lfxpts): one Point Set Output of a
   library. structSize first, as above. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLibraryInfo {
    uint32_t structSize;
    uint8_t kind;      /* 2: Point Set */
    uint8_t pointKind; /* 1: points (a mesh, lines or frozen points), 2: a curve */
    uint8_t reserved[2];
    uint8_t id[16];    /* the library asset id, big-endian GUID bytes (the dependency table's id) */
    uint8_t key[16];   /* the content key a package names once the file is bound to its slot */
    uint64_t revision;
    uint32_t nameLength;
    char name[1028];   /* UTF-8, NUL-terminated (at most 1024 bytes) */
    uint32_t outputLength;
    char output[1028]; /* the Point Set Output the file holds, UTF-8, NUL-terminated */
} LiberaLibraryInfo;

/* #244: one soft library slot of a package (index 0 .. softLibraryCount-1): what the effect reads and the library it
   was built with. Any .lfxpts file with the same output and pointKind can be bound to it. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLibrarySlot {
    uint32_t structSize;
    uint8_t pointKind; /* 1: points, 2: a curve */
    uint8_t reserved[3];
    uint8_t id[16];    /* the library it was built with */
    uint8_t key[16];   /* the content key the package names now */
    uint32_t nameLength;
    char name[1028];   /* the library's name, UTF-8, NUL-terminated */
    uint32_t outputLength;
    char output[1028]; /* the Point Set Output it reads */
} LiberaLibrarySlot;

/* LIBERA_INVALID_ARGUMENT for null pointers, a structSize smaller than the first field or an index past the slots. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_read_library_slot(
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, LiberaLibrarySlot* outSlot);

/* Why a library file does not fit a slot. OTHER_ATTRIBUTES: the file lacks an attribute column the effect reads, or
   gives it another type (extra columns are fine). */
enum {
    LIBERA_LIBRARY_FITS = 0, LIBERA_LIBRARY_OTHER_OUTPUT = 1, LIBERA_LIBRARY_OTHER_POINT_KIND = 2,
    LIBERA_LIBRARY_NOT_A_LIBRARY = 3, LIBERA_LIBRARY_OTHER_ATTRIBUTES = 4
};

/* #244: an attribute column of a slot (shared-libraries.md §5.4): the one a file lacks or types otherwise. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLibraryColumn {
    uint32_t structSize;
    uint8_t width;     /* 1..4 float lanes (Float .. Float4) the effect reads */
    uint8_t reserved[3];
    uint32_t nameLength;
    char name[68];     /* ASCII, NUL-terminated (at most 64 bytes) */
} LiberaLibraryColumn;

/* #244: writes the package with slot `index` bound to the library file into out (exactly byteCount bytes; out may not
   overlap bytes): the package then names the file's content key, so it plays once that file is registered. outFit (may be
   null) receives LIBERA_LIBRARY_*, and outColumn (may be null; structSize first) the slot's column for
   LIBERA_LIBRARY_OTHER_ATTRIBUTES; LIBERA_INVALID_ARGUMENT when the file does not fit, an index past the slots or a
   capacity below byteCount. Binding is not searching: the engine passes the file the user (or a .lfxbundle) chose.
   #581: library null and libraryByteCount 0 bind the slot to an empty Point Set: for a library that the engine cannot
   load. The effect plays without those points; nothing has to be registered, and the engine warns. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_bind_library(
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, const uint8_t* library, uint64_t libraryByteCount,
    uint8_t out[], uint64_t outCapacity, uint32_t* outFit, LiberaLibraryColumn* outColumn);

/* #244 (docs/design/shared-libraries.md §5.4): one file of a .lfxbundle: the effect (kind 1, entry 0) or a soft library
   (kind 2) for the effect's slot. offset/byteCount locate the file's bytes inside the bundle. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaBundleEntry {
    uint32_t structSize;
    uint8_t kind;      /* 1: the effect (.lfxp), 2: a Point Set library (.lfxpts) */
    uint8_t reserved[3];
    uint32_t slot;     /* the effect's soft library slot; 0xFFFFFFFF for the effect */
    uint32_t nameLength;
    char name[1028];   /* the file name, UTF-8, NUL-terminated, no folders */
    uint64_t offset;
    uint64_t byteCount;
} LiberaBundleEntry;

/* entryCount receives the bundle's file count. LIBERA_INVALID_BINARY when it is not a valid .lfxbundle. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_bundle_read_info(
    const uint8_t* bytes, uint64_t byteCount, uint32_t* outEntryCount);
/* Entry index (0 .. entryCount-1). LIBERA_INVALID_ARGUMENT for an index past the entries. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_bundle_read_entry(
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, LiberaBundleEntry* outEntry);

/* Reads a library file's header. LIBERA_INVALID_BINARY when it is not a valid library file. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_library_read_info(
    const uint8_t* bytes, uint64_t byteCount, LiberaLibraryInfo* outInfo);
/* Registers a library file's content with the process (counted: unregister once per register). key (16 bytes, may be
   null) receives its content key. Instances whose packages name it can start from then on. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_library_register(
    const uint8_t* bytes, uint64_t byteCount, uint8_t key[16]);
/* Undoes one registration. Running instances keep the content they built from; new instances need it again.
   LIBERA_INVALID_ARGUMENT when the key is not registered. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_library_unregister(const uint8_t* key);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_PACKAGE_H */
