uniform sampler2D pixel_program : filter_nearest, repeat_disable;
uniform int pixel_count=0;
uniform int pixel_output=0;
uniform float pixel_time=0.0;
uniform float pixel_emission=1.0;
uniform sampler2D _Texture0 : filter_linear, repeat_enable;
uniform sampler2D _Texture1 : filter_linear, repeat_enable;
uniform sampler2D _Texture2 : filter_linear, repeat_enable;
uniform sampler2D _Texture3 : filter_linear, repeat_enable;
PixelOperation ReadPixelOperation(int i)
{
    vec4 header=texelFetch(pixel_program,ivec2(0,i),0);
    uint packed=uint(header.x);
    return PixelOperation(packed&63u,uint(header.y),uint(header.z),(packed>>6u)|(uint(header.w)<<16u),texelFetch(pixel_program,ivec2(1,i),0),texelFetch(pixel_program,ivec2(2,i),0),texelFetch(pixel_program,ivec2(3,i),0));
}
