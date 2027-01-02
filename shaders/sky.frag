#version 460 core
uniform vec2 resolution;
uniform mat3 camera;
uniform vec3 origin;
uniform vec2 lens;
uniform int environment;
uniform mat4 floorProj;
uniform vec4 contacts[4];
layout(binding=0) uniform sampler2DShadow shadowMap;
out vec4 color;

float hash(vec2 p) {
    vec3 a = fract(p.xyx * vec3(.1031,.1030,.0973));
    a += dot(a,a.yzx+33.33);
    return fract((a.x+a.y)*a.z);
}
float noise(vec2 p) {
    vec2 i=floor(p), f=fract(p);
    f=f*f*(3.-2.*f);
    return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+1.),f.x),f.y);
}
float cloud(vec2 p) {
    float total=0., a=.5;
    for(int i=0;i<7;i++) {
        total+=a*noise(p);
        p = mat2(1.75,1.1,-1.1,1.75)*p+13.5;
        a*=.52;
    }
    return total;
}
vec3 stars(vec2 p,float scale,float chance,float size) {
    vec2 cell=floor(p*scale);
    float h=hash(cell);
    if (h>chance) return vec3(0);
    vec2 offset=vec2(hash(cell+14.2),hash(cell+3.7));
    vec2 d=(fract(p*scale)-.15-.7*offset)/scale*resolution.y;
    float r=length(d);
    float lum=.15+.9*pow(1.-h/chance,3.);
    float b=exp(-r*r/(size*size))+.085*exp(-r/(size*3.));
    if (lum>.83 && size>1.)
        b+=.34*(exp(-abs(d.x)*2.)+exp(-abs(d.y)*2.))*exp(-r*.15)+.1*exp(-r*.06);
    return mix(vec3(.45,.68,1.),vec3(1.,.81,.62),offset.y)*lum*b;
}

vec3 field(vec2 p, float haze) {
    return stars(p,186.,.27,.57)*(.48+haze*1.3)
          + stars(p+8.,75.,.31,.79)*(.60+haze*.6)
          + stars(p+2.,19.,.24,1.35);
}
// Sample the character-only shadow on an infinite floor. Offsets lie on
// the receiver plane so a low key does not stripe the seamless sweep.
float floorShadow(vec2 p) {
    float r=length(p);
    if (r>=40.) return 0.;
    vec3 coord=(floorProj*vec4(p.x,0.,p.y,1.)).xyz*.5+.5;
    coord.z-=.0003;
    float radius=.85+.011*r*r;
    vec2 d=vec2(1.,0.);
    float blocked=0.;
    for (int i=0;i<24;++i) {
        vec2 q=d*(radius*sqrt((float(i)+.5)/24.));
        vec3 samplePos=coord+.5*(floorProj[0].xyz*q.x+floorProj[2].xyz*q.y);
        blocked+=1.-texture(shadowMap,samplePos);
        d=mat2(-.73737,.67549,-.67549,-.73737)*d;
    }
    return blocked/24.*(.28-.20*smoothstep(3.,21.,r))*(1.-smoothstep(19.,40.,r));
}
// At level orthographic angles the receiver is edge-on. Project only
// grounded sole spans onto the baseline, fading down into the sweep.
float contact(vec3 eye, vec3 ray) {
    bool level=lens.y>0. && abs(ray.y)<.00001;
    if (level ? (eye.y>0. || eye.y<-.8) : (eye.y<=0. || ray.y>=0.)) return 0.;
    vec2 p=level ? eye.xz : eye.xz-ray.xz*(eye.y/ray.y);
    float shade=0.;
    for (int i=0;i<4;i++) {
        vec2 halfSize=contacts[i].zw;
        if (halfSize.x==0.) continue;
        vec2 delta=p-contacts[i].xy;
        if (level) {
            vec2 right=camera[0].xz;
            float x=abs(dot(right,delta))/(dot(abs(right),halfSize)+.7);
            shade=max(shade,.24*(1.-smoothstep(.48,1.2,x))*exp(-8.*eye.y*eye.y));
        } else {
            vec2 d=delta/(halfSize+.65);
            shade=max(shade,.23*(1.-smoothstep(.52,1.32,length(d))));
        }
    }
    return shade;
}
void main() {
    vec2 uv=(gl_FragCoord.xy-.5*resolution)/resolution.y;
    if (environment < 0) {
        vec3 offset=camera*vec3(uv*lens.x,0.);
        vec3 eye=origin+offset*lens.y;
        vec3 ray=lens.y>0. ? -camera[2] : offset-camera[2];
        vec3 wall;
        if (environment==-2) {
            wall=vec3(.858,.861,.865)+.018*smoothstep(.15,.46,-uv.y)-.022*dot(uv,uv);
            wall*=1.-contact(eye,ray);
            if (eye.y>0. && ray.y<0.)
                wall*=1.-floorShadow(eye.xz-ray.xz*(eye.y/ray.y));
        } else {
            vec2 d=(uv-vec2(-.045,.095))*vec2(1.35,1.);
            wall=mix(vec3(.105,.115,.135),vec3(.385,.393,.40),exp(-3.7*dot(d,d)));
            wall+=vec3(.065,.061,.055)*smoothstep(.19,.5,-uv.y);
            // The turntable ends three cells below the soles.
            if (eye.y>-3. && ray.y<0.) {
                float radius=length(eye.xz-ray.xz*((eye.y+3.)/ray.y));
                wall*=.55+.45*smoothstep(24.,39.,radius);
            }
        }
        color=vec4(wall+(hash(gl_FragCoord.xy)-.5)/255.,1.);
        return;
    }
    vec3 dir=normalize(camera * vec3(uv,-1.35));
    // Continuous direction coordinates keep the sky seamless during a full
    // orbit. Fade between planar star fields before they stretch at the poles.
    vec2 p=dir.xy*1.45 + vec2(.12*(dir.z+1.),.20);
    float gas=cloud(p*4.2+7.);
    float dust=cloud(p*13.5+3.*gas);
    if (environment!=0) {
        float h=clamp(.48+uv.y,0.,1.);
        float vignette=1.-.55*smoothstep(.3,1.,length(uv));
        vec3 scene;
        if (environment==1) {
            scene=mix(vec3(.89,.83,.72),vec3(.26,.61,.92),smoothstep(.16,.97,h));
            scene+=vec3(.25,.22,.18)*smoothstep(.47,.8,gas)*h;
        } else if (environment==2) {
            vec2 brick=p*vec2(4.,8.);
            brick.x+=.5*mod(floor(brick.y),2.);
            vec2 gap=abs(fract(brick)-.5);
            float stone=1.-smoothstep(.45,.49,max(gap.x,gap.y));
            float flame=exp(-5.*length(vec2(abs(uv.x)-.37,uv.y-.02)));
            scene=vec3(.08,.055,.061)+vec3(.95,.35,.09)*flame*(.45+gas);
            scene*=.55+.45*stone+.16*dust;
        } else if (environment==3) {
            float rays=noise(vec2(uv.x*22./(1.6-h),2.));
            scene=mix(vec3(.012,.055,.15),vec3(.02,.62,.72),h*h);
            scene+=vec3(.16,.42,.42)*rays*h*h+stars(p,68.,.08,1.3)*.38;
        } else {
            scene=vec3(.032,.019,.098)+vec3(.30,.06,.51)*gas*gas;
            scene+=vec3(.015,.58,.46)*pow(dust,3.)+vec3(.15,1.,.82)*stars(p,34.,.23,2.4);
        }
        color=vec4(scene*vignette,1);
        return;
    }
    float band=p.y-.39*p.x-.065+.41*(gas-.48);
    float haze=exp(-abs(band)*6.);
    float ridge=pow(max(0.,dust+.38*gas-.38),2.);
    vec3 sky=vec3(.016,.029,.068)+vec3(.014,.041,.078)*gas;
    vec3 tint=mix(vec3(.36,.23,.56),vec3(.105,.39,.73),smoothstep(-.22,.24,p.x));
    sky+=tint*haze*(.11+ridge*2.);
    sky+=vec3(.22,.43,.62)*exp(-length((p-vec2(.34,.21))*vec2(3.2,6.)))*ridge*1.8;
    sky+=vec3(.08,.2,.29)*exp(-length(uv*vec2(3.,2.4)))*.8;
    vec3 w=smoothstep(vec3(.42),vec3(.82),abs(dir));
    w/=dot(w,vec3(1.));
    if(w.z>0.) sky+=w.z*field(p,haze);
    if(w.x>0.) sky+=w.x*field(dir.yz*1.45+1.,haze);
    if(w.y>0.) sky+=w.y*field(dir.xz*1.45-1.,haze);
    sky*=1.-.55*smoothstep(.36,1.12,length(uv));
    float glow=exp(-length((uv+vec2(0,.365))*vec2(2.4,10.))*2.);
    sky+=vec3(.04,.32,.58)*glow;
    color=vec4(sky,1);
}
