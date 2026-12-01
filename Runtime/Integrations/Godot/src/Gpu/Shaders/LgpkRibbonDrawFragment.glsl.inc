R"FRAG(
#version 450
layout(location=0) in vec4 color;
layout(location=1) flat in uint valid;
layout(location=0) out vec4 outputColor;
void main() { if(valid!=1u) discard; outputColor=color; }
)FRAG"
