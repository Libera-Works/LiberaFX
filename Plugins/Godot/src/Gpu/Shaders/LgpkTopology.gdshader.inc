R"LGPK(
// GPU topology draw (#82 W8-4): the strip GpuTopology built. The mesh is a chunk of quads whose VERTEX.x is the vertex index
// inside the chunk; the instance picks the chunk. Vertices past the built segments are discarded. A corner, and the image it is
// read from, are GpuTopologyStrip's (LiberaGpuTopologyStrip.h), which stands before this source.
uniform int topology_chunk_vertices = 6;
// Simulation space to the effect node (draw transform and basis conversion); MODEL_MATRIX follows.
uniform mat4 topology_sim_to_host = mat4(1.0);
varying vec4 topology_color;
varying vec2 topology_uv;
varying flat float topology_valid;
#if defined(LIBERA_RIBBON_PROGRAM)
// #341 (LiberaFxGodotRibbonMaterial.h): the segment's first point, the place along it, and the corner in view space.
varying flat float topology_row;
varying float topology_place;
varying vec3 topology_view;
varying vec3 topology_normal; // of the strip's front, and the way to the camera
varying vec3 topology_toward;
#endif

void vertex() {
    topology_color = vec4(0.0);
    topology_uv = vec2(0.0);
    topology_valid = 0.0;
#if defined(LIBERA_RIBBON_PROGRAM)
    topology_row = 0.0;
    topology_place = 0.0;
    topology_view = vec3(0.0);
#if defined(LIBERA_RIBBON_ONE_SIDED)
    topology_normal = vec3(0.0);
    topology_toward = vec3(0.0);
#endif
#endif
    POSITION = vec4(2.0, 2.0, 2.0, 1.0);
    uint vertex_id = uint(INSTANCE_ID * topology_chunk_vertices) + uint(VERTEX.x + 0.5);
    // #124: an orthographic camera (PROJECTION_MATRIX[3][3] = 1) faces the strip along -Forward (the camera's +z).
    bool flat_view = PROJECTION_MATRIX[3][3] > 0.5;
    LiberaTopologyCorner corner = LiberaTopologyCornerAt(vertex_id, vec3(0.0), MODEL_MATRIX * topology_sim_to_host,
        flat_view ? vec4(INV_VIEW_MATRIX[2].xyz, 0.0) : vec4(INV_VIEW_MATRIX[3].xyz, 1.0));
    vec4 projected = PROJECTION_MATRIX * (VIEW_MATRIX * vec4(corner.position, 1.0));
    if (corner.valid != 0u && LiberaTopologyCornerFinite(projected)) {
        POSITION = projected;
        topology_color = corner.color;
        topology_uv = corner.uv;
        topology_valid = 1.0;
#if defined(LIBERA_RIBBON_PROGRAM)
        topology_row = float(corner.segment);
        topology_place = corner.along;
        topology_view = (VIEW_MATRIX * vec4(corner.position, 1.0)).xyz;
        topology_normal = corner.normal;
        topology_toward = flat_view ? INV_VIEW_MATRIX[2].xyz : INV_VIEW_MATRIX[3].xyz - corner.position;
#endif
    }
}

#if defined(LIBERA_RIBBON_PROGRAM) && defined(LIBERA_WATER)
// #470: this shader writes POSITION, so VERTEX is not the place of the pixel.
#undef LIBERA_WATER
#define LIBERA_WATER LiberaWaterRead(FRAGCOORD.xy, topology_view, libera_metres_per_unit, PROJECTION_MATRIX[3][3] > 0.5)
#endif
void fragment() {
    if (topology_valid < 0.5) discard;
#if defined(LIBERA_RIBBON_PROGRAM)
#if defined(LIBERA_RIBBON_ONE_SIDED)
    if (dot(topology_normal, topology_toward) < 0.0) discard;
#endif
    // The strip's normal is in world space: LIBERA's axes there (Godot's Z looks back), the camera's, and the plane of the triangle (#490).
#define LIBERA_RIBBON_SURFACE topology_normal, topology_toward, vec3(1.0,0.0,0.0), vec3(0.0,1.0,0.0), vec3(0.0,0.0,-1.0), INV_VIEW_MATRIX[0].xyz, INV_VIEW_MATRIX[1].xyz, INV_VIEW_MATRIX[2].xyz, mat3(INV_VIEW_MATRIX) * dFdx(topology_view), mat3(INV_VIEW_MATRIX) * dFdy(topology_view)
    // The call stands on one line: Godot's preprocessor reads line by line, and gives up the whole shader without a word.
    vec4 seen = LiberaSceneView(SCREEN_UV, topology_view, INV_PROJECTION_MATRIX);
    vec4 value = LiberaRibbonProgram(topology_uv, LIBERA_RIBBON_PARTICLE(topology_color, topology_row, topology_place, seen));
    LIBERA_SURFACE(value.rgb, value.a)
#elif defined(LIBERA_LIGHT_SHADER)
    LIBERA_LIGHT(topology_color.rgb, topology_color.a)
#else
    ALBEDO = topology_color.rgb;
    ALPHA = topology_color.a;
#endif
}
)LGPK"
