#version 450
layout(location=0) in vec3 in_position;
layout(location=1) in vec2 in_uv;
layout(location=2) in vec4 in_color;
// Integer fetch preserves packed indices even for NaN/subnormal bit patterns.
layout(location=3) in uvec2 in_bones;
layout(location=4) in vec4 in_weights;
layout(location=0) out vec4 color;
layout(location=1) out vec2 uv;
layout(location=2) out vec2 light_uv;
layout(location=3) out vec4 environment_color;
layout(push_constant) uniform Transform { mat4 mvp; vec4 material; } transform;
layout(std430,set=3,binding=0) readonly buffer SkinPalette { vec4 rows[]; } palette;

vec3 skinPosition(vec4 position,vec4 weights) {
    uvec4 bones=uvec4(in_bones.x & 65535u,in_bones.x >> 16,
                      in_bones.y & 65535u,in_bones.y >> 16);
    vec3 p=vec3(0.0);
    for(int i=0;i<4;++i) {
        if(weights[i]==0.0)continue;
        uint row=3u*bones[i];
        p+=weights[i]*vec3(dot(position,palette.rows[row]),
                           dot(position,palette.rows[row+1u]),
                           dot(position,palette.rows[row+2u]));
    }
    return p;
}

void main() {
    gl_Position=transform.mvp*vec4(skinPosition(vec4(in_position,1.0),in_weights),1.0);
    color=in_color*transform.material;
    uv=in_uv;
    light_uv=vec2(0.0);
    environment_color=vec4(0.0);
}
