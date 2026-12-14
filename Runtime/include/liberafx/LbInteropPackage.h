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
} LiberaPackageInfo;

/* Reads an LFXP package's metadata. LIBERA_INVALID_BINARY / LIBERA_UNSUPPORTED_BINARY when the package does not load;
   LIBERA_INVALID_ARGUMENT for null pointers or a structSize smaller than the first field. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_read_info(
    const uint8_t* bytes, uint64_t byteCount, LiberaPackageInfo* info);

#ifdef __cplusplus
}
#endif
#endif
