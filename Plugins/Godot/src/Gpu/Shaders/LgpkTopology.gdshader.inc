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
uniform int topology_curve_pieces = 1; // #409: a link's pieces of a Catmull-Rom Interpolate; 1: every other strip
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
varying vec3 topology_normal; // of the strip's front, and the way to the camera
varying vec3 topology_toward;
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
    uint vertex_id = uint(INSTANCE_ID * topology_chunk_vertices) + uint(VERTEX.x + 0.5);
    uint segment;
    uint plane;
    uint end;
    uint right;
    LiberaTopologyStripCorner(vertex_id, uint(max(topology_planes, 1)), segment, plane, end, right);
    uint built = min(floatBitsToUint(topology_texel(0).y), uint(topology_segment_capacity));
    if (segment < built) {
        uint a = topology_segment(segment);
        uint i = a + end; // the corner's point
        vec4 strip = a == 0xffffffffu ? vec4(0.0) : topology_point(i, 2u); // 0xffffffff: a segment the Filter removed
        uint first = LiberaTopologyStripFirst(strip);
        uint last = floatBitsToUint(strip.w);
        bool closed = LiberaTopologyStripClosed(strip); // #186: a ring wraps over the seam
        vec3 chord = a == 0xffffffffu ? vec3(0.0) : topology_point(a + 1u, 0u).xyz - topology_point(a, 0u).xyz;
        // and, #301, not between two points at the same place
        if (a != 0xffffffffu && a >= first && a < last && !LiberaTopologyStripSegmentEmpty(chord)) {
            vec4 at = topology_point(i, 0u);
            vec4 color = topology_point(i, 1u);
            // #128: a Render Graph Normal (GpuTopologyRender, packed in the third texel's .y) twists the strip there.
            vec3 normal = LiberaTopologyStripUnpackNormal(floatBitsToUint(strip.y));
            bool twisted = length(normal) > 0.000001;
            // #494: a Width Direction is the side itself.
            vec3 given = LiberaTopologyStripUnpackWidth(floatBitsToUint(strip.y));
            bool slanted = length(given) > 0.000001;
            uint curve_pieces = twisted || slanted ? 1u : uint(max(topology_curve_pieces, 1));
            uint reach = LiberaTopologyStripReach(i, first, curve_pieces);
            vec3 direction = LiberaTopologyStripDirection(topology_point(LiberaTopologyStripBefore(i, first, last, closed, reach), 0u).xyz,
                at.xyz, topology_point(LiberaTopologyStripAfter(i, first, last, closed, reach), 0u).xyz, chord);
            mat4 sim_to_world = MODEL_MATRIX * topology_sim_to_host;
            vec3 host = (sim_to_world * vec4(at.xyz, 1.0)).xyz;
            vec3 tangent = LiberaTopologyStripSafeNormal((sim_to_world * vec4(direction, 0.0)).xyz, vec3(1.0, 0.0, 0.0));
            // #124: an orthographic camera (PROJECTION_MATRIX[3][3] = 1) faces the strip along -Forward (the camera's +z).
            vec3 reference = !topology_facing ? (sim_to_world * vec4(topology_up, 0.0)).xyz
                : PROJECTION_MATRIX[3][3] > 0.5 ? INV_VIEW_MATRIX[2].xyz : INV_VIEW_MATRIX[3].xyz - host;
            if (twisted) reference = (sim_to_world * vec4(normal, 0.0)).xyz;
            // #301: the strip runs along its reference: the point's spare direction gives the side.
            vec3 spare = vec3(0.0);
            if (LiberaTopologyStripParallel(tangent, reference))
                spare = (sim_to_world * vec4(LiberaTopologyStripUnpackSpare(floatBitsToUint(strip.y)), 0.0)).xyz;
            vec3 side = LiberaTopologyStripSide(tangent, reference, spare, plane);
            if (curve_pieces > 1u) {
                float t;
                uvec4 link = LiberaTopologyStripLink(i, first, last, closed, curve_pieces, t);
                vec3 guide = LiberaTopologyStripGuide(topology_point(link.x, 0u).xyz, topology_point(link.y, 0u).xyz,
                    topology_point(link.z, 0u).xyz, topology_point(link.w, 0u).xyz, t);
                side = LiberaTopologyStripHold(side, tangent, reference, (sim_to_world * vec4(guide, 0.0)).xyz, plane);
            }
            if (slanted) side = LiberaTopologyStripGiven((sim_to_world * vec4(given, 0.0)).xyz, tangent, plane);
            float half_width = 0.5 * at.w * topology_width_to_host;
            // #412: in a tight bend the corner stops at the line across the strip at a neighbouring point.
            vec3 across = right != 0u ? side : -side;
            vec3 along = LiberaTopologyStripFacing(side, tangent, reference, plane);
            uint back = LiberaTopologyStripBefore(i, first, last, closed, 1u);
            uint next = LiberaTopologyStripAfter(i, first, last, closed, 1u);
            uint back_reach = LiberaTopologyStripReach(back, first, curve_pieces);
            uint next_reach = LiberaTopologyStripReach(next, first, curve_pieces);
            vec3 back_at = topology_point(back, 0u).xyz;
            vec3 next_at = topology_point(next, 0u).xyz;
            vec3 back_away = LiberaTopologyStripAway(topology_point(LiberaTopologyStripBefore(back, first, last, closed, back_reach), 0u).xyz, back_at,
                topology_point(LiberaTopologyStripAfter(back, first, last, closed, back_reach), 0u).xyz, at.xyz - back_at, !closed && back == first);
            vec3 next_away = LiberaTopologyStripAway(topology_point(LiberaTopologyStripAfter(next, first, last, closed, next_reach), 0u).xyz, next_at,
                topology_point(LiberaTopologyStripBefore(next, first, last, closed, next_reach), 0u).xyz, at.xyz - next_at, !closed && next == last);
            float held = LiberaTopologyStripHeld(half_width, across, along, (sim_to_world * vec4(at.xyz - back_at, 0.0)).xyz, (sim_to_world * vec4(back_away, 0.0)).xyz);
            held = LiberaTopologyStripHeld(held, across, along, (sim_to_world * vec4(at.xyz - next_at, 0.0)).xyz, (sim_to_world * vec4(next_away, 0.0)).xyz);
            if (slanted) held = half_width; // the author's own edge
            vec3 corner = host + side * (right != 0u ? held : -held);
            vec4 projected = PROJECTION_MATRIX * (VIEW_MATRIX * vec4(corner, 1.0));
            if (all(lessThan(abs(projected), vec4(3.0e38))) && all(lessThan(abs(color), vec4(3.0e38)))) {
                POSITION = projected;
                topology_color = color;
                uint edge = LiberaTopologyStripEdge(right, plane, slanted, sim_to_world[0].xyz, sim_to_world[1].xyz, sim_to_world[2].xyz);
                topology_uv = vec2(strip.x, LiberaTopologyStripAcross(held, half_width, edge));
                topology_valid = 1.0;
#if defined(LIBERA_RIBBON_PROGRAM)
                topology_row = float(a);
                topology_place = float(end);
                topology_view = (VIEW_MATRIX * vec4(corner, 1.0)).xyz;
                vec3 front = cross(side, tangent); // as GpuTopologySurface: the side the strip's reference looks at
                topology_normal = dot(front, reference) < 0.0 ? -front : front;
                topology_toward = PROJECTION_MATRIX[3][3] > 0.5 ? INV_VIEW_MATRIX[2].xyz : INV_VIEW_MATRIX[3].xyz - corner;
#endif
            }
        }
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
    LIBERA_SURFACE(value.rgb, clamp(value.a, 0.0, 1.0))
#elif defined(LIBERA_LIGHT_SHADER)
    LIBERA_LIGHT(topology_color.rgb, clamp(topology_color.a, 0.0, 1.0))
#else
    ALBEDO = topology_color.rgb;
    ALPHA = clamp(topology_color.a, 0.0, 1.0);
#endif
}
)LGPK"
