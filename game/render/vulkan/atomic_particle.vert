#version 450
layout(location=0) in vec3 in_center;
layout(location=1) in vec3 in_half_right;
layout(location=2) in vec4 in_color;
layout(location=3) in vec3 in_half_up;
layout(location=4) in vec4 in_uv_rect;
layout(location=0) out vec4 color;
layout(location=1) out vec2 uv;
layout(location=2) out vec2 light_uv;
layout(location=3) out vec4 environment_color;
layout(push_constant) uniform Transform { mat4 mvp; vec4 material; } transform;

void main() {
    // Four vertices in a strip reproduce PTank's (0,1,2),(2,1,3).
    bool right=(gl_VertexIndex & 1)!=0;
    bool top=(gl_VertexIndex & 2)!=0;
    vec3 p=in_center+(right?in_half_right:-in_half_right)+(top?in_half_up:-in_half_up);
    gl_Position=transform.mvp*vec4(p,1.0);
    uv=vec2(right?in_uv_rect.z:in_uv_rect.x,top?in_uv_rect.y:in_uv_rect.w);
    color=in_color*transform.material;
    light_uv=vec2(0.0);
    environment_color=vec4(0.0);
}
