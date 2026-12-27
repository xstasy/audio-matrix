// Unit discs projected onto a hemisphere. Evaluate the material in object space.
mat2 rot(float u) { return mat2(cos(u),sin(u),-sin(u),cos(u)); }
float seed(vec2 p) {
    vec3 a=fract(p.xyx*vec3(.1227,.1672,.1551));
    a+=dot(a,a.yzx+26.13);
    return fract((a.x+a.z)*a.y);
}
float noise(vec2 p) {
    vec2 q=floor(p), a=fract(p);
    a=a*a*(3.-2.*a);
    return mix(mix(seed(q),seed(q+vec2(1,0)),a.x),mix(seed(q+vec2(0,1)),seed(q+1.),a.x),a.y);
}
float glow(float x,float w) {
    float u=abs(x)/max(1.3/resolution.y,w);
    return 1./(1.+u*u)+.14*exp(-.14*u);
}
float surfaceMask(float h) { return 1.-smoothstep(.994,1.002,h); }
vec3 normalAt(vec2 p) {
    return normalize(vec3(p,sqrt(max(.0001,1.-dot(p,p)))));
}
vec3 studio(vec3 n,vec3 base) {
    float diff=max(0.,dot(n,vec3(-.53,.65,.54)));
    vec3 q=reflect(vec3(0.,0.,-1.),n);
    float spot=max(0.,dot(q,vec3(-.49,.69,.53)));
    float side=pow(max(0.,-q.y),14.)*.58;
    float rim=pow(max(0.,1.-n.z),3.);
    vec3 white=mix(base,vec3(1.),.73);
    return base*(.085+.71*diff+.85*rim)+white*(pow(spot,32.)+side+.24*rim);
}
vec3 ball(vec2 q,vec3 base) {
    vec3 n=normalAt(q);
    vec3 v=reflect(vec3(0.,0.,-1.),n);
    float stripe=sin(8.*v.x+3.*sin(4.*v.y+t*.74));
    vec3 sheen=palette(.14*stripe+.34*v.y+.09*t);
    return studio(n,base)+sheen*(.12+.38*pow(abs(stripe),8.))*(.55+.6*level);
}
vec3 scene(vec2 p,vec2 uv,int id) {
    float a=param(0), b=param(1), c=param(2), d=param(3);
    float r=max(length(p),.001), theta=atan(p.y,p.x+.00001);
    // Mirror the logarithmic pitch scale around the rim, without a discontinuity at ±π.
    float hit=react(abs(theta)/PI);
    vec3 col=(vec3(.011,.013,.024)+.079*tint*exp(-1.46*r*r));
    vec3 pearl=mix(tint,vec3(1.),.72);
    if (id==0) { // Neon Orb: wavering luminous latitudes
        float swell=.68+.08*bass+.09*c*sin(7.*theta+t)+b*(.06*sin(31.*theta-t)+.1*hit);
        vec2 q=p/swell;
        vec3 n=normalAt(q);
        n.yz=rot(.32*t)*n.yz;
        float field=(n.y+.12*sin(n.x*5.+t+n.z*3.)+.04*mid)*a*.48;
        float latitude=react(.5+.5*n.y);
        float lines=glow(fract(field+.5)-.5,(.056+.032*latitude)*d)*(1.-smoothstep(.17,.59,fwidth(field)));
        col+=palette(.24*n.x+.26*n.y)*(.075+lines)*surfaceMask(length(q));
        col+=tint*glow(r-swell,.005*d)*(.84+beat)+pearl*.13*exp(-9.*abs(r-swell));
    } else if (id==1) { // Spectrum Sphere: a mirrored ball with an equalizer silhouette
        float h=.57*sqrt(b);
        vec3 n=normalAt(p/h);
        vec2 tile=vec2(atan(n.x,n.z)/TAU+t*.041,asin(clamp(n.y,-1.,1.))/PI)*vec2(c,d);
        vec2 local=abs(fract(tile)-.5);
        float strength=react(fract((floor(tile.x)+.5)/c));
        float face=1.-smoothstep(.39,.493,max(local.x,local.y));
        vec3 material=palette(.45*strength+.23*n.y);
        col=mix(col,studio(n,material)*face+material*face*strength*.53,surfaceMask(r/h));
        float k=(theta/TAU+.5)*round(c);
        float pitch=(floor(k)+.5)/round(c);
        float reach=h+.028+a*.119*max(spec(pitch),react(pitch));
        float bar=(1.-smoothstep(.28,.46,abs(fract(k)-.5)))*smoothstep(h-.008,h+.008,r);
        col+=palette(.19*sin(theta))*bar*(1.-smoothstep(reach-.008,reach+.005,r));
        col+=tint*glow(r-h,.013)*hit*.53;
    } else if (id==2) { // Angry Sphere: barbs erupt on the bass
        float phase=theta+.12*t;
        float tips=pow(.5+.5*cos(phase*round(b)),5.);
        float needle=(.11+.22*bass*d+.17*hit)*tips;
        float size=.53+.062*cos(phase*5.+t)+.041*cos(theta*11.-t)+needle;
        vec3 n=normalAt(p/size);
        n.xy+=c*.19*vec2(cos(n.y*17.+2.*t),sin(n.x*16.-t));
        float fissure=sin(10.*n.x+7.*n.y+t)+sin(12.*n.z+7.*n.y-1.48*t);
        vec3 ink=palette(.08*fissure+.04*high);
        col+=a*(studio(normalize(n),ink)+glow(fissure,.043)*pearl*(.26+beat))*surfaceMask(r/size);
        col+=tint*glow(r-size,.006+.004*hit)+ink*exp(-8.*abs(r-size))*tips;
    } else if (id==3) { // Displaced Sphere: folded, iridescent contours
        vec2 plane=rot(.31*t)*p;
        vec2 drift=vec2(t*.14,-t*.12);
        float z=noise(plane*3.+drift)-.5;
        float h=.69+a*(.48*z+.16*hit)+.06*b*(noise(plane*8.-drift)-.5);
        vec3 n=normalAt(plane/max(.15,h));
        float waves=sin(n.x*6.+t+z*5.)*cos(n.y*4.-t+n.z);
        n.xy+=.23*b*vec2(waves,z);
        vec3 coat=palette(d*(.32*z+.14*waves));
        float fold=pow(.5+.5*cos((waves+z)*c*2.9+.81*hit),12.);
        col+=studio(normalize(n),coat)*surfaceMask(r/max(.15,h))*(.78+fold*.56+.26*level);
        col+=pearl*.59*glow(r-h,.006);
    } else if (id==4) { // Distorted: refracted interference and horizontal scan tears
        float grain=seed(vec2(floor(p.y*a),floor(t*13.)));
        vec2 q=p;
        float radius=.61*sqrt(d);
        float scan=react(.5+.5*p.y/radius);
        q.x+=b*(grain-.5)*(.15+.73*beat+.58*scan);
        float h=radius+.08*(noise(q*4.+t*.26)-.5);
        vec3 n=normalAt(q/h);
        float z=sin(n.y*c*.2+t*2.+4.*cos(n.x*5.+t+mid))*.5+.5;
        vec3 ghost=vec3(surfaceMask(length(q+vec2(b*.33,0))/h),surfaceMask(length(q)/h),
                        surfaceMask(length(q-vec2(b*.33,0))/h));
        col+=(studio(n,palette(z*.3))*.61+vec3(.61*z))*ghost*(.43+grain+.13*bass+.25*scan);
    } else if (id==5) { // Marble Madness: a refractive core and an inclined orbital swarm
        float radius=.043*c+.045*bass;
        vec3 core=ball(p/radius,tint);
        for (int j=0;j<2;++j) {
            vec2 q=rot(.31+.82*float(j)+.17*sin(t*.5))*p;
            q.y*=1.85+.25*sin(t*.41);
            float angle=atan(q.y,q.x+.00001);
            float count=round(a*(j==0?.042:.025));
            float arc=(angle/TAU+.5)*count+t*(1.+d*.073)*(j==0?1.:-1.);
            float index=mod(floor(arc),count);
            float phase=seed(vec2(index,float(j)));
            float pulse=react((index+.5)/count);
            float size=b*(.59+phase*.78+.29*beat+.39*pulse);
            float orbit=radius+.19+.17*float(j)+.065*sin(phase*TAU+t*(.4+d*.08))+.037*pulse;
            vec2 at=vec2((fract(arc)-.5)*TAU*orbit/count,length(q)-orbit)/size;
            vec3 ink=palette(phase*.43);
            vec3 marble=studio(normalAt(at),ink)+.19*ink;
            float inFront=smoothstep(-.05,.05,-q.y);
            col=mix(col,marble,surfaceMask(length(at))*(1.-inFront*surfaceMask(r/radius)));
            core=mix(core,marble,surfaceMask(length(at))*inFront);
            core+=.17*ink*glow(length(q)-orbit*.63,.017);
        }
        col=mix(col,core,surfaceMask(r/radius))+pearl*glow(r-radius,.0026+.004*hit)*(.37+.4*hit);
    } else if (id==6) { // Perlin Orb: drifts of connected points, warped by smooth noise
        vec2 q=rot(t*.12)*p;
        float n=noise(q*2.8+vec2(.4*t,-.18*t));
        float h=.68+(n-.5)*b*.24+.11*bass;
        vec3 v=normalAt(q/h);
        vec2 g=(v.xy+.15*sin(5.*v.yx+t+3.*n))*a;
        vec2 cell=abs(fract(g)-.5);
        float charge=react(seed(floor(g)));
        float star=glow(length(cell),c*(1.+.52*charge));
        float web=glow(min(cell.x,cell.y),.024)*d*(1.+.59*charge);
        col+=palette(.39*n-.15*v.y)*(star+web+.1*(1.-v.z))*surfaceMask(r/h);
        col+=tint*glow(r-h,.018)*(.3+high);
    } else if (id==7) { // Orbital Blob: liquid metal and orbiting light bands
        vec2 q=rot(.4*t)*p;
        float h=.6+c*(.134*sin(theta*3.+t*1.52)+.047*cos(theta*6.-t*1.7)+.042*hit)+.045*bass;
        float width=length(q*vec2(1.,2.9));
        vec3 n=normalAt(q/max(h,.1));
        float stripe=sin((n.y+.12*sin(n.x*7.+t))*a+2.*t+mid);
        vec3 ring=palette(.18*sin(theta))*glow(width-.83,.007+.006*hit)*d;
        col+=ring*step(0.,q.y);
        col=mix(col,ball(q/h,tint)*(.79+.17*stripe),surfaceMask(r/h));
        col+=ring*step(q.y,0.)+tint*b*.32*exp(-14.*abs(r-h));
    } else if (id==8) { // Thats No Moon: a fractured, tessellated satellite
        vec2 q=rot(.38)*p;
        float size=.63+.064*hit*d;
        vec3 n=normalAt(q/size);
        vec2 g=vec2(atan(n.x,n.z)/TAU+t*.028,n.y*.43)*a;
        g.x+=.5*mod(floor(g.y),2.);
        float brightness=seed(floor(g));
        vec2 v=abs(fract(g)-.5);
        float panel=1.-smoothstep(.42,.5,max(v.x,v.y));
        float power=react(brightness);
        vec3 ink=palette(.18*brightness);
        col+=surfaceMask(r/size)*(studio(n,ink)*(.34+.5*brightness)*panel+
             glow(length(v),b*(.012+.009*power))*step(.72,brightness)*pearl*(.4+.58*level+.72*power));
        float band=length(q*vec2(1.,4.));
        float occlusion=smoothstep(-.01,.01,q.y)*surfaceMask(r/size);
        col+=tint*glow(band-.92,c*.006)*(1.-occlusion);
        col+=pearl*glow(r-size,.004)*(.39+.4*high);
    } else { // Circle Wave: a live spectrum around a clean circular signal trace
        float size=.55*a;
        float pos=(theta/TAU+.5+t*.037);
        float k=pos*126.;
        float pitch=fract((floor(k)+.5)/126.);
        float energy=max(spec(pitch),react(pitch));
        float h=size+.015+.38*b*energy;
        float edge=abs(fract(k)-.5);
        float bars=(1.-smoothstep(.09*c,.126*c,edge))*smoothstep(size-.004,size+.005,r);
        float orbit=size*.79+.0016*d*wave(fract(pos));
        col+=palette(.23*cos(theta+t*.31))*bars*(1.-smoothstep(h-.006,h+.003,r));
        col+=pearl*glow(r-orbit,c*.002)+tint*.65*glow(r-size,.003);
    }
    return col;
}
