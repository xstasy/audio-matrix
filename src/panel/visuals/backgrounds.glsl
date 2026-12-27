mat2 turn(float a) { return mat2(cos(a),sin(a),-sin(a),cos(a)); }
float glow(float d,float w) { return exp(-abs(d)/w); }
float polar(vec2 p) { return atan(p.y,p.x+.00001); }

float hashCell(vec2 p) {
    vec3 q=fract(p.xyx*vec3(.1031,.103,.0973));
    q+=dot(q,q.yzx+33.33);
    return fract((q.x+q.y)*q.z);
}

float noiseCell(vec2 p) {
    vec2 v=floor(p), u=fract(p);
    u=u*u*(3.-2.*u);
    float a=mix(hashCell(v),hashCell(v+vec2(1.,0.)),u.x);
    float b=mix(hashCell(v+vec2(0.,1.)),hashCell(v+1.),u.x);
    return mix(a,b,u.y);
}

float turbulence(vec2 p) {
    float value=0., weight=.52;
    for(int i=0;i<5;i++) {
        value+=weight*noiseCell(p);
        p=mat2(1.63,1.16,-1.16,1.63)*p;
        weight*=.51;
    }
    return value;
}

vec3 flight(vec2 p) {
    vec2 sun=p-vec2(.54,param(2));
    float haze=glow(p.y,.44);
    vec3 c=mix(vec3(.062,.061,.23),tint,haze*.92);
    c+=vec3(1.,.82,.64)*(glow(length(sun),.18)+.63*glow(sun.y,.033)*glow(sun.x,.74));
    c+=vec3(1.,.86,.42)*(1.-smoothstep(.102,.107,length(sun)));
    if(p.y<.017) {
        float altitude=max(.036,-p.y);
        // Read low notes in the foreground and treble along the horizon.
        float swell=react(1.-altitude);
        vec2 uv=vec2(p.x,1.)/altitude*param(1)+vec2(0.,param(3)*t*1.42);
        float cloud=turbulence(uv*.83);
        float crest=smoothstep(.7-.37*param(0),.78,cloud+.09*swell);
        float reflection=glow(sun.x+(cloud-.5)*.93,.22)*(.7+.21*level+.53*swell);
        vec3 layer=mix(.19*tint.bgr,.91*tint+.19,crest);
        float wave=noiseCell(uv*vec2(1.,5.));
        vec3 sea=.19*tint.brg+tint*wave*.21+reflection*(.18+wave);
        c=mix(c,mix(layer,sea,param(5)),smoothstep(.036,.15,altitude));
    }
    // A small chrome glider banks in front of the moving cloud field.
    if(param(4)>0.) {
        vec2 q=turn(.13*sin(t*.69))*(p-vec2(.42*sin(t*.38),-.19+.074*cos(t)))/param(4);
        float wing=abs(q.y+.33*abs(q.x))-.11+.19*abs(q.x);
        float d=min(wing,length(q*vec2(1.,1.31))-.19);
        vec3 chrome=mix(tint,vec3(1.),.77)*(.51+.37*cos(q.y*34.)+.14*cos(q.x*12.));
        c=mix(c,chrome,1.-smoothstep(-.003,.003,d));
        c+=tint.bgr*glow(d,.013)*(1.+bass);
    }
    return c;
}

vec3 fireRing(vec2 p) {
    float r=length(p);
    float radius=param(0)*(.95+.17*bass);
    vec2 q=turn((t+2.*r)*param(2))*p;
    float n=turbulence(q*param(3)*3.71+t*.43);
    float flare=react(abs(polar(p))/PI);
    float f=glow(r-radius+.17*(n-.5),param(1)*(.17+.58*n+.31*flare));
    float heat=f*(n+.4)*(.8+.49*level);
    vec3 c=tint*heat*heat*1.83+vec3(1.,.72,.26)*glow(r-radius,.012);
    vec2 u=turn(t*.1)*p*23.;
    float sparks=step(.88,hashCell(floor(u)))*glow(length(fract(u)-.5),.09);
    return c+tint*param(4)*sparks*glow(r-radius,.43)*(1.+high);
}

vec3 discs(vec2 p) {
    float a=polar(turn(param(4)*t)*p);
    float r=length(p);
    float rings=round(param(0));
    float spacing=1. / (.62*rings);
    float intensity=0.;
    float bin=signalUV(abs(a)/PI);
    // A ring samples its own history row even after displacement. Restrict
    // texture reads to rings that can reach the fragment at the chosen zoom.
    for(int i=0;i<32;i++) {
        float k=float(i);
        if(k>=rings) break;
        float radius=(k+.5)*spacing;
        float offset=r-radius;
        float ripple=param(3)*sin(radius*12.-3.6*t)*(.16+.39*bass);
        if(abs(offset-ripple)>param(2)+param(1)*6.) continue;
        float delay=k*param(5)*.03;
        float amp=history(vec2(bin,(delay+.5)/128.));
        float band=glow(offset-ripple-param(2)*amp,param(1));
        intensity+=band*(.37+.79*amp);
    }
    return mix(tint,tint.brg,.5+.42*sin(r*4.-t*.87))*intensity*exp(-r*.53);
}

vec3 dots(vec2 p) {
    float density=param(0);
    vec2 q=p*density;
    vec2 center=(floor(q)+.5)/density;
    float band=react(length(center)*.62);
    float ring=.5+.5*cos(length(center)*(11.+bass*1.8)-t*3.);
    float offset=.23*wave(.5+.31*center.x);
    float fold=0.;
    for(int i=0;i<3;i++) {
        float k=float(i);
        float d=center.y-offset-.64*cos(center.x*.93+t*.68+k*2.);
        fold+=glow(d,d>0.?.19:.036)*.76;
    }
    float energy=.12+param(2)*ring*(.79+.39*band)+param(3)*fold*(.84+high*.47+.47*band);
    float radius=.44*param(1)*min(1.1,energy);
    float cell=length(fract(q)-.5);
    vec3 color=mix(tint,palette(center.x*.21+center.y*.19-t*.09),param(4));
    return color*((1.-smoothstep(radius,radius+.083,cell))+.16*glow(cell,.42))*energy;
}

vec3 horizon(vec2 p) {
    float r=length(p);
    float radius=param(0)*(.98+.071*bass);
    float angle=polar(p), a=angle+param(3)*t;
    float fire=.63+.29*sin(5.*a)+.21*cos(round(param(2))*a);
    float corona=react(abs(angle)/PI);
    float light=glow(r-radius,.096+.11*corona)*fire+glow(r-radius,.018);
    float lens=glow(p.y,.012)*glow(abs(p.x)-radius,.37);
    vec3 c=tint*param(1)*light*(.68+.42*mid);
    c+=vec3(.88,.76,.54)*(lens*param(4)+glow(r-radius,.005));
    return c*smoothstep(radius-.043,radius,r);
}

vec3 glitter(vec2 p) {
    vec3 c=vec3(.009,.005,.021);
    for(int i=0;i<4;i++) {
        float k=float(i);
        float depth=fract(t*.14+.25*k);
        vec2 q=p*param(0)*(.41+.54*k)/(1.+param(5)*depth);
        q.y-=t*param(2)*(5.+k);
        vec2 id=floor(q);
        float n=hashCell(id);
        vec2 local=fract(q)-.21-.58*vec2(n,hashCell(id+9.12));
        local=turn(3.*n+t*n)*local;
        float brightness=.5+.5*cos(17.*n+2.6*t);
        // Only the upper third of seeds produces a visible particle.
        float size=param(1)*(.17+.27*brightness+.15*react((n-.67)/.33));
        float shape=max(abs(local.x),abs(local.y)*1.5);
        float ribbon=glow(p.y-.51*sin(p.x*2.4+t+k*PI),.14);
        float sparkle=glow(shape,size*.51)*step(.67,n)*(brightness+.34*high);
        vec3 hue=mix(tint,palette(n),param(4));
        c+=hue*sparkle*mix(1.,4.5*ribbon,param(3))*mix(1.,sin(PI*depth),smoothstep(0.,.18,param(5)))*2.;
    }
    return c;
}

vec3 cavern(vec2 p) {
    vec3 c=tint*glow(length(p),param(4));
    float r=length(p), faces=round(param(1));
    float radius=max(r,.031);
    vec2 grid=vec2((polar(p)/TAU+.5)*faces,log(radius)*3.1-t*param(2));
    vec2 cell=floor(grid);
    float h=hashCell(cell);
    vec2 q=fract(grid);
    float slope=abs(q.y-q.x);
    float peak=param(0)*h*(1.-slope)*(1.+.82*react((cell.x+.5)/faces));
    float edge=min(slope,min(min(q.x,1.-q.x),min(q.y,1.-q.y)));
    float shade=.17+.43*peak+.16*step(q.x,q.y)+.12*mid;
    vec3 facet=mix(tint,tint.bgr,h*.67)*shade;
    facet+=tint*param(3)*glow(edge,.048)*(.71+high);
    return mix(c,facet,smoothstep(param(4)*.63,param(4)*1.34,r));
}

vec3 reactor(vec2 p) {
    float r=length(p), a=polar(p)/TAU;
    float radius=param(3)+.06*bass;
    float rings=round(param(4));
    float band=(r-radius)*rings*1.68;
    float k=floor(band);
    float segments=round(param(1));
    float spoke=(a+t*param(2)*.21*cos(PI*k))*segments;
    float charge=react((k+(mod(floor(spoke),segments)+.5)/segments)/rings);
    float window=step(.16,fract(spoke))*step(.1,fract(band));
    float stripe=glow(fract(band)-.5,.13+.11*charge)*window;
    vec3 c=tint*(.54*glow(r-radius,.081)+glow(r,.17));
    if(k>=0.&&k<rings) c+=mix(tint,tint.bgr,k/rings)*stripe*(.63+.46*mid);
    return param(0)*c+tint*glow(r-radius,.012);
}

vec3 cylinders(vec2 p) {
    float n=param(0)*.46;
    vec2 q=p*n;
    q.y*=1.42;
    vec3 col=vec3(0.);
    for(int i=0;i<3;i++) {
        float row=floor(q.y)+1.-float(i);
        float x=q.x+.5*mod(row,2.);
        float h=hashCell(vec2(floor(x),row));
        float pulse=.5+.5*sin(floor(x)*.54+row*.44+t*param(3)*4.);
        float lift=react(h);
        float height=.19+param(2)*(.75*pulse+.12*bass+(.31-.19*pulse)*lift);
        vec2 local=vec2(fract(x)-.5,q.y-row-.54);
        float radius=.485*(1.-param(1));
        float cap=length(local-vec2(0.,height))-radius;
        float d=length(vec2(local.x,local.y-clamp(local.y,0.,height)))-radius;
        vec3 material=mix(tint,tint.bgr,h*.32);
        vec3 side=material*(.31+.27*pulse+param(4)*glow(local.x+.41*radius,.061));
        vec3 top=material*(.52+.53*pulse+.26*lift)+param(4)*glow(cap,.031)*.44;
        col=mix(col,mix(side,top,1.-smoothstep(-.03,.01,cap)),1.-smoothstep(-.013,.02,d));
    }
    return col;
}

vec3 debris(vec2 p) {
    vec3 c=tint*.09*glow(length(p),.79);
    for(int i=0;i<3;i++) {
        float k=float(i);
        vec2 q=p*param(0)*(.49+.54*k)+vec2(k*.71,t*param(4)+k);
        float n=hashCell(floor(q));
        if(n<.47) continue;
        float kick=react((n-.47)/.53);
        vec2 local=turn(n*TAU+t*param(3)+.36*kick)*(fract(q)-.5);
        float radius=param(1)*(.26+.16*n+.06*bass+.084*kick);
        float edge=max(abs(local.x),abs(.5*local.x)+.866*abs(local.y))-radius;
        float face=local.y>abs(local.x)*.577?.98:(local.x>0.?.29:.66);
        vec3 hue=mix(tint,tint.brg,n*.64)*mix(.86,face,param(2));
        c=mix(c,hue*(.54+.21*k),1.-smoothstep(-.005,.005,edge));
        c+=hue*glow(edge,.008)*.46;
    }
    return c;
}

vec3 light(vec2 p) {
    vec2 origin=vec2(sin(t*param(4))*param(0),.91+.19*cos(t*.42));
    vec2 delta=p-origin;
    float u=polar(vec2(-delta.y,delta.x));
    float scale=round(param(1));
    float rays=noiseCell(vec2(u*scale,t*.42))+.37*noiseCell(vec2(u*scale*2.74,t*.81));
    rays*=1.+.72*react(.5+.44*u);
    float haze=turbulence(p*1.71+.12*t);
    float cone=glow(u,param(3))*exp(-.67*length(delta));
    return tint*cone*rays*(.74+param(2)*haze+.43*mid)+vec3(1.,.88,.75)*glow(length(delta),.14);
}

vec3 fluid(vec2 p) {
    vec2 q=p*param(0);
    q.x=mix(q.x,sqrt(q.x*q.x+.018),param(3));
    q.y+=sin(2.3*p.x+.37*t)*(.34+.059*react(.5+.29*q.x));
    for(int i=0;i<4;i++) {
        float k=float(i)+1.;
        q+=.62*sin(q.yx*(1.51+k*.43)+.37*t+k)/k;
    }
    float film=cos(q.x*param(2)+q.y*3.+.61*t+.34*bass);
    float lightBand=glow(film-.69,.14);
    vec3 hue=mix(tint,palette(.21*q.y+.16*q.x),param(4));
    return hue*(.39+.26*film+.52*param(1)*lightBand)+.21*lightBand;
}

vec3 scene(vec2 p,vec2 uv,int id) {
    if(id==0) return flight(p);
    if(id==1) return fireRing(p);
    if(id==2) return discs(p);
    if(id==3) return dots(p);
    if(id==4) return horizon(p);
    if(id==5) return glitter(p);
    if(id==6) return cavern(p);
    if(id==7) return reactor(p);
    if(id==8) return cylinders(p);
    if(id==9) return debris(p);
    if(id==10) return light(p);
    return fluid(p);
}
