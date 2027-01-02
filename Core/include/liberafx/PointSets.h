#ifndef LIBERAFX_POINT_SETS_H
#define LIBERAFX_POINT_SETS_H

/* LIBERA FX C interface: Point Sets: meshes, curves, points, shared points and GPU point sets. */

#include "liberafx/Base.h"
#include "liberafx/Math.h"
#include "liberafx/renderer/Procedural.h"
#include "liberafx/Gpu.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host ABI records keep this packing whatever the includer uses (see Base.h). */
#pragma pack(push, 8)
/* #201 Shared Point Sets (docs/design/shared-point-sets.md), on the world's owner thread between advances. The next
   advance hands every effect that reads `name` (asset-rooted, '/'-separated, at most 512 bytes) the points of all its
   publishers. positions: count x 3 doubles in the basis' host coordinates; ids: a stable id a point, unique within the
   call; attributeNames: their names; values: count x attributeCount x 4 floats, in the host's
   axes and units like the positions: a reading effect gets Normal, Velocity, Rotation (a quaternion x, y, z, w) and
   Radius converted with this basis (#367), any other name as given. The reserved name "Alive"
   may be added to them: a point whose value is 0 is absent now, but keeps its place (its last position, Alive 0), so the
   points after it do not move up. count 0 removes the publisher from the name. LIBERA_INVALID_VALUE_TYPE: the attribute names do not match the name's schema; the
   publisher is kept but not merged and counted in the stats. remove_publisher removes it from every name.
   set_schema fixes a name's attribute names (explicit 1) or hands them back to the first publisher (explicit 0). */
typedef struct LIBERA_INTEROP_ALIGN(8) LiberaSharedPointStats {
    uint32_t structSize;
    uint32_t explicitSchema;
    uint64_t publishers, points, rejectedPublishers, droppedPoints, missingAttributes, readers;
} LiberaSharedPointStats;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_shared_points(
    LiberaEffectWorldHandle world, uint64_t publisher, const char* name, const double* positions, const uint64_t* ids,
    uint32_t count, const char* const* attributeNames, uint32_t attributeCount, const float* values,
    const LiberaCoordinateBasis* basis);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_remove_shared_point_publisher(
    LiberaEffectWorldHandle world, uint64_t publisher);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_shared_point_schema(
    LiberaEffectWorldHandle world, const char* name, const char* const* attributeNames, uint32_t attributeCount,
    uint32_t explicitSchema);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_shared_point_stats(
    LiberaEffectWorldHandle world, const char* name, LiberaSharedPointStats* outStats);
/* #203 stage C: dangling reads, the shared names effects read at the last advance that no accepted publisher fills,
   in name order. count: how many; read: entry index copied into name (UTF-8, NUL-ended, truncated to capacity - 1
   bytes), *outLength the full byte length. Engines warn when a name stays dangling (nothing publishes what an effect
   reads). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_dangling_shared_reads(
    LiberaEffectWorldHandle world, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_dangling_shared_read(
    LiberaEffectWorldHandle world, uint32_t index, char* name, uint32_t capacity, uint32_t* outLength);
/* #110 Point Set freeze (editor bake): the root effect's Point Set `index` (package order) as built now, 12 floats a
   point (position 3, normal 3, colour 4, uv0 2; effect space) and its primitives (*outPrimitive 0 points, 1 lines as index
   pairs, 2 triangles as triples). outPointFloats, outIndexCount and outPrimitive are always set; LIBERA_INSUFFICIENT_WORK when a
   buffer is null or too small (nothing written). Curve sets are refused (LIBERA_INVALID_ARGUMENT). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_freeze(
    LiberaSpawnableHostHandle host, uint32_t index, float points[], uint64_t pointCapacity, uint64_t* outPointFloats,
    uint32_t indices[], uint64_t indexCapacity, uint64_t* outIndexCount, uint32_t* outPrimitive);
/* #513 (docs/design/shape-fields.md) the same of set `index` of a Point Set table ("LFPS", as in a package) at time 0, without an
   effect, for tools that make a hit shape of it. Only for sets that stand still. A curve gives its arc-length steps as lines; then only
   the positions of the points are filled. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_point_set_table_read(
    const uint8_t* table, uint64_t tableBytes, uint32_t index, float points[], uint64_t pointCapacity, uint64_t* outPointFloats,
    uint32_t indices[], uint64_t indexCapacity, uint64_t* outIndexCount, uint32_t* outPrimitive);
/* Field topology (W4): what Field `field` (index in the scope's Field table;
   it must remember) holds now, in capture order: id = capture order,
   effect-space position, white, size 1. written < capacity ends the read.
   A zero container UUID and instanceId=0 select the root effect. */
/* #103 Engine Mesh Point Sets. point_set_mesh_identities writes the asset identities the
   package's Point Sets need and have no mesh for yet as NUL-terminated UTF-8 strings one after another (outBytes = the
   total size, count = how many); with too small a capacity it writes nothing and returns
   LIBERA_INSUFFICIENT_WORK with outBytes and outCount set. set_point_set_mesh supplies one mesh in
   host space (the mesh's units and axes; the host's coordinate basis converts it; triangles as
   index triples); vertexCount 0 clears it.
   Vertices are LiberaProceduralModelVertex (Renderer.h): 18 floats each. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_mesh_identities(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* outBytes, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh(
    LiberaSpawnableHostHandle host, const char* identity, const struct LiberaProceduralModelVertex* vertices, uint32_t vertexCount,
    const uint32_t* indices, uint32_t indexCount);
/* #192: why a Point Set of this host is empty, or which Field is too large to linger, for the engine's log: the next text (UTF-8, no NUL), once. bytes 0: none.
   With too small a capacity the text stays and the answer is LIBERA_INSUFFICIENT_WORK with bytes set. Read after each advance. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_message(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* outBytes);
/* #581: a mesh or texture that the game does not have is left out: its Point Set is empty (of a texture: reads 0), the effect
   plays, and point_set_message names both once. Ask this before each step: *outNow is 1, at most twice a second, while one is
   missing. Then ask the identities again and give what has come in the meantime. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_take_point_set_assets_turn(
    LiberaSpawnableHostHandle host, uint32_t* outNow);
/* #102 Engine Textures read by Point Texture (docs/design/morph-colors.md). point_set_texture_identities lists the asset
   identities the package's Point Attributes read and have no texture for yet (buffer rules as point_set_mesh_identities). set_point_set_texture sends
   one texture once: width x height RGBA8 texels (4 bytes each, no row padding), row 0 at UV v = 0 of the engine's own
   meshes; srgb 1 when R, G and B are sRGB-encoded (read back as linear). At most 2048 a side; width or height 0
   clears it. The sets that read it are coloured again at the next step. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_texture_identities(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* outBytes, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_texture(
    LiberaSpawnableHostHandle host, const char* identity, uint32_t width, uint32_t height, const uint8_t* rgba, uint32_t srgb);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_point_set_curve_preview(
    const float* knots, uint32_t count, uint32_t type, uint32_t closed, float samples[], uint32_t capacity, uint32_t* outFloats);
/* The handles with which a Bezier curve goes where the Catmull-Rom curve (type 1) through these knots goes: arrive and leave are written into
   the knots, 16 floats each; the ends of an open curve keep their outer one. The only place that knows the smooth curve's rule is Core. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_point_set_curve_handles(float knots[], uint32_t count, uint32_t closed);
/* #651 what a Fill makes of the lines of a curve set, for the editor. knots: 16 floats each; stripKnots and stripFlags (LIBERA_FILL_STRIP_*): one a line;
   type: 0 Bezier, 1 Catmull-Rom; distance 0: no points inside. outResult: what is wrong (LIBERA_FILL_*), lines that are joined by a straight
   edge, lines inside the surface that make no hole, points, triangles. */
#define LIBERA_FILL_OK 0u
#define LIBERA_FILL_NOT_CURVES 1u
#define LIBERA_FILL_NOT_FINITE 2u
#define LIBERA_FILL_TOO_MANY 3u
#define LIBERA_FILL_NO_SURFACE 4u
/* STRIP_PART: a part begins with this line, as a letter; each part is filled alone. Either the first line of a set has it or none. */
#define LIBERA_FILL_STRIP_CLOSED 1u
#define LIBERA_FILL_STRIP_PART 2u
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_point_set_fill_preview(
    const float* knots, uint32_t count, const uint32_t* stripKnots, const uint8_t* stripFlags, uint32_t strips,
    uint32_t type, uint32_t everyInnerLine, float precision, float distance, uint32_t outResult[5]);
/* #106 Point Attributes preview (editor viewer; no host): runs an LFPA rule (the compiled per-point graph) over count
   Core vertices (18 floats each: position 3, normal 3, tangent 4, uv0 2, uv1 2, color 4) and writes count RGBA colours,
   as the runtime does when it builds the Point Set. normals (may be null) gets 3 floats a point: the Normals that the rule writes,
   or the points' own. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_point_set_attributes_preview(
    const uint8_t* rule, uint32_t ruleBytes, const float* vertices, uint32_t count, float colors[], float normals[]);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_skinned_mesh_identities(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* outBytes, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_skin(
    LiberaSpawnableHostHandle host, const char* identity, const uint16_t* bones, const float* weights, uint32_t vertexCount,
    uint32_t boneCount, const char* boneNames, uint32_t boneNamesBytes);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_pose(
    LiberaSpawnableHostHandle host, const char* identity, const float* matrices, uint32_t boneCount);
/* #101 material sections, after set_point_set_mesh: section k covers triangles [first[k], first[k + 1]) (first[0] = 0,
   sub-meshes in order); names (may be null): sectionCount UTF-8 names, each ending in '\0', namesBytes in all. They
   select parts of the mesh in Point Set Weight (Sections). A new mesh clears them. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_sections(
    LiberaSpawnableHostHandle host, const char* identity, const uint32_t* first, uint32_t sectionCount,
    const char* names, uint32_t namesBytes);
/* Morphs (blend shapes / morph targets, <= 256): set_point_set_mesh_morphs once after the mesh, morphCount blocks
   of vertexCount * 6 floats (position delta, normal delta; host space); set_point_set_mesh_morph_weights gives a
   weight a morph whenever they change. Reads add sum(weight * delta) before skinning. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_morphs(
    LiberaSpawnableHostHandle host, const char* identity, const float* deltas, uint32_t vertexCount, uint32_t morphCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_morph_weights(
    LiberaSpawnableHostHandle host, const char* identity, const float* weights, uint32_t morphCount);
/* #105 Engine Splines. point_set_curve_slots writes the Engine Spline slot names the package's Point Sets need
   (NUL-terminated UTF-8, one after another; buffer rules as point_set_mesh_identities) and, when maxima is not null,
   each slot's most splines into maxima[0..count). set_point_set_curve supplies spline `index` (0 to most - 1) of a
   slot: count knots of 16 floats (position 3, arrive 3, leave 3 as offsets from the knot, up 3 (zero: free), roll in
   radians, scale 3) in host space; type 0 Bezier, 1 Catmull-Rom; count 0 clears it. Resend whenever it changes.
   External Points: point_set_point_slots lists their slots (same buffer rules); set_point_set_points supplies a slot's
   points as LiberaProceduralModelVertex in host space (no triangles); count 0 clears it. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_curve_slots(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t maxima[], uint32_t maximaCapacity,
    uint32_t* outBytes, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_curve(
    LiberaSpawnableHostHandle host, const char* slot, uint32_t index, uint32_t type, uint32_t closed, const float* knots, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_point_slots(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* outBytes, uint32_t* outCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_points(
    LiberaSpawnableHostHandle host, const char* slot, const struct LiberaProceduralModelVertex* vertices, uint32_t count);
/* #165 the Point Sets that read bones and sockets by slot: buffer gets the slot and the list that the package brings, each
   NUL-terminated UTF-8, for one slot after the other (count: slots; buffer rules as point_set_mesh_identities). The list
   counts while the placed effect says nothing about the slot: give it to set_point_set_bones. It may be empty. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_bone_slots(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* outBytes, uint32_t* outCount);
/* #165 bones and sockets in an External Points slot (docs/design/bones.md). set_point_set_bones, when the list or the
   skeleton changes: list is names with commas ('*' stands for any letters); names are the skeleton's bones and sockets,
   UTF-8, each ending in '\0', namesBytes in all. bones (256 entries) receives one entry a point: the index of its name, or
   0xffffffff when it is missing; *outCount the number of points. message (may be null) receives messageCapacity bytes at
   most, '\0' included, of what the user should know, a line each, and each only once a slot. set_point_set_bone_pose, before
   each step: count row-major 3x4 matrices, one a point, bone to owner, in host space (a missing bone's is not read).
   point_set_bone_turns, after set_point_set_bones: *outWanted is 1 when a Point Set of the slot reads how far its bones have
   turned since the rest pose. Then bones and rest are needed too, else they may be null: the matrices of the bone that each
   point hangs on (for a bone its own), now and in the rest pose of the skeleton, count of each, also to the owner. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_bones(
    LiberaSpawnableHostHandle host, const char* slot, const char* list, const char* names, uint32_t namesBytes,
    uint32_t bones[], uint32_t* outCount, char* message, uint32_t messageCapacity);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_bone_turns(
    LiberaSpawnableHostHandle host, const char* slot, uint32_t* outWanted);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_bone_pose(
    LiberaSpawnableHostHandle host, const char* slot, const float* matrices, uint32_t count, const float* bones, const float* rest);
/* #593: the calls that a game makes in every frame, by the number of the name (libera_shared_name). They take no lock. 0, no
   name: nothing happens. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_shared_points_by_id(
    LiberaEffectWorldHandle world, uint64_t publisher, uint64_t name, const double* positions, const uint64_t* ids,
    uint32_t count, const uint64_t* attributes, uint32_t attributeCount, const float* values,
    const LiberaCoordinateBasis* basis);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_pose_by_id(
    LiberaSpawnableHostHandle host, uint64_t identity, const float* matrices, uint32_t boneCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_morph_weights_by_id(
    LiberaSpawnableHostHandle host, uint64_t identity, const float* weights, uint32_t morphCount);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_curve_by_id(
    LiberaSpawnableHostHandle host, uint64_t slot, uint32_t index, uint32_t type, uint32_t closed, const float* knots, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_points_by_id(
    LiberaSpawnableHostHandle host, uint64_t slot, const struct LiberaProceduralModelVertex* vertices, uint32_t count);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_bone_turns_by_id(
    LiberaSpawnableHostHandle host, uint64_t slot, uint32_t* outWanted);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_bone_pose_by_id(
    LiberaSpawnableHostHandle host, uint64_t slot, const float* matrices, uint32_t count, const float* bones, const float* rest);
/* #140 GPU particles and GPU topologies as Point Set sources (docs/design/gpu-point-set-sources.md). gpu_point_set_read_back
   sets *outWanted to 1 when a CPU reader of the scope reads Point Set `set` (a GPU source): only then the engine reads its
   snapshot region back. set_gpu_point_set hands over one read-back region (count = gpu_point_set::regionWords words,
   liberafx/engine/PointSets/LbGpuPointSetSource.h); it becomes the set CPU readers see from the next advance. INVALID_ARGUMENT when the
   set is not a GPU source or the region does not match it. A zero container UUID and instanceId=0 select the root
   effect. Owner thread, between advances. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_point_set_read_back(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId, uint32_t set, uint32_t* outWanted);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_gpu_point_set(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId, uint32_t set, const uint32_t* words,
    uint64_t count);
/* #140 reference regions: what GpuPointSetParticles / GpuPointSetTopology write for the same inputs (Core's
   gpu_point_set::publishParticles / publishTopology), so engine tests compare the GPU's region with the CPU's word for word.
   particles: `slots` particles of 64 bytes (every row of the GPU particle layout); topology: GpuTopology's points (12 floats each,
   pointCapacity of them), segment starts (segmentCount) and built point count. out receives regionWords(points,
   primitives) words; *outWords is set to that count (call with out = NULL to size). #175 events (0..3): with event kinds the
   particles are a system's Events buffer (slots = 2 x capacity: Emit Event copies, then deaths). 4 (#193): its broken links
   (slots = 10 x capacity; 8 words a point more for PointA and PointB). */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_point_set_reference_particles(
    const void* particles, uint32_t slots, uint32_t points, uint32_t events, uint32_t out[], uint64_t capacity, uint64_t* outWords);
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_point_set_reference_topology(
    const float* points, uint32_t built, uint32_t pointCapacity, const uint32_t* segments, uint32_t segmentCount,
    uint32_t pointLimit, uint32_t primitiveLimit, uint32_t out[], uint64_t capacity, uint64_t* outWords);

/* #140 a Point Set the program publishes (docs/design/gpu-point-set-sources.md): scope table index `set`, from the
   particles (topology = 0xffffffff) or topology draw `topology` (publish-only); the region's point and primitive
   capacities, the element count the publish kernels walk (slots) and the snapshot's region and scratch words.
   #175 events: Event Points kinds (1 deaths | 2 Emit Event; 0 = the live particles). With events the kernels walk the
   system's Events buffer (2 x capacity particle copies; slots = 2 x capacity) with Source.w = events. */
typedef struct LIBERA_INTEROP_ALIGN(4) LiberaGpuPointSetPublish {
    uint32_t structSize;
    uint32_t set, topology, points, primitives, slots, regionWords, scratchWords, events;
} LiberaGpuPointSetPublish;
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_point_set_publish(
    LiberaGpuPayloadHandle payload, uint32_t program, uint32_t index, LiberaGpuPointSetPublish* outPublish);
/* #399 A Point Set that the water of Fluid 3D `fluid` fills (LiberaGpuFluidInfo.surfaceEventCount of them). outPublish: slots = the particle
   records that a list with LiberaGpuWorkFluid3DSpray (GpuWork.h) writes, one for a block of the grid; topology 0xffffffff, events 0 (the live
   records). outAmount: points a second from a square metre at full strength; outFromSpeed: m/s. outFoam: 1 for foam, 0 for drops. */
LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_gpu_payload_fluid3d_events(
    LiberaGpuPayloadHandle payload, uint32_t fluid, uint32_t index, LiberaGpuPointSetPublish* outPublish, float* outAmount, float* outFromSpeed,
    uint32_t* outFoam);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif

#endif /* LIBERAFX_POINT_SETS_H */
