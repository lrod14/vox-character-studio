#version 460 core
layout(binding=1) uniform sampler2D glow;
uniform vec2 resolution;
uniform float intensity;
out vec4 color;

// Overlapping tent filters soften the mip grid around small light sources.
vec3 halo(vec2 uv, float level) {
    vec2 d = exp2(level)/resolution;
    return .25*(textureLod(glow,uv+d,level).rgb+
                textureLod(glow,uv-d,level).rgb+
                textureLod(glow,uv+vec2(d.x,-d.y),level).rgb+
                textureLod(glow,uv+vec2(-d.x,d.y),level).rgb);
}
void main() {
    vec2 uv = gl_FragCoord.xy/resolution;
    float level = max(0.,log2(resolution.y/900.)+1.);
    vec3 light = .45*halo(uv,level)+.85*halo(uv,level+1.5)+1.1*halo(uv,level+3.);
    color = vec4(1.-exp(-light*intensity),0.);
}
