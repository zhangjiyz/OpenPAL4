#version 450
layout(location=0) in vec3 in_position;
layout(location=1) in vec2 in_uv;
layout(location=2) in vec4 in_color;
layout(location=3) in vec2 in_light_uv;
#ifndef PAL4_VULKAN_PROBE
// The standalone Switch probe only supplies locations 0 through 3.
layout(location=4) in vec4 in_environment_color;
#endif
layout(location=0) out vec4 color;
layout(location=1) out vec2 uv;
layout(location=2) out vec2 light_uv;
layout(location=3) out vec4 environment_color;
layout(push_constant) uniform Transform { mat4 mvp; vec4 material; layout(offset=84) float sky; } transform;
void main() {
    gl_Position = transform.mvp * vec4(in_position, 1.0);
    if(transform.sky>0.5)gl_Position.z=gl_Position.w*0.99999;
    color = in_color * transform.material;
    uv = in_uv;
    light_uv = in_light_uv;
#ifdef PAL4_VULKAN_PROBE
    environment_color = vec4(0.0);
#else
    environment_color = in_environment_color;
#endif
}
