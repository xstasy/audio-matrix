layout(location=0) in vec2 uv;
layout(location=0) out vec4 fragColor;
layout(binding=1) uniform sampler2D terrain;
layout(binding=2) uniform sampler2D lighting;
layout(binding=3) uniform sampler2D pigment;
layout(binding=4) uniform sampler2D bedPaint;
layout(binding=5) uniform sampler2D plumePaint;
layout(binding=6) uniform sampler2D flecks;

float visible(float h,float barrier) {
    return mix(1.,smoothstep(-.012,.008,h-barrier),param(9));
}
float stripLight(float d,float softness) {
    return exp(-d*d/(softness*softness));
}
// Convolve a narrow wet boundary with a pixel-sized footprint.
float highlight(float d,float width,float footprint) {
    float filtered=sqrt(width*width+footprint*footprint/6.);
    return stripLight(d,filtered)*width/filtered;
}
float oilMask(vec2 p) {
    vec2 border=.5-abs(p-.5);
    return smoothstep(0.,.045,min(border.x,border.y));
}
float peak(vec3 c) {
    return max(c.r,max(c.g,c.b));
}
float mass(vec4 paint) {
    return dot(paint.rgb,vec3(1.));
}
// The conserved quantities are pigment concentrations. Preserve the
// dominant color in fine ribbons and compensate for dimming at a blend.
vec3 palette(vec3 w) {
    w*=w;
    w/=max(.0000001,dot(w,vec3(1.)));
    vec3 c=ub.tint.rgb*w.r+ub.second.rgb*w.g+ub.third.rgb*w.b;
    float target=dot(w,vec3(peak(ub.tint.rgb),peak(ub.second.rgb),peak(ub.third.rgb)));
    return c*mix(1.,target/max(.001,peak(c)),.57);
}

struct Sheet {
    vec3 color;
    vec2 slope;
    float amount;
    float z;
};
// Use two scales of the optical depth gradient. The broad slope rolls
// across a stream and the narrow one catches its fine folds.
vec4 ring(sampler2D layer,vec2 pos,vec2 r,out vec2 slope) {
    vec4 a=texture(layer,pos+r);
    vec4 b=texture(layer,pos-r);
    vec4 c=texture(layer,pos+vec2(r.x,-r.y));
    vec4 d=texture(layer,pos+vec2(-r.x,r.y));
    vec4 depth=vec4(1.,1.,1.,.55);
    float diagonal=dot(b-a,depth),crossing=dot(d-c,depth);
    slope=.25*vec2(diagonal+crossing,diagonal-crossing);
    return .25*(a+b+c+d);
}
Sheet readSheet(sampler2D layer,vec2 pos) {
    vec2 px=1./vec2(textureSize(layer,0));
    vec2 fine,broad;
    vec4 inner=ring(layer,pos,px*1.15,fine);
    vec4 outer=ring(layer,pos,px*3.1,broad);
    vec4 paint=.46*texture(layer,pos)+.39*inner+.15*outer;
    float d=mass(paint);
    vec2 slope=(.44*fine+.56*broad)/(.72+d+.34*mass(outer));
    return Sheet(palette(paint.rgb),slope,d*oilMask(pos),clamp(paint.a/max(.0001,d),0.,1.));
}

// Pigment scatters a broad reflection. The clear oil forming a meniscus
// around the edge of a finger catches a much narrower highlight.
vec3 shadeSheet(Sheet s,vec2 axis,vec2 ripple,vec2 p,float lit) {
    vec2 side=vec2(-axis.y,axis.x);
    float thickness=log(1.+s.amount);
    float fold=2.28*thickness+4.3*s.z+dot(p,axis)*7.+.56*dot(ripple,side);
    vec2 tilt=.98*s.slope+.044*ripple+.106*axis*sin(fold)+.065*side*cos(1.47*fold);
    vec3 n=normalize(vec3(tilt,1.));
    vec3 reflection=reflect(vec3(0.,0.,-1.),n);
    float u=dot(reflection.xy,axis);
    float v=dot(reflection.xy,side);
    float line=u+.23*v-.36*cos(radians(param(11)))+.093*reflection.z;
    float rim=u-.27*v+.52;
    float strands=.5+.5*cos(6.8*thickness+2.6*u+8.*s.z);
    float fill=.21+.31*stripLight(line,.51)+.13*stripLight(v-.56,.39);
    float pearl=.18*stripLight(line,.22)+.10*stripLight(rim,.17);
    float edge=smoothstep(.044,.25,length(s.slope));
    float meniscus=edge*highlight(s.amount-.51,.145,fwidth(s.amount));
    float shoulder=.28+.72*stripLight(u-.53,.47);
    vec3 mirror=mix(s.color,vec3(1.),.63);
    vec3 brushed=s.color*(.07*s.color+fill*(.7+.32*strands));
    float metal=param(13);
    vec3 satin=mix(.44*s.color,brushed,min(metal,1.));
    satin+=metal*mirror*(pearl*(.32+.68*strands)+.72*meniscus*shoulder);
    return satin*(.45+.58*lit)*(.9+.26*s.z);
}
void main() {
    vec2 world=worldUV(uv);
    float t=ub.clock.x;
    vec2 metric=vec2(16./9.,1.);
    vec2 p=(world-.5)*metric;
    float glass=param(14);
    vec2 ripple=sin(vec2(13.*p.y-3.*p.x,11.*p.x+8.*p.y)+vec2(.26,-.35)*t);
    ripple+=.36*sin(vec2(47.*p.x+31.*p.y,-35.*p.y)+ripple*2.+.52*t);
    vec2 samplePos=world+ripple*.00064*glass/metric;
    vec2 rockPos=terrainUV(samplePos);
    vec4 ground=texture(terrain,rockPos);
    vec4 light=texture(lighting,rockPos);
    // Keep the pigment in focus. Soften only the underlying stone, keeping
    // the original height of the light barrier for the suspended layers.
    vec2 blur=(1.78-1.37*ground.r)/vec2(textureSize(lighting,0));
    vec2 crossBlur=vec2(blur.x,-blur.y);
    vec4 surroundings=.25*(texture(lighting,rockPos+blur)+texture(lighting,rockPos-blur)
                    +texture(lighting,rockPos+crossBlur)+texture(lighting,rockPos-crossBlur));
    light.gb=mix(light.gb,surroundings.gb,.71);
    float height=ground.r;
    float key=visible(height,light.r);
    vec2 axis=vec2(cos(radians(param(10))),sin(radians(param(10))));

    // The upper current refracts the lower one and casts a displaced shadow.
    // Both concentrations live in world coordinates, unlike the flake pass.
    Sheet plume=readSheet(plumePaint,samplePos);
    float upper=.77*(1.-exp(-1.31*plume.amount));
    vec2 under=samplePos+plume.slope*upper*.003*glass/metric;
    Sheet bed=readSheet(bedPaint,under);
    float lower=1.-exp(-.84*bed.amount);
    vec2 shift=axis/metric*min(.14,.20/max(.1,tan(radians(param(11)))));
    vec2 castPos=samplePos+shift*.45;
    vec4 caster=texture(plumePaint,castPos)*oilMask(castPos);
    float transmission=1.-.39*param(9)*smoothstep(.03,.38,caster.a/max(.001,mass(caster))-height)
                      *(1.-exp(-mass(caster)*1.1));
    float edge=1.-smoothstep(.13,.95,length(p+vec2(.145,.08)));
    float exposure=.44+.66*edge;
    float albedo=clamp(.81+.27*(ground.a-.5)+.62*height,.35,1.22);
    vec3 rock=(vec3(.052,.051,.055)+vec3(.62,.615,.62)*light.g
             +key*light.b*vec3(.87,.775,.66)*transmission)*albedo;
    rock*=.21+.47*smoothstep(.085,.295,height);

    float bedKey=visible(max(height,bed.z),light.r)*transmission;
    float plumeKey=visible(max(height,plume.z),light.r);
    vec3 col=mix(rock,shadeSheet(bed,axis,ripple,p,bedKey),lower);
    col=mix(col,shadeSheet(plume,axis,ripple,p,plumeKey),upper);

    // Split the granular luster into a low-contrast satin texture and rare
    // bright glints. Suppress flashes buried underneath a suspended sheet.
    vec2 st=screenUV(samplePos);
    float coverage=oilMask(samplePos);
    vec4 raw=texture(pigment,st)*coverage;
    vec3 mean=raw.gba/max(.001,raw.r);
    vec3 tint=mix(ub.tint.rgb,bed.color,smoothstep(.0,.15,bed.amount));
    tint=mix(tint,plume.color,upper);
    float flakes=(1.-exp(-raw.r*1.65))*(1.-upper*smoothstep(.01,.23,plume.z-mean.x));
    float sparkle=param(12)*(.37+.63*param(13));
    float glimmer=1.-exp(-.92*mean.y);
    float grain=flakes*(glimmer-.126);
    col*=1.+clamp(1.48*grain*sparkle,-.38,.68);
    vec3 silver=mix(tint,vec3(1.),.65);
    col+=silver*flakes*(.16*glimmer+.69*smoothstep(.31,1.55,mean.y))
            *sparkle*(.36+.64*clamp(mean.z,0.,1.));
    col+=tint*.13*flakes*(1.-.94*max(lower,upper));
    col*=exposure;

    // A dense column masks glints from the flakes underneath. Preserve the
    // isolated highlights without bleaching the center of a vortex.
    vec4 points=texture(flecks,st)*coverage;
    points/=1.+.15*raw.r+.29*points.a;
    vec3 bokeh=ub.tint.rgb*points.r+ub.second.rgb*points.g+ub.third.rgb*points.b;
    col+=sparkle*(mix(bokeh,vec3(mass(points)),.27)+points.a*mix(tint,vec3(1.),.83));

    // The softbox is reflected only at the grazing edge of the cover.
    float sheen=dot((uv-.5)*vec2(16./9.,1.),normalize(vec2(.54,1.)))*.70+.555+.003*ripple.x;
    float glint=.24*stripLight(sheen,.093)+.37*stripLight(sheen,.017)
               +.4*stripLight(sheen-.025,.0045)+.28*stripLight(sheen+.011,.003);
    col+=glass*vec3(1.,.88,.76)*glint*.65;
    col*=ub.view.z;
    vec3 top=max(col-.78,vec3(0.));
    col=min(col,vec3(.78))+.22*(1.-exp(-top/.22));
    fragColor=vec4(max(col,vec3(0.)),1.);
}
