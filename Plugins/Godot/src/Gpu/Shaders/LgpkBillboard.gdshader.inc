R"LGPK(
uniform sampler2D particle_texture : source_color, filter_linear, repeat_disable;
uniform bool use_particle_texture = false;
uniform bool texture_premultiplied = false;
uniform bool texture_flip_y = false;
uniform bool use_draw_matrix = false;
uniform bool draw_is_world = false;
uniform mat4 draw_matrix = mat4(1.0);
// Render Graph rows (renderer bindings v5): render_state holds render_state_texels RGBA32F texels
// per particle in the particle_state column layout; slots are float offsets of position, right,
// up, size and color. Outputs are in effect world space; effect_to_host is the basis conversion.
uniform bool render_graph = false;
uniform sampler2D render_state : filter_nearest, repeat_disable;
uniform int render_state_texels = 1;
uniform ivec4 render_slots = ivec4(0);
uniform int render_color_slot = 0;
uniform mat4 effect_to_host = mat4(1.0);
float render_float(ivec2 row, int lane) {
    vec4 texel = texelFetch(render_state, row + ivec2(lane / 4, 0), 0);
    int component = lane % 4;
    return component == 0 ? texel.x : component == 1 ? texel.y : component == 2 ? texel.z : texel.w;
}
vec3 render_vector(ivec2 row, int lane) {
    return vec3(render_float(row, lane), render_float(row, lane + 1), render_float(row, lane + 2));
}
uniform float particle_size_scale = 1.0;
varying vec4 particle_color;
varying vec4 particle_standard;
varying vec4 particle_custom0;
varying flat float gpu_particle_index;
#ifdef LIBERA_GPU_SELECTED_IMAGE
uniform vec4 selected_frame_header[5];
bool selected_frame_ready() {
    if (selected_frame_header[0].x != 1.0 || selected_frame_header[0].y != 0.0) return false;
    for (int i = 0; i < 5; ++i) {
        if (any(notEqual(texelFetch(particle_state, ivec2(i, 0), 0), selected_frame_header[i]))) return false;
    }
    return true;
}
#endif

void vertex() {
#ifdef LIBERA_GPU_SELECTED_IMAGE
    if (!selected_frame_ready()) {
        VERTEX = vec3(0.0);
        particle_color = vec4(0.0);
        particle_standard = vec4(0.0);
        particle_custom0 = vec4(0.0);
        gpu_particle_index = 0.0;
    } else {
#endif
    gpu_particle_index=float(INSTANCE_ID);
    ivec2 base = ivec2((INSTANCE_ID % particle_state_columns) * particle_state_stride, INSTANCE_ID / particle_state_columns);
#ifdef LIBERA_GPU_SELECTED_IMAGE
    base.y += 1;
#endif
    vec4 position_age = texelFetch(particle_state, base, 0);
    vec4 velocity_life = texelFetch(particle_state, base + ivec2(1,0), 0);
    vec4 size_rotation = texelFetch(particle_state, base + ivec2(3,0), 0);
    vec4 seed_alive = texelFetch(particle_state, base + ivec2(4,0), 0);
    particle_standard=ParticleMaterialStandard(position_age.w,velocity_life.w,seed_alive.x);
    particle_custom0=vec4(size_rotation.w,seed_alive.zw,0.0);
    vec4 sprite_uv=vec4(0.0,0.0,1.0,1.0);vec2 sprite_offset=vec2(0.0),sprite_size=vec2(1.0);float sprite_angle=0.0;
    if(sprite_enabled){LiberaSpriteSample(uint(UV2.x),position_age.w,sprite_uv,sprite_offset,sprite_size,sprite_angle);}
    // The quad's vertices span [-1, 1], the corner the shared particle-sprite library expects.
    UV=LiberaParticleSpriteUv(VERTEX.xy,sprite_uv);
    vec3 position;
    if (render_graph) {
        // Same contract as every engine: position transformed, directions rotated and normalized,
        // sprite cell and particle rotation applied around the Render Graph axes.
        ivec2 row = ivec2((INSTANCE_ID % particle_state_columns) * render_state_texels, INSTANCE_ID / particle_state_columns);
        mat4 host_matrix = (draw_is_world ? mat4(1.0) : MODEL_MATRIX) * effect_to_host;
        vec3 right = (host_matrix * vec4(render_vector(row, render_slots.y), 0.0)).xyz;
        vec3 up = (host_matrix * vec4(render_vector(row, render_slots.z), 0.0)).xyz;
        vec2 size = vec2(render_float(row, render_slots.w), render_float(row, render_slots.w + 1));
        vec3 world_center = (host_matrix * vec4(render_vector(row, render_slots.x), 1.0)).xyz;
        // Host units per effect unit along the sprite axes (the basis conversion's scale).
        vec2 units = vec2(length(effect_to_host[0].xyz), length(effect_to_host[1].xyz));
        vec2 offset=LiberaParticleCorner(VERTEX.xy,size*units,size_rotation.z,sprite_enabled,sprite_offset,sprite_size,sprite_angle);
        right *= inversesqrt(max(dot(right, right), 1e-20));
        up *= inversesqrt(max(dot(up, up), 1e-20));
        position = (VIEW_MATRIX * vec4(world_center + right * offset.x + up * offset.y, 1.0)).xyz;
        particle_color = vec4(render_float(row, render_color_slot), render_float(row, render_color_slot + 1),
            render_float(row, render_color_slot + 2), render_float(row, render_color_slot + 3));
    } else {
        vec2 offset=LiberaParticleCorner(VERTEX.xy,size_rotation.xy*particle_size_scale,size_rotation.z,sprite_enabled,sprite_offset,sprite_size,sprite_angle);
        mat4 particle_matrix = draw_is_world ? draw_matrix : MODEL_MATRIX * draw_matrix;
        vec3 center = (VIEW_MATRIX * particle_matrix * vec4(position_age.xyz, 1.0)).xyz;
        vec3 quad = vec3(offset, 0.0);
        quad.xy *= vec2(length(particle_matrix[0].xyz), length(particle_matrix[1].xyz));
        position = center + quad;
        particle_color = texelFetch(particle_state, base + ivec2(2,0), 0);
    }
    bool valid_position = all(lessThan(abs(position), vec3(3.0e38))) && all(lessThan(abs(particle_color), vec4(3.0e38)));
    VERTEX = valid_position ? position : vec3(0.0);
    if (seed_alive.y < 0.5 || !valid_position) particle_color = vec4(0.0);
#ifdef LIBERA_GPU_SELECTED_IMAGE
    }
#endif
}

void fragment() {
    if (particle_color.a <= 0.0) discard;
    vec4 texel = vec4(1.0);
    if (pixel_count>0) {
        ParticleMaterialValues particle=ParticleMaterialValues(particle_standard,particle_color,particle_custom0,vec4(0),vec4(0),vec4(0),gpu_particle_index,vec4(0),vec4(0),vec4(0),LiberaSceneView(SCREEN_UV,VERTEX,INV_PROJECTION_MATRIX),vec4(0),LIBERA_SURFACE_ANGLE);
        texel=EvaluatePixel(UV,particle);texel.rgb*=pixel_emission;
    } else if (use_particle_texture) {
        vec2 uv = texture_flip_y ? vec2(UV.x, 1.0 - UV.y) : UV;
        texel = texture(particle_texture, uv);
        if (texture_premultiplied) texel.rgb /= max(texel.a, 0.000001);
    }
    vec4 tint = texel * particle_color;
    ALBEDO = tint.rgb;
    ALPHA = clamp(tint.a, 0.0, 1.0);
}
)LGPK"
