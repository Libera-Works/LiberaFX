// Half as wide and high as the picture; 65504 where there is no water, and everywhere in a view that draws none. One texel while no
// effect has water: nothing is read then.
global uniform sampler2D libera_water_extent : filter_nearest, repeat_disable;
float LiberaWaterRead(vec2 pixel, vec3 view_vertex, float metres, bool orthographic)
{
    ivec2 size=textureSize(libera_water_extent,0);
    if(size.x<=1)return 1.0;
    ivec2 at=min(ivec2(pixel*0.5),size-1);
    float depth=-view_vertex.z;
    return LiberaWaterFade(texelFetch(libera_water_extent,at,0).xy,depth,orthographic?1.0:length(view_vertex)/max(depth,0.000001),metres);
}
#define LIBERA_WATER LiberaWaterRead(FRAGCOORD.xy,VERTEX,libera_metres_per_unit,PROJECTION_MATRIX[3][3]>0.5)
