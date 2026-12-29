layout(location=0) in vec2 uv;
layout(location=0) out vec4 fragColor;
layout(location=1) out vec4 suspended;
layout(location=2) out float plumeBlur;
layout(binding=1) uniform sampler2D terrain;
layout(binding=2) uniform sampler2D lighting;
layout(binding=3) uniform sampler2D pigment;
layout(binding=4) uniform sampler2D bedPaint;
layout(binding=5) uniform sampler2D plumePaint;
layout(binding=6) uniform sampler2D flecks;
layout(binding=7) uniform sampler2D displacement;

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
    float dye;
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
    vec4 paint=.76*texture(layer,pos)+.19*inner+.05*outer;
    float d=mass(paint);
    vec2 slope=(.44*fine+.56*broad)/(.72+d+.34*mass(outer));
    return Sheet(palette(paint.rgb),slope,d*oilMask(pos),clamp(paint.a/max(.0001,d),0.,1.),
                 dot(paint.rgb,vec3(.21,-.68,.89))/(d+.058));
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
    // The relative concentration of adjacent colors is carried by the
    // current. Its narrow transition zones stretch into threads when a
    // stream splits around a ridge. Filter the threads at pixel scale.
    float ribbon=14.*s.dye+1.6*thickness+1.3*s.z;
    float phase=3.7*ribbon+.83*sin(ribbon*1.64+fold);
    float fiber=cos(phase)*exp(-.27*pow(fwidth(phase),2.));
    float seam=highlight(sin(.81*ribbon+.17*fiber)-.53,.089,.81*fwidth(ribbon));
    float body=.79+.105*strands+.16*stripLight(line,.51)+.055*fiber;
    float edgeLine=highlight(sin(ribbon+.081*fiber)+.37,.116,fwidth(ribbon));
    vec3 cream=s.color*(body+.088*sin(ribbon)-.091*edgeLine);
    cream+=metal*mirror*(.54*pearl+.22*meniscus*shoulder+.085*seam);
    return mix(satin*(.45+.58*lit)*(.9+.26*s.z),cream*(.73+.29*lit),ub.material.x);
}
// Fixed in the rock, down to individual granules. Keep the finest layer
// below the Nyquist limit as the zoom and viewport change.
float granules(vec2 p) {
    vec2 i=floor(p), f=fract(p);
    vec4 x=i.x+vec4(0.,1.,0.,1.);
    vec4 y=i.y+vec4(0.,0.,1.,1.);
    vec4 a=fract(x*.1031), b=fract(y*.1030), c=fract(x*.0973);
    vec4 d=a*(b+33.33)+b*(c+33.33)+c*(a+33.33);
    vec4 v=fract((a+b+2.*d)*(c+d));
    f=f*f*(3.-2.*f);
    return mix(mix(v.x,v.y,f.x),mix(v.z,v.w,f.x),f.y)-.5;
}
// A contact line has a smooth wet side and a feathered dry side. Stretch
// the coordinate along the current before resolving the finer capillaries.
// This is a continuous pigment boundary across the entire landscape.
vec2 foldOil(vec2 q) {
    return vec2(granules(q),granules(q+vec2(1.8,7.3)));
}
struct Film {
    vec3 color;
    float stream;
    float metal;
};
Film wetFilm(vec2 pos, vec4 ground, vec4 light, float lit, Sheet bed, Sheet plume) {
    vec2 p=pos*vec2(16./9.,1.);
    float t=ub.clock.x;
    vec4 trace=texture(displacement,pos)*oilMask(pos);
    vec2 bottom=trace.xy*vec2(16./9.,1.);
    vec2 surface=trace.zw*vec2(16./9.,1.);
    float travel=.008*t*param(0);
    float phase=(param(8)-42.)*1.731;
    vec2 seed=3.4*vec2(sin(phase),cos(phase));
    float layer=bed.dye-.13;
    float swell=clamp(plume.amount,0.,1.);
    vec2 flow=mix(bottom,surface,.22+.44*swell);
    vec2 q=p+seed+vec2(travel,-.003*t)+.76*flow;
    // Slow, uneven shear pulls the two banks into different folds.
    vec2 stretch=foldOil(q*2.5-.014*t);
    q+=.134*stretch;
    vec2 tide=foldOil(q*3.2+vec2(.014,-.047)*t);
    q+=.164*tide;
    q+=.067*foldOil(q*8.1+vec2(.04,.031)*t);
    q+=.015*foldOil(q*22.);
    q+=.0043*foldOil(q*61.);
    q+=.0012*foldOil(q*137.);
    float broad=granules(q*3.7);
    float drift=granules(q*12.);
    float folds=granules(q*34.);
    float eddy=granules(q*79.);
    float lace=granules(q*181.);
    // Read liquid advection from both persistent paint layers. A rising
    // drop pushes the edge of the milk film aside and opens a soft gap.
    float transverse=dot(flow,normalize(vec2(-riverSlope(pos.x),1.)));
    float bank=ground.b+.077*broad+.026*drift+.006*layer+.006*swell*plume.dye;
    bank+=.0068*folds+.0021*eddy+.00077*lace+.95*transverse;
    float width=max(.016,.041+.038*stretch.x+.022*tide.y+.014*sin(pos.x*16.+.19*t));
    if (landscape()==2) {
        bank+=.115*stretch.y+.089*tide.x+.45*surface.y;
        width=.152+.102*tide.y+.08*stretch.x;
    } else if (landscape()==3) {
        // A smooth union at the confluence keeps the two banks joined
        // even where their signed distance fields face one another.
        float x=pos.x;
        float sx=riverSlope(x), ax=deltaSlope(x);
        float trunk=(pos.y-riverY(x))*inversesqrt(1.+sx*sx);
        float arm=(pos.y-deltaY(x))*inversesqrt(1.+ax*ax);
        float j=.478+.075*sin(phase);
        arm=mix(trunk,arm,smoothstep(j-.06,j+.04,x));
        float bend=bank-ground.b+.023*granules(q*9.1);
        float d1=abs(trunk+bend), d2=abs(arm+bend);
        float connection=max(0.,.035-abs(d1-d2));
        bank=min(d1,d2)-connection*connection/.14;
        width=.68*width+.011;
    }
    float lip=bank/width;
    float wet=1.-smoothstep(.55,1.35,abs(lip));
    float tip=smoothstep(.31,1.22,abs(lip));
    vec2 comb=vec2(q.x-.46*q.y,q.y+.46*q.x);
    comb.x+=.107*stretch.x+.039*tide.y-.17*abs(bank);
    float tuft=granules(comb*vec2(43.,10.))+.48*granules(comb*vec2(102.,20.));
    float hair=granules(comb*vec2(244.,12.))+.68*granules(comb*vec2(541.,21.));
    float fiber=hair+.39*granules(comb*vec2(1022.,39.));
    float edge=abs(lip)-1.+tip*(.53*tuft+.22*folds+.101*hair+.097*eddy+.064*lace);
    float wetSide=smoothstep(-.27,.36,lip);
    float filmWidth=.031+.11*wetSide;
    float cream=1.-smoothstep(-filmWidth,filmWidth,edge);
    float fringe=1.-smoothstep(.02,.71,abs(edge));
    // Successive folds inside the river follow a common interface. Clear
    // eddies cut through it, carrying a thin dark line around their rims.
    float path=lip+.14*layer+.12*drift+.051*folds+.024*eddy;
    float line=path+.038*sin(11.*path+4.3*broad)+.021*sin(18.8*path+drift);
    float silk=granules(vec2(q.x*3.7,line*6.4))+.38*granules(vec2(q.x*8.,line*24.));
    float ink=exp(-abs(line+.68+.16*broad)*7.);
    float streak=highlight(line+.64+.16*broad,.022,fwidth(line));
    float shine=highlight(line-.44+.17*broad,.036,fwidth(line));
    vec3 milky=ub.third.rgb*(.69+.084*silk+.119*drift+.081*broad+.064*shine);
    milky=mix(milky,ub.second.rgb*.40,.35*smoothstep(.13,1.25,abs(path)));
    milky*=1.-.48*ink-.19*streak;
    milky=mix(milky,bed.color*.75,.135+.17*smoothstep(.06,.88,layer));
    // Distinct concentrations of coarse and fine metal on opposite banks.
    // Large plates retain their color. Only the tilted faces flash gold.
    float flakes=granules(p*58.+tide)+.79*granules(p*137.+q*12.);
    float chips=granules(p*312.+q*38.)+.71*granules(p*741.);
    float dust=granules(p*1410.+q*23.);
    float massing=.29*ground.a+.42*drift+.24*folds+.17*tuft+.16*flakes+.096*chips+.07*dust;
    float islands=smoothstep(.36,.65,massing);
    float lode=smoothstep(.43,.59,massing+.18*hair+.18*chips+.16*dust);
    float shoulder=smoothstep(-.17,.14,bank);
    float striation=.62*granules(comb*vec2(53.,4.))+.49*hair+.35*tuft;
    float value=.42+.44*broad+.32*drift+.31*striation+.16*fiber+.275*chips+.32*dust;
    float mask=smoothstep(.02,.93,.29+.35*shoulder+.41*striation+.29*layer+.22*folds);
    vec3 base=mix(ub.tint.rgb,ub.second.rgb,mask);
    base*=max(.15,value)*(.81+.33*shoulder+.22*islands);
    float key=.74+.55*light.g+.21*lit*light.b;
    base*=key;
    base=mix(base,base*vec3(.6,.59,.57),smoothstep(.23,.57,ground.r));
    base+=vec3(.04,.034,.024)*light.a;
    base+=ub.third.rgb*(.105+.18*fringe)*max(0.,striation+.29*fiber-.16);
    float shineGold=clamp(lode*(.39+.95*chips+.61*dust+.62*light.b),0.,1.);
    vec3 gold=vec3(.93,.67,.305)*(.81+.35*lit);
    base=mix(base,gold,shineGold*clamp(param(13),0.,1.));
    // A brush of stray pigment at the waterline makes small tendrils and
    // openings without breaking the quiet expanse of oil in the middle.
    float combing=clamp(fringe*(.19+.43*tuft+.25*hair+.22*lace)*(.09+wetSide),0.,1.);
    vec3 color=mix(base,milky,clamp(cream+combing*(1.-cream),0.,1.));
    color*=1.-.39*(1.-wetSide)*exp(-abs(edge)*8.);
    color+=ub.third.rgb*(.037*highlight(edge-.10,.014,fwidth(edge))+.056*fringe*fiber);
    if (landscape()==2) {
        // Broad translucent sheets sliding across a nearly level pool.
        // A fold at the meeting of two feeds tapers into a thin dark seam.
        float fold=lip+.33*stretch.y+.16*layer;
        float seam=fold+.048*silk+.031*folds;
        float fringeNoise=tuft+.43*hair+.19*fiber;
        float border=abs(fold)-1.+.52*fringeNoise+.51*drift+.16*eddy;
        float spread=1.-smoothstep(-.093,.164,border);
        float stain=.29+.16*broad+.45*smoothstep(-.3,.68,bank+.17*tide.y);
        vec3 pool=mix(ub.tint.rgb,ub.second.rgb,stain)*(.94+.12*folds+.15*stretch.y);
        pool=mix(pool,gold,lode*.64*clamp(param(13),0.,1.));
        vec3 white=ub.third.rgb*(.82+.04*silk+.09*stretch.x);
        float depthFold=fold+.24*drift+.18*tuft+.096*folds+.052*eddy;
        float veil=clamp(.17+.39*spread+.17*drift+.21*layer
                         +.115*granules(vec2(depthFold*6.,q.x*5.)),0.,1.);
        color=mix(pool,white,veil);
        float feather=exp(-abs(border)*2.4);
        color+=white*(.14*tuft+.076*fiber)*feather;
        color=mix(color,ub.tint.rgb*.38,.7*exp(-3.*abs(seam+.18)));
        color=mix(color,white,.77*exp(-6.8*abs(seam-.076)));
        color+=white*.096*highlight(seam-.12,.02,fwidth(seam));
        float turn=depthFold+.22*sin(q.x*7.)-.91;
        color*=1.-.35*exp(-5.9*abs(turn+.22*stretch.y));
        color+=white*.102*exp(-14.*abs(turn+.14));
        color+=white*.057*highlight(turn+.07,.021,fwidth(turn));
        color+=.023*granules(p*713.);
        wet=spread;
    } else if (landscape()==3) {
        // Thread smaller rivulets through hollows between the two arms.
        float stream=smoothstep(.29,.66,ground.g)*smoothstep(.022,.094,abs(ground.b));
        float veins=stream*(1.-smoothstep(.13,.47,ground.r));
        float erosion=clamp(.23+.76*light.g+.35*light.b*lit,0.,1.);
        vec3 flanks=mix(base,ub.second.rgb,erosion*.59+.11*islands);
        flanks*=.55+erosion+.35*tuft;
        flanks=mix(flanks,ub.third.rgb*(.61+.22*silk),.79*veins);
        color=mix(flanks,color,smoothstep(.0,.72,wet+.61*fringe));
        color*=.82+.18*key;
    }
    return Film(color,wet,clamp(lode+.64*islands,0.,1.));
}
// Move the lens along the valley without changing any simulation
// coordinates or exposing the outer boundary of the oil.
vec2 cameraOffset(float t) {
    vec2 margin=max(vec2(0.),vec2(.962)-worldUV(vec2(1.)));
    float x=margin.x*sin(.113*t);
    float y=riverY(.5+x)-riverY(.5)+.026*sin(.169*t);
    return vec2(x,margin.y*tanh(y/max(.001,margin.y)))*ub.material.w;
}
void main() {
    vec2 world=worldUV(uv)+cameraOffset(ub.clock.x);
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
    float mineral=ub.material.x;
    float height=ground.r;
    float key=visible(height,light.r);
    vec2 axis=vec2(cos(radians(param(10))),sin(radians(param(10))));

    // The upper current refracts the lower one and casts a displaced shadow.
    // Both concentrations live in world coordinates, unlike the flake pass.
    Sheet plume=readSheet(plumePaint,samplePos);
    bool suspension=landscape()==4;
    float upper=.68*(1.-exp(-1.46*plume.amount));
    upper*=1.-.81*mineral;
    if (suspension) upper=.87*(1.-exp(-.81*plume.amount));
    vec2 under=samplePos+plume.slope*upper*.003*glass/metric;
    Sheet bed=readSheet(bedPaint,under);
    float lower=1.-exp(-(.84+.57*mineral)*bed.amount);
    lower*=mix(1.,.54+.46*smoothstep(.22,.98,bed.amount),mineral);
    vec2 shift=axis/metric*min(.14,.20/max(.1,tan(radians(param(11)))));
    vec2 castPos=samplePos+shift*.45;
    vec4 caster=texture(plumePaint,castPos)*oilMask(castPos);
    float transmission=1.-.39*param(9)*smoothstep(.03,.38,caster.a/max(.001,mass(caster))-height)
                      *(1.-exp(-mass(caster)*1.1));
    float edge=1.-smoothstep(.13,.95,length(p+vec2(.145,.08)));
    float exposure=mix(.55+.55*edge,.98+.11*edge,mineral);
    float albedo=clamp(.81+.27*(ground.a-.5)+.62*height,.35,1.22);
    vec3 rock=(vec3(.052,.051,.055)+vec3(.62,.615,.62)*light.g
             +key*light.b*vec3(.87,.775,.66)*transmission)*albedo;
    rock*=.21+.47*smoothstep(.085,.295,height);

    Film film=Film(vec3(0.),0.,0.);
    if (!suspension)
        film=wetFilm(samplePos,ground,light,key*transmission,bed,plume);
    float bedKey=visible(max(height,bed.z),light.r)*transmission;
    float plumeKey=visible(max(height,plume.z),light.r);
    // The longest path through pigment is in the trough, where light
    // returns through the bottom sheet twice. Leave the plumes luminous.
    vec3 dye=shadeSheet(bed,axis,ripple,p,bedKey);
    dye*=1.-mineral*.38*smoothstep(.72,2.39,bed.amount);
    vec3 col=mix(rock,dye,lower);
    float opacity=suspension ? 0. : smoothstep(0.,.92,mineral)*oilMask(samplePos);
    col=mix(col,film.color,opacity);
    vec3 high=shadeSheet(plume,axis,ripple,p,plumeKey)*exposure;

    // Split the granular luster into a low-contrast satin texture and rare
    // bright glints. Suppress flashes buried underneath a suspended sheet.
    vec2 st=screenUV(samplePos);
    float coverage=oilMask(samplePos);
    vec4 raw=texture(pigment,st)*coverage;
    vec3 mean=raw.gba/max(.001,raw.r);
    vec3 tint=mix(ub.tint.rgb,bed.color,smoothstep(.0,.15,bed.amount));
    tint=mix(tint,plume.color,upper);
    if (suspension) {
        // Metallic flakes in clear oil. The optical depth of the two
        // advected particle sheets determines the gaps between clouds.
        vec3 gold=vec3(.93,.705,.314);
        vec3 alloy=mix(gold,tint,.32);
        vec4 trace=texture(displacement,samplePos);
        vec2 fold=(samplePos+trace.zw)*metric;
        float fleck=granules(fold*924.)+.55*granules(fold*1540.);
        vec3 lowerMetal=mix(dye,alloy,.67)*(.43+.17*fleck+.18*bedKey);
        col=mix(.085*rock,lowerMetal,1.-exp(-.74*bed.amount));
        high=mix(high,gold,.61)*(.44+.22*plumeKey+.36*fleck);
        col+=alloy*(1.-exp(-raw.r*.75))*(.17+.32*mean.y);
        tint=alloy;
    }
    float flakes=(1.-exp(-raw.r*1.65))*(1.-upper*smoothstep(.01,.23,plume.z-mean.x));
    float sparkle=param(12)*(.37+.63*param(13));
    sparkle*=mix(1.,(.56+.96*film.metal)*(1.-.86*film.stream),opacity);
    if (landscape()==2) sparkle*=.43;
    if (suspension) sparkle*=1.78;
    float glimmer=1.-exp(-.92*mean.y);
    float grain=flakes*(glimmer-.045);
    col*=1.+clamp(1.48*grain*sparkle,-.38,.68);
    vec3 silver=mix(mix(tint,vec3(1.),.65),vec3(1.,.84,.54),opacity);
    col+=silver*flakes*(.16*glimmer+.69*smoothstep(.31,1.55,mean.y))
            *sparkle*(.36+.64*clamp(mean.z,0.,1.));
    col+=tint*.058*flakes*(1.-.94*max(lower,upper));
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
    col+=glass*vec3(1.,.88,.76)*glint*(suspension ? .018 : .17);
    // The camera sees two depths through translucent pigment. Integrate
    // their light separately before compositing so lifting a drop above
    // the plane of focus never blurs the details underneath it.
    float focalHeight=mix(height,max(height,bed.z),lower);
    focalHeight=mix(focalHeight,.114+.66*height+.023*bed.dye,opacity);
    fragColor=vec4(max(col,vec3(0.)),defocusAt(focalHeight)*ub.lens.w);
    suspended=vec4(high*upper,upper);
    plumeBlur=abs(defocusAt(max(height,plume.z)))*ub.lens.w;
}
