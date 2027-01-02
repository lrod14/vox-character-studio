#version 460 core
struct Face { ivec4 origin; uint material; uint occlusion; uint skyAccess; uint bevel; };
layout(std430,binding=1) readonly buffer Mesh { Face faces[]; };
uniform mat4 viewProj;
// cosine, sine and YZ translation in metres
uniform vec4 rigid[24];
uniform bool posed, softStudio;
uniform float voxelSize;
uniform float characterSize;
out vec3 world;
out vec2 uv;
flat out vec3 normal;
flat out uint packedCell;
flat out vec4 bevel;
flat out vec4 occlusion;
const vec3 axes[] = vec3[](vec3(1,0,0), vec3(0,1,0), vec3(0,0,1));
const int corners[] = int[](0,1,3,0,3,2);
void main() {
    Face f = faces[gl_InstanceID];
    if (softStudio && (f.material & 0x80000000u)!=0u) {
        gl_Position=vec4(2.,2.,2.,1.);
        return;
    }
    int axis = f.origin.w/2;
    float s = 1 - 2*(f.origin.w%2);
    vec3 u = axes[(axis+1)%3];
    vec3 v = axes[(axis+2)%3]*s;
    normal = axes[axis]*s;
    bevel=unpackSnorm4x8(f.bevel);
    int k = corners[gl_VertexID];
    uv = vec2(k&1,k>>1);
    packedCell = f.material;
    occlusion = unpackUnorm4x8(f.occlusion);
    if (softStudio) occlusion*=unpackUnorm4x8(f.skyAccess);
    vec3 p = vec3(f.origin.xyz)+0.5 + 0.5*normal + (uv.x-.5)*u + (uv.y-.5)*v;
    world = p * ((packedCell & 0x80000000u) != 0u ? voxelSize : characterSize);
    if (posed && (packedCell & 0x80000000u)==0u) {
        vec4 t=rigid[(packedCell>>16)&255u];
        mat2 rotation=mat2(t.x,t.y,-t.y,t.x);
        world.yz=rotation*world.yz+t.zw;
        normal.yz=rotation*normal.yz;
    }
    gl_Position = viewProj * vec4(world,1);
}
