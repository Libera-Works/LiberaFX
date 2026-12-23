R"LGPK(
// GPU topology draw (#82 W8-4): the strip GpuTopology built, read from the RGBA32F image that
// GpuTopologyPublish writes (texels 0-1 counters as bits, 3 per point, segments four to a texel).
// The mesh is a chunk of quads whose VERTEX.x is the vertex index inside the chunk; the instance
// picks the chunk. Vertices past the built segments are discarded. Same contract as the
// generated GpuTopologyDraw raster shader of Unreal and Unity; the strip math is shared.
uniform sampler2D topology_state : filter_nearest, repeat_disable;
uniform int topology_width = 1;
// Points as the image holds them: the value rows of a Procedural Material (#341) count in, as thirds of a point.
uniform int topology_points = 0;
uniform int topology_segment_capacity = 0;
uniform int topology_planes = 1;
uniform int topology_steps = 1;
uniform int topology_chunk_vertices = 6;
uniform bool topology_facing = true;
uniform vec3 topology_up = vec3(0.0, 1.0, 0.0);
uniform float topology_width_to_host = 1.0;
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
#if defined(LIBERA_RIBBON_ONE_SIDED)
varying vec3 topology_normal; // of the strip's front, and the way to the camera
varying vec3 topology_toward;
#endif
#endif

vec4 topology_texel(int index) {
    return texelFetch(topology_state, ivec2(index % topology_width, index / topology_width), 0);
}
vec4 topology_point(uint point, uint lane) {
    return topology_texel(2 + int(point * 3u + lane));
}
uint topology_segment(uint segment) {
    vec4 words = topology_texel(2 + topology_points * 3 + int(segment / 4u));
    uint lane = segment % 4u;
    return floatBitsToUint(lane == 0u ? words.x : lane == 1u ? words.y : lane == 2u ? words.z : words.w);
}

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
    uint steps = uint(max(topology_steps, 1));
    uint vertex_id = uint(INSTANCE_ID * topology_chunk_vertices) + uint(VERTEX.x + 0.5);
    uint segment;
    uint plane;
    uint smoothing;
    uint end;
    uint right;
    LiberaTopologyStripCorner(vertex_id, uint(max(topology_planes, 1)), steps, segment, plane, smoothing, end, right);
    uint built = min(floatBitsToUint(topology_texel(0).y), uint(topology_segment_capacity));
    if (segment < built) {
        uint a = topology_segment(segment);
        vec4 strip = topology_point(a, 2u);
        uint first = LiberaTopologyStripFirst(strip);
        uint last = floatBitsToUint(strip.w);
        bool closed = LiberaTopologyStripClosed(strip); // #186: a ring wraps its curve over the seam
        // 0xffffffff: a segment the Filter removed.
        if (a != 0xffffffffu && a >= first && a < last && // and, #301, one between two points at the same place
            !LiberaTopologyStripSegmentEmpty(topology_point(a, 0u).xyz, topology_point(a + 1u, 0u).xyz)) {
            uint b = a + 1u;
            float t = LiberaTopologyStripPlace(smoothing, end, steps);
            vec3 derivative;
            vec4 point_a = topology_point(a, 0u);
            vec4 point_b = topology_point(b, 0u);
            vec3 before = topology_point(LiberaTopologyStripBefore(a, first, last, closed), 0u).xyz;
            vec3 after = topology_point(LiberaTopologyStripAfter(b, first, last, closed), 0u).xyz;
            vec3 position = LiberaTopologyStripCurve(before, point_a.xyz, point_b.xyz, after, t, derivative);
            float width = LiberaTopologyStripBetween(point_a.w, point_b.w, t);
            vec4 color = mix(topology_point(a, 1u), topology_point(b, 1u), t);
            float u = mix(strip.x, topology_point(b, 2u).x, t);
            mat4 sim_to_world = MODEL_MATRIX * topology_sim_to_host;
            vec3 host = (sim_to_world * vec4(position, 1.0)).xyz;
            vec3 tangent = LiberaTopologyStripSafeNormal((sim_to_world * vec4(derivative, 0.0)).xyz, vec3(1.0, 0.0, 0.0));
            // #124: an orthographic camera (PROJECTION_MATRIX[3][3] = 1) faces the strip along -Forward (the camera's +z).
            vec3 reference = !topology_facing ? (sim_to_world * vec4(topology_up, 0.0)).xyz
                : PROJECTION_MATRIX[3][3] > 0.5 ? INV_VIEW_MATRIX[2].xyz : INV_VIEW_MATRIX[3].xyz - host;
            // #128: a Render Graph Normal (GpuTopologyRender, packed in the third texel's .y) twists the strip there.
            vec3 normal = LiberaTopologyStripReference(LiberaTopologyStripUnpackNormal(floatBitsToUint(strip.y)),
                LiberaTopologyStripUnpackNormal(floatBitsToUint(topology_point(b, 2u).y)), t, vec3(0.0));
            if (length(normal) > 0.000001) reference = (sim_to_world * vec4(normal, 0.0)).xyz;
            // #301: the strip runs along its reference: the points' spare direction gives the side.
            vec3 spare = vec3(0.0);
            if (LiberaTopologyStripParallel(tangent, reference))
                spare = (sim_to_world * vec4(LiberaTopologyStripSpare(floatBitsToUint(strip.y),
                    floatBitsToUint(topology_point(b, 2u).y), t), 0.0)).xyz;
            vec3 side = LiberaTopologyStripSide(tangent, reference, spare, plane);
            if (t > 0.0 && t < 1.0)
                side = LiberaTopologyStripHold(side, tangent, reference,
                    (sim_to_world * vec4(LiberaTopologyStripGuide(before, point_a.xyz, point_b.xyz, after, t), 0.0)).xyz, plane);
            float half_width = 0.5 * width * topology_width_to_host;
            vec3 corner = host + side * (right != 0u ? half_width : -half_width);
            vec4 projected = PROJECTION_MATRIX * (VIEW_MATRIX * vec4(corner, 1.0));
            if (all(lessThan(abs(projected), vec4(3.0e38))) && all(lessThan(abs(color), vec4(3.0e38)))) {
                POSITION = projected;
                topology_color = color;
                topology_uv = vec2(u, float(right));
                topology_valid = 1.0;
#if defined(LIBERA_RIBBON_PROGRAM)
                topology_row = float(a);
                topology_place = t;
                topology_view = (VIEW_MATRIX * vec4(corner, 1.0)).xyz;
#if defined(LIBERA_RIBBON_ONE_SIDED)
                vec3 front = cross(side, tangent); // as GpuTopologySurface: the side the strip's reference looks at
                topology_normal = dot(front, reference) < 0.0 ? -front : front;
                topology_toward = PROJECTION_MATRIX[3][3] > 0.5 ? INV_VIEW_MATRIX[2].xyz : INV_VIEW_MATRIX[3].xyz - corner;
#endif
#endif
            }
        }
    }
}

void fragment() {
    if (topology_valid < 0.5) discard;
#if defined(LIBERA_RIBBON_PROGRAM)
#if defined(LIBERA_RIBBON_ONE_SIDED)
    if (dot(topology_normal, topology_toward) < 0.0) discard;
#endif
    vec4 value = LiberaRibbonProgram(topology_uv, topology_color, topology_row, topology_place,
        LiberaSceneView(SCREEN_UV, topology_view, INV_PROJECTION_MATRIX), libera_lod_fade);
    ALBEDO = value.rgb;
    LIBERA_SURFACE(clamp(value.a, 0.0, 1.0))
#else
    ALBEDO = topology_color.rgb;
    ALPHA = clamp(topology_color.a, 0.0, 1.0);
#endif
}
)LGPK"
