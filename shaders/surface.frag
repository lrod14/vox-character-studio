#version 460 core
struct Material { vec4 base; vec4 properties; };
layout(std430,binding=3) readonly buffer Palette { Material lut[]; };
layout(binding=0) uniform sampler2DShadow shadowMap;
uniform mat4 lightProj;
uniform vec3 eye;
uniform vec3 key;
uniform float voxelSize;
uniform bool edges, boneColors, piece, studio, softStudio;
uniform int environment;
const vec3 ambient[5]=vec3[](vec3(.37,.43,.53),vec3(.61,.67,.74),vec3(.24,.17,.20),vec3(.14,.38,.51),vec3(.31,.19,.46));
const vec3 direct[5]=vec3[](vec3(.97,.845,.71),vec3(.86,.79,.63),vec3(1.55,.60,.21),vec3(.39,1.12,1.26),vec3(.19,1.12,.87));
const vec3 edgeLight[5]=vec3[](vec3(.24,.50,.72),vec3(.49,.63,.82),vec3(1.,.32,.09),vec3(.12,.83,.97),vec3(.94,.26,1.));
in vec3 world;
in vec2 uv;
flat in vec3 normal;
flat in uint packedCell;
flat in vec4 bevel;
flat in vec4 occlusion;
out vec4 color;

float ring(float r, float radius, float width) {
    float aa = max(.025, fwidth(r));
    return 1.0-smoothstep(width-aa,width+aa,abs(r-radius));
}
float shadow(bool stage) {
    vec3 coord = (lightProj * vec4(world + normal * .0016,1)).xyz*.5+.5;
    coord.z -= .0009;
    vec3 dx=vec3(.001,0,0), dy=vec3(0,.001,0);
    if (studio && stage && normal.y>.5) {
        // Spread the filter across the receiver plane, including its depth slope.
        // This softens the cast shadow without striping the turntable.
        dx=lightProj[0].xyz*(.16*voxelSize);
        dy=lightProj[2].xyz*(.16*voxelSize);
    }
    float s = 0.;
    for (int i=-2;i<=2;++i)
        for (int j=-2;j<=2;++j)
            s += texture(shadowMap, coord + float(i)*dx + float(j)*dy);
    return s/25.;
}

void main() {
    float ao = mix(mix(occlusion.x,occlusion.y,uv.x),mix(occlusion.z,occlusion.w,uv.x),uv.y);
    bool stage = (packedCell & 0x80000000u) != 0u;
    float sun = shadow(stage);
    vec3 view = normalize(eye-world);
    float nl = max(dot(normal,key),0.);
    float fresnel = pow(1.-max(0.,dot(normal,view)),3.);
    vec3 n = normal;
    vec3 c;
    float coverage=1.;
    vec2 edge = min(uv,1.-uv)/max(fwidth(uv),vec2(.0001));
    float seam = 1.-smoothstep(0.,1.,min(edge.x,edge.y));
    if (stage && studio) {
        vec3 p=world/voxelSize;
        float r=length(p.xz);
        if (n.y>.5) {
            c=mix(vec3(.46,.45,.43),vec3(.315,.32,.33),smoothstep(7.,28.,r));
            c*=ao*(.49+.51*sun);
            c-=.045*ring(r,25.,.10);
        } else {
            c=vec3(.235,.24,.25)*(.74+.45*nl)*ao;
            if (abs(p.y+1.5)<.5) c*=.74;
        }
    } else if (stage) {
        vec3 p = world/voxelSize;
        float r = length(p.xz);
        float angle = atan(p.z,p.x);
        vec3 accent = vec3(.22,.79,1.);
        if (n.y>.5) {
            c = mix(vec3(.24,.30,.40),vec3(.47,.55,.63),1.-smoothstep(12.,27.,r));
            c *= (.60+.40*sun)*ao;
            c -= .07*ring(r,22.,.09) + .09*ring(r,25.,.14);
            c += accent*(.95*ring(r,24.5,.07)+.2*exp(-abs(r-24.5)*1.9));
            c += vec3(.36,.56,.70)*ring(r,23.5,.42)*step(.965,cos(angle*96.));
            c += .05*ring(r,17.5,.04);
            c *= 1.-.08*seam;
        } else {
            float band = exp(-pow(abs(p.y+1.65)*6.,2.));
            c = vec3(.115,.16,.235)*(.75+.48*nl+.42*fresnel);
            c += vec3(.2,.23,.26)*smoothstep(-1.1,0.,p.y);
            c += accent*(band+.22*exp(-abs(p.y+1.65)*2.));
            c *= .7+.3*ao;
        }
        if (environment!=0) c*=ambient[environment]*1.65+.23*direct[environment];
    } else {
        Material m = lut[packedCell & 255u];
        vec3 base = m.base.rgb;
        float jitter = (float((packedCell>>8)&255u)/127.5-1.)*m.base.a;
        vec3 fill=ambient[environment]*(1.+.27*n.y);
        vec3 warm=direct[environment]*nl*sun;
        vec3 rim=edgeLight[environment]*max(dot(n,normalize(vec3(-.9,.4,-.6))),0.)*(.22+fresnel);
        float rough=clamp(m.properties.x,.04,1.);
        float metal=m.properties.y;
        float nh=max(dot(n,normalize(view+key)),0.);
        float spec=pow(nh,mix(150.,3.,rough*rough))*(1.15-.92*rough);
        vec3 reflectance=mix(vec3(.08),base,metal);
        vec3 reflection=mix(edgeLight[environment],direct[environment],.5+.5*reflect(-view,n).y);
        if (studio) {
            vec3 soft=vec3(.53,.54,.56)*(1.+.24*n.y);
            vec3 portrait=vec3(.68,.63,.57)*nl*sun;
            float edgeFacing=max(dot(n,normalize(vec3(-.8,.48,-.55))),0.);
            vec3 bounce=vec3(.18,.20,.23)*edgeFacing*(.32+fresnel);
            vec3 light=soft+portrait+bounce;
            if (softStudio) {
                // Wrap the broad key onto side planes and lift the shadow side.
                float wrapped=max(0.,(dot(n,key)+.35)/1.35);
                light=vec3(.74,.73,.72)*(1.+.21*n.y)
                     +vec3(.49,.46,.44)*wrapped*mix(.17,1.,sun)
                     +vec3(.21,.21,.22)*max(0.,dot(n,normalize(vec3(.8,.4,-.5))));
            }
            // Broad softbox reflection keeps polished faces legible between glints.
            float box=smoothstep(-.55,.55,reflect(-view,n).y);
            c=base*(1.+jitter)*light*(1.-.42*metal);
            c+=base*metal*mix(.26,.65,box)*(1.-.4*rough);
            if (softStudio && metal>0.) {
                // Darker reflected card on vertical planes, narrow bright lip
                // on upward-facing steps. Leave deep values and skin intact.
                float mid=smoothstep(.18,.52,max(base.r,max(base.g,base.b)));
                c*=1.-.22*metal*mid*(1.-abs(n.y));
                vec4 dist=vec4(uv.x,1.-uv.x,uv.y,1.-uv.y);
                float lip=dot(bevel,1.-smoothstep(vec4(0.),vec4(.39),dist));
                c+=vec3(.88,.95,1.)*metal*(1.-rough)*lip*(.11+.16*sun);
            }
            c+=reflectance*spec*sun*vec3(.95,.91,.85);
            c=(c+.025*fresnel*edgeFacing)*mix(softStudio ? .28 : .45,1.,ao)+base*.55*m.properties.z;
            // Roll off all channels together to preserve saturated material hues.
            float peak=max(max(c.r,c.g),c.b);
            float over=max(peak-.79,0.);
            if (over>0.) c*=(.79+.21*over/(.21+over))/peak;
        } else {
            c=base*(1.+jitter)*(fill+warm+rim)*ao*(1.-.63*metal);
            c+=reflectance*(spec*sun*direct[environment]+reflection*metal*(.87-.57*rough))*ao;
            c+=base*m.properties.z;
            c+=vec3(.04,.075,.09)*fresnel;
        }
        coverage=1.-clamp(m.properties.w,0.,1.)*(.92-.32*fresnel);
        if (boneColors && (!piece || (packedCell & 255u)<=32u)) {
            float bone=float((packedCell>>16)&255u);
            vec3 tint=.55+.44*cos(6.2831853*(bone*.618034+vec3(0.,.333,.667)));
            c=tint*(.64+.44*nl*sun)*ao;
            coverage=1.;
        } else if ((packedCell & 0x40000000u) != 0u) c=mix(c,vec3(.015,.85,1.15),.65);
        c *= 1.-seam*(edges ? .48 : softStudio ? .018 : .058);
    }
    color = vec4(c,coverage);
}
