layout(location=0) in vec2 uv;
layout(location=0) out vec4 fragColor;
layout(binding=1) uniform sampler2D terrain;
layout(binding=2) uniform sampler2D lighting;
layout(binding=3) uniform sampler2D pigment;

// Four bilinear footprints cover each ring of suspended material. All the
// bands are drawn from the moving particles, including the sharp glints.
vec4 ring(vec2 pos,vec2 r) {
    return .25*(texture(pigment,pos+r)+texture(pigment,pos-r)
                +texture(pigment,pos+vec2(r.x,-r.y))
                +texture(pigment,pos+vec2(-r.x,r.y)));
}
float visible(float h,float barrier) {
    return mix(1.,smoothstep(-.012,.008,h-barrier),param(9));
}
float stripLight(float d,float softness) {
    return exp(-d*d/(softness*softness));
}
float oilMask(vec2 p) {
    vec2 border=.5-abs(p-.5);
    return smoothstep(0.,.045,min(border.x,border.y));
}
void main() {
    vec2 world=worldUV(uv);
    float t=ub.clock.x;
    vec2 metric=vec2(16./9.,1.);
    vec2 p=(world-.5)*metric;
    float glass=param(14), metal=param(13);
    // Very low amplitude warping in the clear surface. Retain the geometry
    // of the generated ridgelines beneath the surface.
    vec2 ripple=sin(vec2(13.*p.y-3.*p.x,11.*p.x+8.*p.y)+vec2(.26,-.35)*t);
    ripple+=.36*sin(vec2(47.*p.x+31.*p.y,-35.*p.y)+ripple*2.+.52*t);
    vec2 samplePos=world+ripple*.00064*glass/metric;
    vec2 st=screenUV(samplePos);
    vec2 px=1./vec2(textureSize(pigment,0));
    float coverage=oilMask(samplePos);
    vec4 raw=texture(pigment,st)*coverage;
    vec4 cloud=ring(st,px*1.12)*coverage;
    vec4 soft=ring(st,px*3.4)*coverage;
    vec4 paint=.56*raw+.32*cloud+.12*soft;
    float density=max(0.,paint.r);
    vec3 mean=paint.gba/max(density,.0001);
    vec4 ground=texture(terrain,terrainUV(samplePos));
    vec4 light=texture(lighting,terrainUV(samplePos));
    float height=ground.r;
    float z=max(mean.x,height);
    float key=visible(height,light.r);
    float lit=clamp(mean.z,0.,1.);

    // A suspended sheet attenuates the key over the stone underneath it.
    // Use the optical depth of the cloud rather than hard speckled shadows.
    vec2 direction=vec2(cos(radians(param(10))),sin(radians(param(10))))/metric;
    vec2 shift=direction*min(.14,.20/max(.1,tan(radians(param(11)))));
    vec2 castPos=samplePos+shift*.45;
    vec4 caster=ring(screenUV(castPos),px*3.)*oilMask(castPos);
    float transmission=1.-.27*param(9)*smoothstep(.06,.45,caster.g/max(.001,caster.r)-height)
                      *(1.-exp(-caster.r*.85));
    float edge=1.-smoothstep(.13,.95,length(p+vec2(.145,.08)));
    float exposure=.44+.66*edge;
    float albedo=clamp(.81+.64*(ground.a-.5)+.62*height,.35,1.22);
    vec3 rock=(vec3(.052,.051,.055)+vec3(.62,.615,.62)*light.g
             +key*light.b*vec3(.87,.775,.66)*transmission)*albedo;
    rock*=.34+.66*smoothstep(.085,.295,height);

    // The light test is performed on individual flakes before projection.
    // Estimate the facing of a fold from the optical depth gradient along
    // the key. Relative density retains fine streaks even in saturated bands.
    vec3 color=ub.tint.rgb;
    vec3 bronze=color*color*vec3(.49,.38,.34);
    vec3 champagne=mix(color,vec3(1.),.7);
    vec2 stepKey=direction*metric*px*2.4;
    if (ub.view.w>.5) stepKey.y=-stepKey.y;
    float a=texture(pigment,st-stepKey).r;
    float b=texture(pigment,st+stepKey).r;
    float fold=(a-b)/(a+b+.9);
    float fiber=(raw.r-cloud.r)/(.8+raw.r+cloud.r);
    float thickness=log(1.+density);
    float mass=density/(density+1.25);
    float mist=1.-exp(-soft.r*.35);
    float flakes=raw.b/max(.001,raw.r);
    float crest=.5+.5*cos(4.4*thickness+2.7*fold+mean.y*4.+z*6.);
    float shine=clamp(.17+.64*mean.y+.24*crest+.36*fold+.57*fiber,0.,1.);
    float sparkle=param(12)*smoothstep(.58,.97,flakes)*(1.-exp(-raw.r*1.7))
                  *(.36+.85*smoothstep(.01,.5,fiber));
    vec3 satin=mix(bronze,color,clamp(shine*metal,0.,1.));
    satin+=pow(shine,4.)*champagne*metal*(.48+.82*mass);
    vec3 flecks=champagne*sparkle*(.38+metal);
    float energy=(.42+.67*lit)*(.76+.36*z);
    vec3 col=rock*(1.-.80*mass)+energy*(mass*satin+flecks+.13*mist*bronze);
    col+=color*light.a*.095*mist;
    col*=exposure;

    // The softbox is reflected only at the grazing edge of the cover.
    float sheen=dot((uv-.5)*vec2(16./9.,1.),normalize(vec2(.54,1.)))*.70+.555+.003*ripple.x;
    float glint=.24*stripLight(sheen,.093)+.37*stripLight(sheen,.017)
               +.4*stripLight(sheen-.025,.0045)+.28*stripLight(sheen+.011,.003);
    col+=glass*vec3(1.,.88,.76)*glint;
    col*=ub.view.z;
    vec3 top=max(col-.78,vec3(0.));
    col=min(col,vec3(.78))+.22*(1.-exp(-top/.22));
    fragColor=vec4(max(col,vec3(0.)),1.);
}
