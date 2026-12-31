#version 460 core
struct Material { vec4 base; vec4 properties; };
layout(std430,binding=3) readonly buffer Palette { Material lut[]; };
flat in uint packedCell;
in vec3 world;
flat in vec3 normal;
uniform vec3 eye;
out vec3 emission;

void main() {
    // Opaque non-emitters still write depth to hide lights behind them.
    emission = vec3(0);
    if ((packedCell & 0x80000000u) != 0u) return;
    Material m = lut[packedCell & 255u];
    if (m.properties.w > 0.) {
        float rim = pow(1.-max(0.,dot(normal,normalize(eye-world))),3.);
        float coverage = 1.-clamp(m.properties.w,0.,1.)*(.92-.32*rim);
        // Approximate the main pass's sample coverage before filtering.
        const float thresholds[] = float[](.125,.625,.875,.375);
        ivec2 p = ivec2(gl_FragCoord.xy) & 1;
        if (coverage < thresholds[p.x+2*p.y]) discard;
    }
    emission = m.base.rgb*m.properties.z;
}
