// The RGBA32F image that GpuTopologyPublish writes: texels 0-1 counters as bits, 3 per point, segments four to a texel.
uniform sampler2D topology_state : filter_nearest, repeat_disable;
uniform int topology_width = 1;
// Points as the image holds them: the value rows of a Procedural Material (#341) count in, as thirds of a point.
uniform int topology_points = 0;
uniform int topology_segment_capacity = 0;
uniform int topology_planes = 1;
uniform int topology_curve_pieces = 1; // #409: a link's pieces of a Catmull-Rom Interpolate; 1: every other strip
uniform bool topology_facing = true;
uniform vec3 topology_up = vec3(0.0, 1.0, 0.0);
uniform float topology_width_to_host = 1.0;

vec4 topology_texel(int index) {
    return texelFetch(topology_state, ivec2(index % topology_width, index / topology_width), 0);
}
uint topology_segment(uint segment) {
    vec4 words = topology_texel(2 + topology_points * 3 + int(segment / 4u));
    uint lane = segment % 4u;
    return floatBitsToUint(lane == 0u ? words.x : lane == 1u ? words.y : lane == 2u ? words.z : words.w);
}
uint topology_counter(uint index) {
    vec4 words = topology_texel(int(index / 4u));
    uint lane = index % 4u;
    return floatBitsToUint(lane == 0u ? words.x : lane == 1u ? words.y : lane == 2u ? words.z : words.w);
}
