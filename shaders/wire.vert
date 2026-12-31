#version 460 core
uniform mat4 viewProj;
uniform float characterSize;
uniform vec3 cells[54]; // One preview draw batch
uniform int cellCount;
uniform vec2 screen;
uniform vec3 extent, ink;
flat out vec3 tint;
const vec3 axes[] = vec3[](vec3(1,0,0), vec3(0,1,0), vec3(0,0,1));
const int corners[] = int[](0,1,3,0,3,2);
void main() {
    // Four parallel edges per axis, with a dark backing for bright materials.
    vec3 cell = cells[gl_InstanceID % cellCount];
    int edge = gl_VertexID / 6;
    int axis = edge / 4;
    vec3 p = cell + extent*(axes[(axis+1)%3]*(edge&1) + axes[(axis+2)%3]*((edge>>1)&1));
    vec4 a = viewProj * vec4(p*characterSize,1);
    vec4 b = viewProj * vec4((p+extent*axes[axis])*characterSize,1);
    // Clip long volume edges before computing their screen-space normal.
    if (a.z < -a.w && b.z < -b.w) { gl_Position=vec4(2,2,2,1); tint=ink; return; }
    if (a.z < -a.w) a=mix(a,b,(a.z+a.w)/(a.z+a.w-b.z-b.w));
    if (b.z < -b.w) b=mix(b,a,(b.z+b.w)/(b.z+b.w-a.z-a.w));
    vec2 d = (b.xy/b.w-a.xy/a.w)*screen;
    vec2 n = vec2(-d.y,d.x)/max(length(d),.00001);
    int k = corners[gl_VertexID%6];
    gl_Position = (k&1)==0 ? a : b;
    float width = gl_InstanceID<cellCount ? 4.0 : 2.0;
    gl_Position.xy += n*(float(k&2)-1.0)*width*gl_Position.w/screen;
    tint = gl_InstanceID<cellCount ? vec3(.03,.06,.1) : ink;
}
