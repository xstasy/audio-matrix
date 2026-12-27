mat2 spin(float a) { return mat2(cos(a),sin(a),-sin(a),cos(a)); }
float angleOf(vec2 p) { return atan(p.y,p.x+.00001); }
float halo(float d,float w) { return exp(-abs(d)/w); }
float solid(float d) { return 1.-smoothstep(-.003,.003,d); }
float hash2(vec2 p) {
    vec3 q=fract(p.xyx*vec3(.1031,.103,.0973));
    q+=dot(q,q.yzx+33.33);
    return fract((q.x+q.y)*q.z);
}
float bar(vec2 p,vec2 a,vec2 b) {
    vec2 axis=b-a;
    float u=clamp(dot(p-a,axis)/max(.00001,dot(axis,axis)),0.,1.);
    return length(p-a-u*axis);
}
float box(vec2 p,vec2 size) {
    vec2 q=abs(p)-size;
    return length(max(q,0.))+min(max(q.x,q.y),0.);
}
float capsule(vec2 p,vec2 size,float roundness) {
    return box(p,size-roundness)-roundness;
}
float sparkles(vec2 p,float spread) {
    vec2 u=p*spread;
    float h=hash2(floor(u));
    return step(.68,h)*halo(length(fract(u)-.26-.48*vec2(h,fract(h*17.))),.058);
}
float words(vec2 p,float width) {
    return lettering(.5+vec2(p.x,-4.*p.y)/width);
}

// Alternate reaches, knee lifts and shoulder rolls. The torso drives both arms.
float dancer(vec2 p,float phase) {
    float lift=.058*bass+.04*sin(2.*phase);
    float reach=.5+.5*sin(phase*.24);
    vec2 hip=vec2(.11*sin(phase),.46+lift);
    vec2 shoulder=hip+vec2(.086*cos(phase),.32);
    float d=bar(p,hip,shoulder)-.079;
    d=min(d,length(p-shoulder-vec2(.027*sin(phase),.163))-.094);
    for(int i=0;i<2;i++) {
        float signX=i==0?-1.:1.;
        float stepUp=max(0.,sin(phase)*signX);
        vec2 foot=vec2(signX*(.17+.1*stepUp),.022+.18*stepUp*stepUp);
        vec2 knee=mix(foot,hip,.5)+vec2(signX*(.048+.13*stepUp),.016);
        d=min(d,bar(p,hip,knee)-.057);
        d=min(d,bar(p,knee,foot)-.041);
        d=min(d,bar(p,foot,foot+vec2(signX*.083,-.011))-.032);
        float swing=param(2)*cos(phase)*signX;
        vec2 joint=shoulder+vec2(signX*.083,0.);
        vec2 elbow=joint+spin(signX*(.22+swing+reach))*vec2(0.,-.22);
        vec2 wrist=elbow+spin(signX*(1.83+swing+1.41*reach))*vec2(0.,-.21);
        d=min(d,bar(p,shoulder,elbow)-.041);
        d=min(d,bar(p,elbow,wrist)-.032);
        d=min(d,length(p-wrist)-.046);
    }
    return d;
}

vec3 stage(vec2 p) {
    float phase=3.7*t*param(1);
    float ground=-.47;
    float depth=max(.09,ground-p.y+.09);
    float lamps=abs(abs(p.x)-.87-.39*sin(.53*phase)*(1.-p.y));
    vec3 c=tint*halo(lamps,.21*(1.2-p.y*.78))*param(5)*(.87+.68*beat);
    if(p.y>ground) {
        vec2 tile=p*vec2(13.,17.);
        float band=react(fract(.5+.018*floor(tile.x)));
        float cell=box(fract(tile)-.5,vec2(.419));
        vec3 hue=mix(tint,tint.brg,smoothstep(.1,1.6,abs(p.x)));
        c+=hue*param(3)*(.1+.48*solid(cell))*step(p.y-ground,.19+1.29*band);
    } else {
        vec2 tile=vec2(.95*p.x,1.)/depth;
        float tileLight=.36+.21*sin(phase+floor(tile.x)+floor(tile.y));
        float note=hash2(floor(tile));
        c+=param(4)*(tileLight+.39*react(note))*palette(note)*solid(box(fract(tile)-.5,vec2(.473)));
    }
    float count=round(param(0));
    for(int i=0;i<7;i++) {
        float k=float(i);
        if(k>=count) break;
        float x=(k-(count-1.)*.5)*min(.67,3.04/count);
        float size=1.-min(.37,abs(x)*.25);
        vec2 q=(p-vec2(x,ground+.17*(1.-size)))/size;
        if(abs(q.x)>.86) continue;
        float dist=dancer(q,phase+.29*k);
        c=mix(c,.15*tint+.038*vec3(.4,.5,.8),solid(dist));
        c+=mix(tint,tint.bgr,k/count)*(.92*halo(dist,.009)+.34*halo(dist,.046));
    }
    return c;
}

vec3 fleet(vec2 p) {
    vec3 c=.12*tint*(.78+.39*p.y)+param(4)*sparkles(p-vec2(t*.019,0.),24.);
    float cloud=sin(p.x*3.1+.45*t)+cos(p.y*6.3)+sin(p.x*5.3+p.y*9.);
    c+=param(5)*tint*(.47+.26*p.y+.12*cloud);
    vec2 grid=(p+vec2(.31,.18)*t)*param(0)*vec2(.65,.73);
    grid.x+=.54*floor(grid.y);
    float n=hash2(floor(grid));
    float energy=react(n);
    vec2 q=spin(param(2)*.56*sin(1.23*t+12.*n))*(fract(grid)-.5);
    q.y-=.067*sin(13.*n+t);
    q*=1.+1.41*n*param(6);
    float wingBeat=param(1)*6.*t+8.*n;
    vec2 wing=spin(-.36-(.59+.24*energy)*sin(wingBeat))*vec2(abs(q.x)-.12,q.y);
    for(int i=0;i<4;i++) {
        float k=float(i);
        float feather=bar(wing,vec2(.0,.0),vec2(.26-.047*k,.096-.068*k))-.023;
        c=mix(c,vec3(.87,.88,1.)*(1.-.14*k),solid(feather));
    }
    float toast=capsule(q-vec2(.012,.11+.041*beat+.063*energy),vec2(.081,.068),.024);
    c=mix(c,vec3(.98,.67,.32),solid(toast));
    float body=capsule(q,vec2(.165,.121),.049);
    float shine=.17+.63*halo(q.y-.056,.04)+.36*halo(q.x+.12,.034);
    c=mix(c,mix(tint,vec3(1.),.63)*(shine+.26*cos(q.y*36.)),solid(body));
    float slot=bar(q,vec2(-.12,.089),vec2(.12,.089));
    c+=vec3(1.,.35,.05)*halo(slot,.019)*param(3)*(1.+bass+.85*energy);
    return c+tint*halo(body,.012);
}

vec3 crystal(vec2 p) {
    vec2 q=spin(param(3))*abs(p);
    float n=round(param(0));
    vec2 u=abs(q)*n;
    float band=min(u.x,u.y);
    float path=max(u.x,u.y)-band*.54;
    path=mix(path,band,param(5));
    path+=.32*floor(2.*band)*param(6);
    path+=bass*.14*sin(4.*length(p)-t);
    float h=hash2(vec2(floor(path),0.));
    float energy=react(h);
    float tail=fract(.126*band-t*(.18+.32*h)+h);
    float line=halo(fract(path)-.5,param(2)+.025+.034*energy)*halo(tail,param(1)*(.57+.49*energy));
    float hot=halo(fract(band)-.5,.09)*line*param(4)*(1.+energy);
    return mix(tint,tint.bgr,h)*line*(.83+mid)+hot*(.41+high);
}

vec3 city(vec2 p,bool liquid) {
    vec3 c=tint*.043;
    float n=round(param(0));
    for(int i=0;i<11;i++) {
        float k=float(i);
        float row=k/11.;
        float x=p.x*.43*n+k*.51+t*param(3)*.54;
        float energy=react(fract(.5+(floor(x)-k*.51)/n+.047*k));
        float height=energy;
        float w=liquid?.469:.48-.5*param(2);
        if(liquid) {
            float distanceToCenter=length(vec2(floor(x)-k*.51,k-5.));
            height=.53+.42*sin(distanceToCenter*.62-t*param(3)*3.)*exp(-.042*param(2)*distanceToCenter)
                +.38*energy;
        }
        float altitude=(.16+height+.18*bass)*param(1)*.65;
        vec2 q=vec2(fract(x)-.5,p.y-.18+row*1.29-.5*altitude);
        q.y+=abs(q.x)*.061;
        float brick=box(q,vec2(w,.5*altitude));
        float roof=solid(.5*altitude-q.y-.042);
        float glow=halo(brick,.031)*param(4)*(1.+energy*.51);
        vec3 ink=mix(tint,tint.bgr,.28+.21*sin(floor(x)*.41+k*.31));
        vec3 color=ink*(.18+.28*height+.14*sign(q.x)+.23*roof);
        if(!liquid) color*=.67+.33*smoothstep(.26,.38,fract(q.y*27.));
        c=mix(c,color,solid(brick))+glow*ink*.64;
    }
    return c;
}

vec3 piano(vec2 p,vec2 uv) {
    float octaves=round(param(0));
    float count=7.*octaves;
    float x=(uv.x-.5)*count*(1.+param(4)*max(p.y+.56,0.))+.5*count;
    if(x<0.||x>=count) return vec3(.018,.012,.033);
    float column=floor(x), key=mod(column,7.);
    float white=1.-smoothstep(.44,.51,abs(fract(x)-.5));
    bool black=fract(x)>.65 && key!=2. && key!=6. && p.y>-.83;
    // C, D, E, F, G, A, B. The black keys add a semitone. Match the
    // logarithmic 20 Hz–20 kHz spectrum rather than spreading pitches linearly.
    float semitone=key*2.-step(3.,key)+(black?1.:0.);
    float pitch=(octaves>5.?24.:36.)+12.*floor(column/7.)+semitone;
    float hz=440.*exp2((pitch-69.)/12.);
    float freq=log2(hz/20.)/log2(1000.);
    vec3 hue=mix(tint,tint.brg,smoothstep(.23,.8,column/count));
    if(p.y<-.58) {
        float shade=black?.07:white;
        return vec3(.8*shade)+hue*param(2)*spec(freq)*halo(p.y+.58,.16);
    }
    float distanceFromKeys=clamp((p.y+.58)/1.58,0.,1.);
    float age=param(5)>.5?1.-distanceFromKeys:distanceFromKeys;
    float row=age*(127.-param(1)*97.);
    float amp=history(vec2(signalUV(freq),(row+.5)/128.));
    float width=black?.14:.27;
    float line=abs(fract(x)-(black?.825:.325))-width;
    float note=smoothstep(.09,.56,amp)*(solid(line)+.24*param(3)*halo(line,.078));
    return hue*(.045*white+note+param(3)*halo(p.y+.58,.061)*spec(freq));
}

vec3 mandala(vec2 p) {
    float sector=TAU/round(param(0));
    float r=length(p);
    float a=abs(mod(angleOf(p)+param(4)*t,sector)-sector*.5);
    vec2 q=r*vec2(cos(a),sin(a));
    float energy=react(2.*a/sector);
    vec3 c=vec3(0.);
    for(int i=0;i<9;i++) {
        if(float(i)>=round(param(1))) break;
        q=spin(.41*param(2)+.094*sin(t))*abs(q*1.56-vec2(.51,.27));
        float v=halo(length(q)-.28-.051*bass-.041*energy,param(3));
        c+=mix(tint,palette(.091*float(i)+.044*t),.74)*v*(.54+.46*mid+.39*energy);
    }
    return c;
}

vec3 tetrahedra(vec2 p) {
    vec3 c=vec3(0.);
    const vec3 corners[4]=vec3[4](vec3(1,1,1),vec3(-1,-1,1),vec3(1,-1,-1),vec3(-1,1,-1));
    for(int i=0;i<5;i++) {
        if(float(i)>=round(param(0))) break;
        float k=float(i);
        float energy=react((k+.5)/round(param(0)));
        vec2 projected[4];
        for(int j=0;j<4;j++) {
            vec3 v=corners[j]*.51;
            v.xy=spin(k*1.257)*v.xy;
            v.xz=spin(t*param(2))*v.xz;
            v.yz=spin(t*param(2)*.67+.23)*v.yz;
            projected[j]=v.xy*(1.+.11*bass+.094*energy)/(1.+.33*v.z);
        }
        float d=9.;
        for(int j=0;j<3;j++)
            for(int l=j+1;l<4;l++)
                d=min(d,bar(p,projected[j],projected[l]));
        vec3 color=mix(tint,palette(.2*k),param(4));
        c+=color*(halo(d,param(1))*(1.26+high)+(.21+.22*energy)*param(3)*halo(d,param(1)*4.));
    }
    return c;
}

float polygon(vec2 p,float sides,float rotation) {
    float arc=TAU/sides;
    float a=mod(angleOf(p)+rotation,arc)-arc*.5;
    return length(p)*cos(a);
}

vec3 beacon(vec2 p) {
    float n=round(param(0)), spinRate=t*param(2);
    float r=polygon(p,n,spinRate+.34*beat);
    float edge=.59+.064*sin(t)*param(3)+.055*bass;
    float a=(angleOf(p)+spinRate)*n/TAU;
    // Each plate in a rotating facet occupies one logarithmic band.
    float plate=r/edge*param(4);
    float energy=react((mod(floor(a),n)+(floor(plate)+.5)/param(4))/n);
    float seam=halo(fract(plate)-.51,.077+.057*energy)+halo(fract(a)-.5,.04);
    float facets=.16+.14*cos(floor(a)*TAU/n+spinRate)+.26*energy;
    return tint*(halo(r-edge,.06)+solid(r-edge)*(facets+param(1)*seam*(.39+.53*mid)));
}

vec3 tree(vec2 p) {
    p.y+=.91;
    float size=.52;
    vec3 c=vec3(0.);
    for(int i=0;i<10;i++) {
        if(float(i)>=round(param(0))) break;
        float energy=react((float(i)+.5)/round(param(0)));
        float d=bar(p,vec2(0.),vec2(0.,size));
        float twig=halo(d,(.057+.027*energy)*size+.002);
        vec3 hue=mix(tint,palette(.085*float(i)+.041*t),param(4));
        c+=hue*twig*(1.06+mid)+hue*halo(length(p-vec2(0.,size)),.067*size+.006);
        p.y-=size;
        p.x=abs(p.x+.15*param(3)*size*sin(t+float(i)*.51));
        p=spin(param(1)+.117*bass+.063*energy)*p;
        size*=param(2);
    }
    return c;
}

vec3 torus(vec2 p,bool displaced) {
    vec2 q=spin(.41*sin(.38*t))*p;
    q.y/=param(4);
    float a=angleOf(q);
    float amp=react(abs(a)/PI);
    float ridge=displaced?param(3)*sin(round(param(2))*a+t)*(.11+.12*amp):.12*amp;
    float v=(length(q)-param(0)-ridge)/param(1);
    float skin=sqrt(max(0.,1.-v*v));
    if(displaced) {
        float streak=.61+.39*sin(31.*v+5.*a+.92*t);
        return tint*(.18+.51*skin+(.41+.32*amp)*streak+.23*mid)*solid(abs(v)-1.)+halo(v-.31,.16)*.52;
    }
    float u=(a+.23*t)*round(param(2))/TAU;
    float w=asin(clamp(v,-1.,1.))*round(param(3))/PI;
    float grid=halo(fract(u)-.5,.079)+halo(fract(w)-.5,.09);
    return tint*(.11+skin*(.38+.33*amp)+grid)*solid(abs(v)-1.);
}

vec3 fractal(vec2 p) {
    vec2 focus=vec2(param(2),param(3));
    vec2 point=p/(param(1)*(1.+.07*bass));
    point.x=mix(point.x,abs(point.x),param(7));
    vec2 c=focus+point*(1.-param(5))+.023*param(5)*vec2(cos(.61*t),sin(.37*t));
    vec2 z=point*param(5);
    float nearest=4.;
    for(int i=0;i<140;i++) {
        if(float(i)>=param(0)) break;
        z=vec2(z.x*z.x-z.y*z.y,2.*z.x*z.y)+c;
        float v=dot(z,z);
        nearest=min(nearest,abs(v-.59-.09*beat));
        if(v>16.) {
            float n=float(i)+1.-log2(.5*log(v));
            // Escape contours sweep the spectrum once per color cycle.
            float energy=react(.5-.5*cos(TAU*n*param(4)));
            vec3 hue=palette(.043*t+n*param(4)+.093*energy);
            vec3 bands=mix(tint,hue,.83)*(.23+.77*smoothstep(1.,18.,n))*(.71+.58*mid+.47*energy);
            vec3 filigree=tint*halo(nearest,.052)*(.91+high);
            return mix(bands,.26*bands+filigree,param(6));
        }
    }
    return tint*(.013+param(6)*halo(nearest,.017));
}

vec3 electric(vec2 p,vec2 uv) {
    vec3 c=tint*.19*halo(p.y,.34*param(2));
    float voice=wave(uv.x);
    float energy=react(uv.x);
    for(int i=0;i<18;i++) {
        float k=float(i);
        if(k>=round(param(0))) break;
        float y=voice*param(1)+param(4)*sin(p.x*2.8+k*.26+t)*.23;
        y+=param(1)*((.38+.14*energy)*sin(4.*p.x+k+t)+.037*cos(29.*p.x+k+t));
        vec3 hue=mix(tint,tint.brg,k/param(0));
        c+=hue*(.89+high)*halo(p.y-y,param(3))+hue*(.086+.12*energy)*halo(p.y-y,.08);
    }
    return c;
}

vec3 poly(vec2 p) {
    vec3 c=vec3(0.);
    for(int i=0;i<12;i++) {
        float k=float(i);
        if(k>=round(param(0))) break;
        float r=polygon(p,round(param(1)),.24*t+k*param(3));
        float target=.11+.69*k/param(0)+.2*react((k+.5)/round(param(0)));
        c+=mix(tint,palette(k/param(0)),.59)*halo(r-target,param(4))*param(2);
    }
    return c;
}

vec3 screen(vec2 p) {
    vec2 q=p*(1.+.22*param(1)*dot(p,p));
    float u=(q.x*.31+.5)*round(param(3));
    float x=floor(u)/param(3);
    float amplitude=react(x+.5/param(3));
    float y=abs(q.y)-abs(q.x)*param(2);
    float band=solid(abs(y)-amplitude*.61)*step(.09,fract(u));
    float raster=.78+.22*sin(q.y*param(0)*PI);
    float noise=hash2(floor(p*vec2(128.,300.))+floor(t*15.));
    vec3 col=mix(tint,tint.brg,clamp(.7*abs(q.x),0.,1.));
    return col*raster*(.11+.66*band+halo(y-.19*wave(x),.029)+noise*.42*param(4));
}

vec3 ink(vec2 p) {
    p=spin(param(6))*p;
    float arc=PI/round(param(1));
    float a=abs(mod(angleOf(p)+.5*PI,2.*arc)-arc);
    vec2 q=length(p)*vec2(cos(a),sin(a))/param(0);
    vec2 b=q;
    for(int i=0;i<5;i++) {
        float k=float(i)+1.;
        b+=.45*sin((k+2.)*b.yx+t*param(2)+k)/k;
    }
    float stain=sin(17.*b.x+t*.43)*cos(21.*b.y)+.31*sin(b.y*59.+b.x*27.);
    float energy=react(a/arc);
    float shape=length(b)-.61-.17*bass+.21*stain;
    float facet=abs(b.x)+.74*abs(b.y)-.73-.23*mid;
    shape=mix(shape,facet,param(5))-.13*energy;
    float printLine=cos(22.*b.x+17.*b.y-.81*t);
    vec3 dye=tint*(.39+.28*printLine+.2*high+.25*energy);
    dye+=param(5)*(.41+.35*bass)*halo(b.x-.21*wave(q.y*.42+.5),.031);
    return mix(vec3(.88,.84,.78)*param(4),dye,1.-smoothstep(-param(3),param(3),shape))
           +tint*.31*halo(shape,.043);
}

vec3 console(vec2 p) {
    float n=round(param(0));
    float slot=(p.x+.5*3.1)*n/3.1;
    float h=param(3)*(.22+react((floor(slot)+.5)/n));
    float x=fract(slot)-.5;
    float y=abs(p.y+.47);
    float tube=capsule(vec2(x,y-.63),vec2(.39,.63),.15);
    float dotMask=length(fract(vec2(x*6.,y*31.))-.5)-param(2);
    vec3 light=mix(tint,tint.bgr,.4+.37*cos(floor(slot)*.62));
    vec3 c=light*(halo(tube,.083)*.31+solid(dotMask)*solid(tube)*step(y,h));
    c+=light*halo(tube,.31)*halo(y-h,.3)*param(1);
    c+=vec3(.76,.79,.86)*halo(x+.29,.021)*solid(tube);
    return c*step(abs(p.x),1.55)*(p.y<-.47?param(4):1.);
}

vec3 painting(vec2 p) {
    vec2 center=vec2(.56,param(2)+.31);
    vec2 delta=p-center;
    float height=p.y-param(2);
    vec2 q=p;
    if(height>=0.) q=center+spin(param(1)*sin(length(delta)*3.+.27*t))*delta;
    else q.x+=.053*sin(height*49.+t)*(1.+bass);
    q*=vec2(19.,48.)/param(0);
    float seed=hash2(floor(q));
    float energy=react(fract(.5+(floor(q.x)+.5)*param(0)/57.));
    float stroke=halo(length((fract(q)-.5)*vec2(.64,1.)),.38);
    vec3 hue=mix(tint,tint.bgr,smoothstep(0.,.94,abs(height)));
    hue*=.41+.34*seed+(.39+.52*energy)*stroke;
    float sun=solid(length(delta)-param(3));
    if(height>=0.) hue+=vec3(1.,.87,.54)*(sun+.42*halo(length(delta),.35));
    else hue=hue*.56+vec3(1.,.77,.53)*halo(delta.x+seed*.33-.165,.21)*param(4)*(.33+seed+.51*mid);
    float hills=.22*sin(p.x*3.2)+.083*cos(p.x*5.6)-.3*p.x;
    return mix(hue,.14*hue,step(0.,height)*step(height,hills));
}

vec3 logo(vec2 p,vec2 uv) {
    float width=2.4+.11*bass;
    float coverage=words(p,width);
    float stroke=param(0);
    float border=max(max(words(p+vec2(stroke,0.),width),words(p-vec2(stroke,0.),width)),
                     max(words(p+vec2(0.,stroke),width),words(p-vec2(0.,stroke),width)));
    vec3 color=mix(tint,palette(uv.x-.19*t),param(2));
    float band=react((floor(uv.x*71.)+.5)/71.);
    float letteringLight=param(4)*coverage+(border-coverage)*(1.3+.67*band);
    for(int i=1;i<=6;i++) {
        float k=float(i);
        if(k>round(param(1))) break;
        letteringLight+=.34*words(p,width+k*(.13+.21*beat))/k;
    }
    float y=abs(p.y)-.34;
    float eq=step(0.,y)*step(y,.55*band)*step(.17,fract(71.*uv.x));
    return color*(letteringLight+param(3)*eq*.76)+tint*.18*halo(p.y,.36);
}

vec3 laser(vec2 p) {
    vec3 c=vec3(0.);
    float y=abs(p.y+.51);
    float count=round(param(0));
    float offset=wave(clamp(.72*y,0.,1.))*param(4);
    for(int i=0;i<9;i++) {
        float k=float(i);
        if(k>=count) break;
        float x=2.4*(k/(count-1.)-.5);
        float a=atan(p.x-x+offset,y+.0001);
        float shift=sin(1.6*t+k)*param(3)*(.63+.37*beat);
        float u=(a+shift)/(param(2)*(.72+.32*bass));
        float v=(.5+.5*u)*round(param(1));
        float energy=react((k+(floor(v)+.5)/round(param(1)))/count);
        float line=halo(fract(v)-.5,.063+.061*energy);
        vec3 hue=mix(tint,palette(k/count+.04*t),.69);
        c+=hue*(line+.069)*step(abs(u),1.)*halo(y,1.27)*(1.25+mid);
        c+=vec3(.8,.85,1.)*halo(length(vec2(p.x-x,y)),.027);
    }
    return c*(p.y<-.51?param(5):1.);
}

vec3 pillars(vec2 p) {
    vec3 c=vec3(0.);
    for(int i=0;i<3;i++) {
        float k=float(i), x=p.x*param(0)*(.51-.082*k)+t*param(2)*(1.+k);
        float energy=react(fract((floor(x)+.5)/param(0)+.5+.13*k));
        float radius=param(1)*(.43+.052*bass);
        float cy=.41*sin(floor(x)*1.97+t*.5+k);
        float h=.08+energy*param(4);
        vec2 q=vec2(fract(x)-.5,(p.y-cy)*param(0)*.37);
        float d=capsule(q,vec2(radius,h*param(0)*.37),min(radius,h*param(0)*.36));
        vec3 hue=mix(tint,tint.brg,.36*k);
        float glass=halo(q.x+radius*.67,.043)*param(3);
        c+=hue*(.16+.19*k)*(halo(d,.081)+solid(d)*(.39+glass));
    }
    return c;
}

vec3 atlas(vec2 p) {
    vec2 q=vec2(p.x,p.y/param(7));
    float r=length(q), a=angleOf(q)/TAU+.5+t*param(3)*.2;
    float scale=round(param(0));
    float u=a*scale, band=react(fract((floor(u)+.5)/scale));
    float rows=round(param(1)), count=round(param(2));
    float y=(r-.29)*rows*1.87;
    float ticks=halo(fract(u)-.5,.077)*solid(abs(r-.84)-.038);
    float spokes=halo(fract(a*count)-.5,.013);
    float width=param(9);
    float ring=halo(fract(y)-.5,width);
    float amplitude=.25+.54*param(4)*band;
    float radial=step(.29,r)*(1.-smoothstep(.78,.86,r));
    int kind=int(round(param(5)));
    vec3 hue=mix(tint,palette(a+.19*band),param(8));
    vec3 c=hue*(ticks+.61*halo(r-.805,.005));
    float chart=0.;
    if(kind==0) {
        chart=spokes+ring*.63+.57*step(r,.27+amplitude)*step(.15,fract(u));
    } else if(kind==1) {
        float f=react((floor(y)+.5)/rows);
        float d=length(vec2(fract(y),fract(u))-.5);
        float dotSize=.11+width+.14*f;
        chart=solid(d-dotSize)*(.24+.59*f+.37*amplitude);
    } else if(kind==2) {
        float petal=pow(abs(cos(PI*a*count)),.57);
        float shape=r-.34-petal*(.14+.39*amplitude);
        chart=solid(shape)*(.41+ring*.42)+halo(shape,width*.067);
    } else if(kind==3) {
        float turn=fract(y-a+.31*band*param(4));
        chart=halo(turn-.5,width)*(.46+.96*amplitude)+.33*spokes;
    } else if(kind==4) {
        for(int i=0;i<36;i++) {
            float k=float(i);
            if(k>=count) break;
            float f=react((k+.5)/count);
            float phase=TAU*(k/count+t*param(3)*.12);
            float end=phase+1.19+f*param(4)*3.12;
            vec2 first=.71*vec2(cos(phase),sin(phase));
            vec2 last=.71*vec2(cos(end),sin(end));
            chart+=halo(bar(q,first,last),width*.071)*(.44+.65*f);
        }
        chart+=ring*.26;
    } else {
        float sweep=fract(a-t*.26);
        chart=ring*.41+spokes+.72*halo(sweep,width)+halo(r-.28-amplitude*.55,.014);
    }
    c+=hue*chart*radial;
    c+=tint*words(q,.51)+.21*tint*halo(r-.28,.046);
    return mix(c,vec3(.95,.92,.84)-min(vec3(.72),c.brg),param(6));
}

vec3 flow(vec2 p) {
    vec3 c=vec3(0.);
    float count=round(param(0));
    float u=p.x*.33+.5;
    float bend=sin(p.x*3.7+t)*param(1);
    int style=int(round(param(5)));
    if(style>=2) {
        float columns=style==4?7.:count;
        float rows=style==4?ceil(count/7.):9.;
        vec2 chart=vec2(u, .47-.57*p.y/param(2))*vec2(columns,rows);
        if(style==5) chart.x+=.5*mod(floor(chart.y),2.);
        vec2 index=floor(chart);
        float band=style==4?(index.y*7.+index.x)/count:index.x/columns;
        float strength=react(band+.5/(style==4?count:columns));
        float pulse=.5+.5*cos(index.y*1.13+t*param(3)*3.+index.x*param(1));
        vec2 cell=fract(chart)-.5;
        float d=style==5?max(abs(cell.x),abs(cell.y)*.866+.5*abs(cell.x)):max(abs(cell.x),abs(cell.y));
        float opacity=.14+strength*(.54+.76*pulse);
        if(style==2) opacity*=.11+.89*step(rows-1.-index.y,strength*rows);
        vec3 hue=mix(tint,palette(band*.75+.08*pulse),param(7));
        if(index.y>=0. && index.y<rows && index.x>=0. && index.x<columns && band<1.)
            c=hue*opacity*solid(d-.31-param(6));
    } else {
        for(int i=0;i<36;i++) {
            float k=float(i);
            if(k>=count) break;
            float pos=k/count, amp=react((k+.5)/count);
            float y=(pos-.5)*1.74*param(2)+.41*sin(pos*TAU+bend*3.)*sin(PI*u);
            y+=.18*amp*sin(u*4.+k+t);
            if(style==1) y=mix(y,floor(y*16.)/16.,.84);
            float node=halo(fract(u-t*param(3)*.39+pos*4.)-.5,param(6));
            vec3 hue=mix(tint,palette(pos*.73),param(7));
            c+=hue*(halo(p.y-y,style==1?.013:.005)*(.24+amp)+node*halo(p.y-y,.026));
        }
    }
    return c+tint*words(p-vec2(-.67,.77),1.26)*param(4);
}

vec3 crowd(vec2 p) {
    vec2 light=vec2(param(1),param(2));
    float a=angleOf(p-light);
    float rays=.5+.5*cos(a*round(param(3))+cos(t));
    vec3 c=tint*(.21+.52*param(4)*rays)*halo(length(p-light),1.3);
    c+=vec3(1.,.84,.58)*halo(length(p-light),.18);
    for(int i=0;i<7;i++) {
        float k=float(i);
        float x=p.x*param(0)/(.83+.29*k)+k+t*.12;
        float n=hash2(vec2(floor(x),k));
        float energy=react(n);
        float y=p.y+.087*k-.22-.13*n-.12*bass*sin(n*11.+3.*t)-.091*energy;
        vec2 q=vec2(fract(x)-.5,y*param(0)/(.83+.29*k));
        float d=min(length(q)-.23,box(q+vec2(0.,.9),vec2(.32,.58)));
        c=mix(c,.071*tint*(1.-.114*k),solid(d))+tint*halo(d,.059)*(.26+.27*energy);
    }
    return c;
}

vec3 bounce(vec2 uv) {
    vec3 c=vec3(0.);
    vec2 size=param(1)*vec2(1.,.25*resolution.x/resolution.y);
    for(int i=0;i<9;i++) {
        float k=float(i);
        if(k>=round(param(0))) break;
        vec2 travel=vec2(.52,.76)*param(2)*t+vec2(.28,.73)*k;
        vec2 reflected=abs(mod(travel,2.)-1.);
        vec2 center=.5*size+reflected*(1.-size);
        vec3 hue=mix(tint,palette(.21*floor(travel.x)+.13*floor(travel.y)),param(3));
        vec2 q=(uv-center)/size;
        // Anchor the spectrum to the moving word, keeping its bounce exact.
        float energy=react(fract((k+.5+q.x)/round(param(0))));
        float light=lettering(.5+q);
        c+=hue*(light*(.86+.41*bass+.25*energy)+(.47+.46*energy)*param(4)*halo(length(q),.48));
    }
    return c;
}

vec3 tunnel(vec2 p) {
    float r=length(p);
    float path=-log(max(r,.0001))/param(1)+t*param(3);
    float a=(angleOf(p)/TAU+param(2)*.16*floor(path))*round(param(0));
    vec2 tile=vec2(a,path);
    float h=hash2(floor(tile));
    float energy=react(fract((floor(a)+.5)/round(param(0))+.19*floor(path)));
    vec2 cell=abs(fract(tile)-.5);
    float edge=halo(max(cell.x,cell.y)-.5,param(4)*(1.+.82*energy));
    vec3 color=mix(tint,tint.bgr,h)*(1.+.49*energy);
    return color*(edge+step(.74,h)*.54)*(1.-halo(r,.33))*(.68+.49*mid)+tint.brg*halo(r,.104);
}

vec3 traveler(vec2 p) {
    float orbit=t*param(1);
    vec3 c=param(4)*sparkles(p+vec2(orbit*.1,0.),25.)+tint*.17*halo(p.y+.79,.47);
    vec2 q=spin(.12*sin(orbit))*((p-.26*vec2(cos(orbit),sin(orbit*1.33)))/param(0));
    float shell=capsule(q-vec2(0.,.24),vec2(.363,.257),.092);
    float body=capsule(q+vec2(.0,.28),vec2(.251,.216),.058);
    float visor=capsule(q-vec2(.0,.27),vec2(.263,.121),.061);
    float arm=bar(vec2(abs(q.x),q.y),vec2(.22,-.16),vec2(.46,-.29+.26*sin(t*2.)));
    float feet=capsule(vec2(abs(q.x)-.137,q.y+.58),vec2(.083,.12),.043);
    float robot=min(min(shell,body),min(feet,arm-.048));
    vec3 chrome=mix(tint,vec3(.93,.96,1.),.51)*(.59+.41*cos(13.*q.y));
    c=mix(c,chrome,solid(robot));
    c=mix(c,.076*tint,solid(visor));
    // Miniature spectrum reflected across the visor below the eyes.
    float stripe=(q.x+.26)/.52*32.;
    float reflection=react((floor(stripe)+.5)/32.);
    c+=tint*solid(visor)*step(.22,fract(stripe))*smoothstep(.13,.16,q.y)
        *solid(q.y-.145-.088*reflection)*reflection*param(3);
    c+=tint*halo(length(vec2(abs(q.x)-.11,q.y-.27)),.041)*param(3)*(1.5+bass);
    vec2 top=vec2(.07*sin(t),.52+.19*param(2));
    c+=tint*(solid(bar(q,vec2(0.,.47),top)-.009)+halo(length(q-top),.029)*2.);
    return c+tint*halo(robot,.015);
}

vec3 scene(vec2 p,vec2 uv,int id) {
    if(id==0) return stage(p);
    if(id==1) return fleet(p);
    if(id==2) return crystal(p);
    if(id==3 || id==22) return city(p,id==22);
    if(id==4) return piano(p,uv);
    if(id==5) return mandala(p);
    if(id==6) return tetrahedra(p);
    if(id==7) return beacon(p);
    if(id==8) return tree(p);
    if(id==9 || id==24) return torus(p,id==24);
    if(id==10) return fractal(p);
    if(id==11) return electric(p,uv);
    if(id==12) return poly(p);
    if(id==13) return screen(p);
    if(id==14) return ink(p);
    if(id==15) return console(p);
    if(id==16) return painting(p);
    if(id==17) return logo(p,uv);
    if(id==18) return laser(p);
    if(id==19) return pillars(p);
    if(id==20) return atlas(p);
    if(id==21) return flow(p);
    if(id==23) return crowd(p);
    if(id==25) return bounce(uv);
    if(id==26) return tunnel(p);
    return traveler(p);
}
