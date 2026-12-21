#ifndef LIBERAFX_INTEROP_ASSET_OVERRIDES_H
#define LIBERAFX_INTEROP_ASSET_OVERRIDES_H

/* #141 Tune while playing through the C ABI: the C view of liberafx/host/LbAssetOverrides.h.

   The editor transfers an effect asset over the Live Game link (libera_live_game_endpoint_pump registers it); the
   process keeps it as an override of that asset until it exits or the editor revokes it. Engine glue, development
   builds only:
     1. Where the engine creates a host from its effect asset's package bytes, call
        libera_asset_override_copy_for_package with those bytes first. LIBERA_OK: create the host from the copied
        override bytes instead. LIBERA_NODE_NOT_FOUND: no override, use the asset's own bytes. Hosts already running
        are never changed.
     2. Answer LiberaLiveGameEngine.hasAsset so a transfer that references a material, mesh or texture the game
        project lacks is refused.
     3. Show that overrides are active while libera_asset_override_count reports any (an on-screen or log marker),
        and log when the revision changes.
   Shipping builds should not call step 1.

   Every function is thread-safe (one registry lock, never held while calling back into the engine). Copies out
   follow the usual rule: destination NULL / capacity 0 queries the byte count; a short buffer returns
   LIBERA_INSUFFICIENT_WORK with *outByteCount set and writes nothing. */

#include "liberafx/LbInterop.h"

#ifdef __cplusplus
extern "C" {
#endif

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
    uint64_t packageByteCount, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);
/* The same by asset identity (16 bytes, e.g. LiberaPackageInfo.assetId). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_asset_override_copy(const uint8_t* assetId,
    uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);
/* Registers an override directly (the endpoint does this for editor transfers): the package checks of
   liberafx/host/LbAssetOverrides.h, with hasAsset (may be NULL) asked for each engine asset it references.
   engine: the game's engine id. On failure the reason is copied to error (same copy rule; 512 bytes suffice) and
   nothing changes. LIBERA_NODE_NOT_FOUND: a referenced engine asset is missing; LIBERA_QUEUE_REJECTED: limits. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_asset_override_register(const uint8_t* package,
    uint64_t byteCount, const uint8_t* engine, uint64_t engineLength, const uint8_t* label, uint64_t labelLength,
    uint32_t(LIBERA_INTEROP_CALL* hasAsset)(void* user, uint32_t kind, const uint8_t* path, uint64_t pathLength),
    void* user, uint8_t* outAssetId, uint8_t* error, uint64_t errorCapacity, uint64_t* outErrorBytes);
/* LIBERA_NODE_NOT_FOUND when the asset has no override. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_asset_override_revoke(const uint8_t* assetId);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_asset_override_revoke_all(uint32_t* outRemoved);
/* The overrides by index (0 .. count-1 of a snapshot taken by index 0), and each one's label. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_asset_override_info(uint32_t index,
    LiberaAssetOverrideInfo* out, uint8_t* label, uint64_t labelCapacity, uint64_t* outLabelBytes);

/* A copy of a package carrying assetId (16 bytes; all zero removes it), for tools and tests that stamp packages. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_with_asset_id(const uint8_t* package,
    uint64_t byteCount, const uint8_t* assetId, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount);
/* The engine assets a package references: count, then each kind and path (copy rule) by index. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_engine_asset_count(const uint8_t* package,
    uint64_t byteCount, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_package_engine_asset(const uint8_t* package,
    uint64_t byteCount, uint32_t index, uint32_t* outKind, uint8_t* path, uint64_t capacity, uint64_t* outByteCount);

#ifdef __cplusplus
}
#endif

#endif
