#ifndef LIBERAFX_INTEROP_PACKAGE_H
#define LIBERAFX_INTEROP_PACKAGE_H

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

/* #139: package metadata for C ABI hosts, read by the Core loader (no second header parser in the engine).
   structSize is the first field: set it to sizeof(LiberaPackageInfo) before the call. Core fills only the fields that
   fit in structSize, so a host built against an older, shorter struct keeps working when fields are added at the end. */
enum {
    LIBERA_PACKAGE_AUTO_DESTROY_WHEN_IDLE = 1u << 0,
    LIBERA_PACKAGE_HAS_DEFERRED_SIGNALS = 1u << 1,
    LIBERA_PACKAGE_HAS_ON_START = 1u << 2,
    LIBERA_PACKAGE_HAS_ON_DESTROY = 1u << 3,
    /* The root keeps itself alive while its particle emission can continue, so AutoDestroyWhenIdle does not end it
       at once. A host that cannot drain root GPU particles on its own accepts AutoDestroyWhenIdle only with this. */
    LIBERA_PACKAGE_ROOT_EMISSION_KEEP_ALIVE = 1u << 4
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
       none. Asset overrides are keyed by it (liberafx/LbInteropAssetOverrides.h). */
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

/* Reads an LFXP package's metadata. LIBERA_INVALID_BINARY / LIBERA_UNSUPPORTED_BINARY when the package does not load;
   LIBERA_INVALID_ARGUMENT for null pointers or a structSize smaller than the first field. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_read_info(
    const uint8_t* bytes, uint64_t byteCount, LiberaPackageInfo* info);

/* #203: entry index (0 .. dependencyCount-1) of the package's dependency table. LIBERA_INVALID_ARGUMENT for null
   pointers, a structSize smaller than the first field or an index past the table. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_read_dependency(
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, LiberaPackageDependency* dependency);

/* #215 (docs/design/shared-libraries.md §5.3): a soft Point Set library file (.lfxlib). structSize first, as above. */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaLibraryInfo {
    uint32_t structSize;
    uint8_t kind;      /* 2: Point Set */
    uint8_t reserved[3];
    uint8_t id[16];    /* the library asset id, big-endian GUID bytes (the dependency table's id) */
    uint8_t key[16];   /* the content key the effects' packages name */
    uint64_t revision;
    uint32_t nameLength;
    char name[1028];   /* UTF-8, NUL-terminated (at most 1024 bytes) */
} LiberaLibraryInfo;

/* Reads a library file's header. LIBERA_INVALID_BINARY when it is not a valid library file. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_library_read_info(
    const uint8_t* bytes, uint64_t byteCount, LiberaLibraryInfo* info);
/* Registers a library file's content with the process (counted: unregister once per register). key (16 bytes, may be
   null) receives its content key. Instances whose packages name it can start from then on. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_library_register(
    const uint8_t* bytes, uint64_t byteCount, uint8_t* key);
/* Undoes one registration. Running instances keep the content they built from; new instances need it again.
   LIBERA_INVALID_ARGUMENT when the key is not registered. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_library_unregister(const uint8_t* key);

#ifdef __cplusplus
}
#endif
#endif
