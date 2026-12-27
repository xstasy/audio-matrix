// Analytic flow, light and ballistic models. No readback or frame history.
float hashCell(vec2 p) {
    vec3 a=fract(p.xyx*vec3(.1031,.103,.0973));
    a+=dot(a,a.yzx+33.33);
    return fract((a.x+a.y)*a.z);
}

float noiseAt(vec2 p) {
    vec2 k=floor(p), f=fract(p);
    f=f*f*(3.-2.*f);
    return mix(mix(hashCell(k),hashCell(k+vec2(1.,0.)),f.x),
               mix(hashCell(k+vec2(0.,1.)),hashCell(k+1.),f.x),f.y);
}

float clouds(vec2 p) {
    float n=0., a=.56;
    for(int k=0;k<5;k++) {
        n+=a*noiseAt(p);
        p=mat2(1.64,1.19,-1.19,1.64)*p;
        a*=.48;
    }
    return n;
}

float glow(float x,float w) { return exp(-abs(x)/w); }

vec3 incandescence(float heat) {
    float h=max(heat,0.);
    return h*h*(tint*(.91+h)+vec3(1.,.87,.52)*max(h-.63,0.)*2.);
}

float embers(vec2 p,float lift) {
    float c=0.;
    for(int i=0;i<2;++i) {
        vec2 q=p*vec2(11.,7.)+float(i)*vec2(15.,5.);
        q.y-=lift*(1.+.38*float(i));
        float n=hashCell(floor(q));
        float d=length((fract(q)-.26-.48*vec2(n,fract(n*24.)))*vec2(1.,.62));
        c+=glow(d,.041)*smoothstep(.71,.94,n);
    }
    return c*(1.+2.4*high);
}

vec3 combust(vec2 p, int id) {
    if(id==10) {
        vec2 q=vec2((p.x-param(0)-param(3)*.41*(p.y+1.))/param(1),p.y+1.);
        float n=clouds(q*vec2(4.,2.)-vec2(0.,1.95*t));
        float f=clouds(q*vec2(4.,2.)+3.1*n-vec2(0.,2.8*t));
        float heat=react(.5+.48*q.x);
        float strength=(.21+.85*param(2))*(.96+.29*bass+.29*heat)-.9*q.y-abs(q.x)*.93+.95*(f-.51);
        return incandescence(strength)+tint*param(4)*embers(q,t*4.)*glow(q.x,.57);
    }
    if(id==1) {
        int emitter=int(round(param(5)));
        float width=param(0)*(.91+param(6)*bass);
        float y=p.y+1.;
        vec2 q=vec2((p.x-y*param(3)*.48)/(width*(.32+y*.55)),p.y);
        float driftBand;
        if(emitter==1) q=vec2((length(p)-.56)/(.58*width),atan(p.y,p.x+.001));
        if(emitter==2) {
            float column=floor(p.x*5.);
            driftBand=react(.5+(column+.5)/18.);
            q.x=(fract(p.x*5.)-.5)*1.94;
            q.y+=.86-1.34*driftBand;
        } else {
            if(emitter==3) q.x+=sin(1.49*t+y*2.)+.49*sin(2.3*t-y*3.);
            if(emitter==4) q.x=(abs(p.x)-.51-param(3)*y*.31)/width;
            driftBand=react(emitter==1?abs(q.y)/PI:.5+.48*q.x);
        }
        vec2 drift=vec2(0.,.6*t);
        float n=clouds(q*1.3-drift);
        float dye=clouds(q*1.8+(n-.5)*param(1)*3.7-drift);
        float d=abs(q.x+(n-.5)*param(1)*2.);
        float plume=pow(max(0.,dye),1.64)*exp(-(2.-.78*driftBand)*d*d);
        float detail=glow(dye-.52,.21)*.45;
        vec3 hue=mix(tint,tint.brg,param(4)*(.5+.5*sin(7.*n+y)));
        if(emitter==2) plume*=1.-smoothstep(-.04,.35,q.y);
        return hue*(1.28+.6*mid+.85*driftBand)*param(2)*plume*(.83+detail);
    }
    bool burst=id==0;
    float time=t*param(3);
    float phase=fract(time);
    float radius=burst?param(0)*(.23+.71*sqrt(phase)):param(0);
    float r=length(p);
    vec2 q=p/(.28+radius);
    float angle=burst?.36:time*.19*param(2);
    q=mat2(cos(angle),-sin(angle),sin(angle),cos(angle))*q;
    float curl=clouds(q*3.4+time);
    float fire=clouds(q*4.2+vec2(curl*2.9,-time*.81));
    float front=react(abs(atan(q.y,q.x+.00001))/PI);
    float f=radius-r+param(1)*((fire-.45)*1.09+.086*front);
    float heat=f*1.69+.28+.17*bass+.13*beat+.09*front;
    if(burst) heat*=1.-smoothstep(.21,1.,phase)*.89;
    float smoke=burst?param(2)*smoothstep(.2,.8,phase):.02;
    vec3 c=mix(incandescence(heat),vec3(.74,.71,.66)*curl*curl,smoke*glow(f,.61));
    vec2 spark=burst?p/(.3+phase):p;
    return c+tint*(.25*glow(r-radius,.24)+param(4)*embers(spark,time*3.))*glow(f,.36);
}

vec3 plasma(vec2 p,bool ball) {
    p*=2./param(0);
    float r=length(p), a=atan(p.y,p.x+.00001);
    float hub=param(3)+.038*bass;
    float arcs=0.;
    for(int i=0;i<3;i++) {
        float k=float(i);
        float bend=sin(r*8.-t*1.3+k*5.+a*3.);
        float warp=(.17*bend+.057*sin(r*21.+a*2.+t*1.9)+.018*sin(a+45.*r-2.*t));
        float u=a+t*(.081-.059*k)+param(2)*(ball?.57*warp:warp*.31+.75*r);
        float density=round(param(1)*(.51+.22*k));
        float y=u*density/TAU;
        float ignition=.46+.43*sin(floor(y)*TAU/density*4.+k+t*1.56);
        // Keep each bent arc on one band through a full rotation.
        float charge=react(fract((floor(y)+.5)/density+.31*k));
        float core=glow(fract(y)-.5,.026+.009*bass+.016*charge);
        float haze=glow(fract(y)-.5,.116);
        arcs+=ignition*(core*1.73+haze*.32)*(1.+high*.31+.71*charge);
    }
    vec3 c=mix(tint,tint.bgr,r*.7)*(arcs+.16)*step(hub,r)*step(r,1.);
    float rim=react(abs(a)/PI);
    c+=tint*param(4)*(glow(r-1.,.017+.015*rim)+(.49+.28*rim)*glow(r-hub,.11));
    c+=vec3(.86,.87,1.)*(glow(r-hub,.018)+.77*glow(r-1.,.005));
    if(ball) {
        float h=sqrt(max(0.,1.-r*r));
        c+=.52*vec3(.88,.95,1.)*glow(h-.44,.13)*max(0.,p.y*.81-p.x*.34)*step(r,1.);
        c+=tint*(.18+.34*level)*step(r,hub);
    }
    return c;
}

vec3 globe(vec2 p) {
    float a=atan(p.y,p.x+.0001);
    float ripple=sin(a*8.+1.7*t)+.43*cos(13.*a-2.*t);
    float crest=react(abs(a)/PI);
    float r=length(p)/(.72+.074*bass+param(2)*(.053*ripple+.047*crest));
    float z=sqrt(max(0.,1.-r*r));
    vec2 q=p*param(1);
    vec2 slope=vec2(noiseAt(q+t*.5),noiseAt(q.yx-t*.33))-.5;
    vec3 n=normalize(vec3(p+param(2)*slope*.58,z+.001));
    vec3 ray=reflect(vec3(0.,0.,-1.),n);
    float caustic=sin(11.*ray.x+8.*ray.y+4.*slope.y*param(0)+.64*crest);
    float glint=pow(max(0.,dot(ray,normalize(vec3(-.6,.7,.68)))),20.);
    vec3 glass=tint*(.19+.36*ray.y*ray.y+.32*caustic*caustic*param(0));
    glass+=param(3)*(glint+vec3(.65,.92,1.)*(.19*glow(ray.y,.052)+glow(r-1.,.059)));
    return mix(tint*param(4)*exp(-length(p)),glass,1.-smoothstep(.994,1.,r));
}

// Reflection on a perspective water plane. Knick Knack adds an island silhouette.
vec3 tide(vec2 p, bool island) {
    float sky=p.y-param(3);
    float sunX=param(4);
    vec2 q=vec2(p.x-sunX,sky-.32);
    vec3 c=tint*(.16+.58*exp(-2.*abs(sky)))+vec3(.06,.02,.09);
    if(sky>=0.) {
        c+=vec3(1.,.82,.63)*(.41*exp(-3.1*length(q))+1.-smoothstep(.14,.147,length(q)));
        c*=.82+.26*clouds(p*vec2(1.43,8.)-vec2(t*.028,0.));
    } else {
        vec2 floorPt=vec2(p.x,1.)/max(.043,-sky);
        vec2 wavePt=floorPt*param(0)*vec2(.82,2.13)-vec2(.26*t,t);
        // Treble ripples at the horizon, bass swells in the foreground.
        float crest=react(1.+sky/(1.+param(3)));
        float swell=(noiseAt(wavePt)+.45*noiseAt(wavePt*2.7)-.725)*param(1)*(.7+.65*bass+.81*crest);
        float sun=glow((p.x-sunX)+swell*.64,.091+.14*abs(sky));
        c*=.44+.43*swell;
        c+=param(2)*(vec3(1.,.83,.62)*sun*(.72+1.15*swell)+tint*glow(swell-.17,.038)*(.61+.4*crest));
        c+=vec3(.24,.39,.44)*glow(sky,.019);
    }
    if(island) {
        vec2 tree=p-vec2(-.67,param(3)-.11);
        float d=length(tree*vec2(.39,1.))-.129;
        d=min(d,max(abs(tree.x-.22*tree.y*tree.y)-(.03-.03*tree.y),abs(tree.y-.34)-.33));
        for(int i=0;i<7;i++) {
            float k=float(i);
            vec2 b=tree-vec2(.1,.65);
            float x=(i%2==0?b.x:-b.x);
            float y=b.y-(k*.29-.54)*x+2.51*x*x;
            d=min(d,max(abs(y)-.042*max(0.,sin(x*9.)),abs(x-.166)-.166));
        }
        c*=.16+.84*smoothstep(-.001,.003,d);
    }
    return c;
}

vec3 wax(vec2 p) {
    float density=0.;
    for(int i=0;i<22;i++) {
        float k=float(i);
        if(k>=round(param(1))) break;
        vec2 center=vec2(1.33*cos(k*7.3+.4*t*param(2)),1.52*fract(k*.71+t*.059*param(2))*2.-1.52);
        vec2 q=(p-center)*vec2(1.,.69+.26*sin(k+t*param(3)));
        float pulse=react((k+.5)/round(param(1)));
        float weight=(.067+.71*param(0))*(.59+.24*sin(k*5.)+.15*bass+.22*pulse)/sqrt(max(1.,param(1)*.115));
        density+=weight*weight/(.003+dot(q,q));
    }
    float mask=smoothstep(.94,1.04,density);
    float sheen=react(.5+.5*p.y);
    return tint*(.091*density/(1.+density)+.68*mask+param(4)*glow(density-1.,.29+.12*sheen))
           +tint.bgr*mask*(.61+.35*sheen)*glow(density-1.22,.25);
}

vec3 dye(vec2 p, bool particles) {
    float time=t*param(4);
    vec2 q=p*param(0);
    // Shear in alternate directions, preserving area at each step.
    for(int i=0;i<6;i++) {
        float k=float(i)+1.;
        float strength=.49*(param(1)+.18*mid)/k;
        q.x+=strength*sin((1.9+.7*k)*q.y+time*.42+2.*k);
        q.y+=strength*cos((1.4+.78*k)*q.x-time*.46+k);
    }
    float ink=.5+.5*sin(4.*q.y+1.3*q.x+time*.29);
    float fold=.5+.5*cos(8.*q.x+3.*q.y);
    // The pitch follows a dye contour through both shear directions.
    float pigment=react(ink);
    float shine=(.48+.33*pigment)*glow(ink-.81,.091);
    vec3 hue=mix(tint,tint.brg,smoothstep(.13,.89,fold)*(particles?.43:param(3)));
    vec3 c=hue*(.14+ink*.53+shine)*pow(fold,.74)*param(2)*(.84+.4*bass+.56*pigment);
    if(particles) {
        vec2 grid=mix(q,p,param(3)*.93)*29.+time*.41;
        float radius=length(fract(grid)-.5);
        c=.71*c+(.61+.84*high)*glow(radius,.121+.039*pigment)*step(.38,hashCell(floor(grid)));
    }
    return c;
}

vec3 spray(vec2 p) {
    float d=abs(p.x);
    float line=p.y-param(4)-.063*sin(d*17.*param(3)-5.*t)*exp(-d);
    vec3 c=tint*(.41*glow(line,.041)+.23*step(line,0.));
    float size=round(param(2));
    float x=p.x*size*.5;
    float n=hashCell(vec2(floor(x),.23));
    float u=fract(t*sqrt(param(0))*(.54+.39*n)+n*10.);
    float force=react(n);
    float h=4.*u*(1.-u)*(.41+n)*param(1)*(.76+bass*.29+.49*force)*exp(-.79*d);
    vec2 q=vec2(fract(x)-.5,(p.y-param(4)-h)*size*.27);
    float drop=glow(length(q),.091+.18*n+.069*force);
    c+=mix(tint,vec3(1.),.5)*drop*(1.36+high);
    return c+tint*glow(line,.073)*glow(d,.49)*(.65+bass);
}

vec3 scene(vec2 p,vec2 uv,int id) {
    if(id<=2 || id==10) return combust(p,id);
    if(id==3) return globe(p);
    if(id==4 || id==5) return plasma(p,id==5);
    if(id==6 || id==7) return tide(p,id==7);
    if(id==8) return wax(p);
    if(id==9 || id==11) return dye(p,id==11);
    return spray(p);
}
