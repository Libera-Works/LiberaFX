R"SPRITE(
uniform sampler2D sprite_timeline : filter_nearest, repeat_disable;
uniform bool sprite_enabled=false;
// One timeline record for the generated particle-sprite library (LiberaParticleSprite.h).
vec4 LiberaSpriteRead(uint i){return texelFetch(sprite_timeline,ivec2(int(i%256u),int(i/256u)),0);}
)SPRITE"
