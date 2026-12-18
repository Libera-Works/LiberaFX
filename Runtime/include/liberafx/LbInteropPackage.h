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
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, LiberaLibrarySlot* slot);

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
   overlap bytes): the package then names the file's content key, so it plays once that file is registered. fit (may be
   null) receives LIBERA_LIBRARY_*, and column (may be null; structSize first) the slot's column for
   LIBERA_LIBRARY_OTHER_ATTRIBUTES; LIBERA_INVALID_ARGUMENT when the file does not fit, an index past the slots or a
   capacity below byteCount. Binding is not searching: the engine passes the file the user (or a .lfxbundle) chose. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_bind_library(
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, const uint8_t* library, uint64_t libraryByteCount,
    uint8_t* out, uint64_t outCapacity, uint32_t* fit, LiberaLibraryColumn* column);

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
    const uint8_t* bytes, uint64_t byteCount, uint32_t* entryCount);
/* Entry index (0 .. entryCount-1). LIBERA_INVALID_ARGUMENT for an index past the entries. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_bundle_read_entry(
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, LiberaBundleEntry* entry);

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
