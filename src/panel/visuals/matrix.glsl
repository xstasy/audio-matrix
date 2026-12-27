// All fourteen effects address the same physical dot grid. Color and audio
// are sampled at LED centers, then the diode lens is shaded per fragment.
float seed(vec2 point) {
    vec3 u=fract(point.xyx*vec3(.1312,.1423,.174));
    u+=dot(u,u.yzx+24.743);
    return fract((u.x+u.y)*u.z);
}
float past(float bin,float rows) {
    return history(vec2(signalUV(bin),(clamp(rows,0.,127.)+.5)/128.));
}
float marquee(vec2 p,vec2 size,float shift) {
    vec2 q=(p+vec2(shift,0.))/size+.5;
    q.x=fract(q.x);
    return lettering(q);
}
vec3 visor(vec2 v,float motif,float pulse,float hue) {
    float mask;
    if(motif<.5) { // eyes
        vec2 q=abs(v);
        float blink=1.-smoothstep(.06,.14,abs(fract(t*.31)-.5));
        float eye=abs(q.x-8.);
        mask=step(eye,4.5)*step(q.y,mix(3.,.6,blink)+.75*pulse);
        mask*=step(eye+q.y,6.5);
        mask*=smoothstep(1.3,2.3,length(vec2(eye,v.y)-vec2(1.+sin(t*2.),0.)))+.85*blink;
    } else if(motif<1.5) { // heart
        vec2 q=vec2(abs(v.x),v.y)/(5.2+.65*sin(t*4.)+1.9*pulse);
        mask=step(length(q-vec2(.46,-.34)),.55)+step(q.x+q.y,1.)*step(-.34,q.y);
        mask=clamp(mask,0.,1.)*(.8+.28*cos(q.y*3.+t));
    } else if(motif<2.5) { // scanner
        float head=16.*sin(1.8*t);
        mask=exp(-.22*abs(v.x-head)-.63*abs(v.y))*(1.6+pulse);
        mask+=.14*step(abs(v.y),.6);
    } else { // comet
        float tail=mod(14.*t-v.x,40.);
        float h=3.*sin(.27*v.x-1.2*t);
        mask=exp(-.16*tail-.65*abs(v.y-h))*(2.+pulse);
        mask+=.25*step(.97,seed(v))*(.5+.5*sin(v.x+t*4.));
    }
    return palette(hue*(.017*v.x+.08*t))*mask*(1.+.46*pulse);
}

vec3 scene(vec2 p,vec2 uv,int id) {
    float a=param(0), b=param(1), c=param(2), d=param(3);
    vec2 grid=max(vec2(4.),round(resolution/param(4)));
    vec2 pos=uv*grid;
    vec2 cell=mod(floor(pos),grid);
    vec2 f=(cell+.5)/grid;
    vec2 v=(f-.5)*grid;
    float x=f.x, y=f.y, r=length(v);
    float theta=atan(v.y,v.x+.00001);
    vec3 col=vec3(0.);
    if(id==0) { // Spectra Bars
        float bands=round(a);
        float band=floor(bands*x);
        float u=(band+.5)/bands;
        // Each history column already holds the loudest bin of the whole bar.
        float power=history(vec2(u,.5/128.));
        float cap=power;
        for(int i=1;i<=8;++i) {
            float age=float(i)*(5.-.045*c);
            cap=max(cap,history(vec2(u,(age+.5)/128.))-age*(.003+.00021*c));
        }
        float gap=step(b*.005,min(fract(x*bands),1.-fract(x*bands)));
        float h=grid.y-1.-cell.y;
        float fill=clamp(power*(grid.y-2.)+.35-h,0.,1.);
        float peak=step(abs(h-round(cap*(grid.y-2.)+1.)),.49)*smoothstep(.01,.12,cap);
        col=(palette((.78*u+.22*y)*d)*fill*(1.2-.68*y)+vec3(1.,.94,.82)*peak)*gap;
    } else if(id==1) { // Digital Rain
        float hash=seed(vec2(cell.x,4.));
        float energy=react(x);
        float cycle=grid.y+c;
        float clock=(t*a*(.55+.8*hash))/cycle+seed(vec2(cell.x,8.));
        float head=fract(clock)*cycle;
        float z=head-cell.y;
        float gate=step(seed(vec2(cell.x,floor(clock))),b*.01+.45*d*beat);
        float tail=c*(1.+.52*energy);
        float trail=step(0.,z)*(1.-smoothstep(.6*tail,tail,z))*exp(-2.*z/tail);
        float spark=.42+.58*seed(cell+floor(clock));
        col=(palette(.068*hash)*spark*(.85+energy)+vec3(.82,1.,.92)*exp(-abs(z)*1.7))*trail*gate;
    } else if(id==2) { // Scrolling Text
        float width=abs(a)<.05 ? grid.x*min(1.,b*.5) : max(grid.x,grid.y*1.96*b);
        vec2 size=vec2(width,width*.25);
        vec2 loc=v-vec2(0.,round(c));
        float face=abs(a)<.05 ? lettering(loc/size+.5) : marquee(loc,size,a*t);
        float tail=0.;
        if(d>0. && abs(a)>=.05) {
            for(int i=1;i<=4;++i) {
                tail+=marquee(loc,size,a*t+sign(a)*float(i))*exp(-float(i)*.6);
            }
        }
        float energy=react(x);
        col=palette(.18*x+.08*sin(t*.4)+.07*energy)*face*(1.+.5*beat)+tint*tail*.006*d;
        float eq=energy*min(5.,.15*grid.y);
        col+=tint*.34*step(min(cell.y,grid.y-cell.y-1.)+.4,eq);
    } else if(id==3) { // Aurora Grid
        vec2 q=v*(.145*45./b);
        float energy=react(x);
        float clock=t*.027*a;
        float z=sin(q.x+.56*clock)+.63*sin(q.x*.68+q.y*.72-clock);
        float h=q.y+.65*z+.55*cos(1.4*q.x-.9*clock)+1.25*energy;
        float light=exp(-.65*abs(h))*(.57+.43*cos(3.*h+z));
        light+=.29*exp(-abs(sin(.67*h+z))*4.);
        col=palette(.15*z+.16*y+.03*t)*light*(.02*c+.74*energy+beat*d);
    } else if(id==4) { // Spin Daddy
        float scale=r/grid.y;
        float twist=theta-.047*a*t+3.6*scale;
        float n=round(b);
        float blob=cos(twist*n);
        float energy=react(.5-.5*cos(twist));
        float width=.12+.003*d+.034*energy;
        float radius=.29+.05*c*level+.05*sin(t*1.6+twist*n)+.047*energy;
        float dist=(1.-blob)*(.4-.0027*d)+abs(scale-radius);
        col=palette(floor(twist*n/TAU+.5)/n+.04*t)*exp(-dist/width)*(1.9+beat);
    } else if(id==5) { // Watson and Crick
        // The two strands follow the left and right spectra separately.
        vec4 signal=readSignal(x);
        float phase=TAU*x*b-.065*a*t;
        float h=sin(phase)*grid.y*c;
        float front=.5+.5*cos(phase);
        float rung=step(abs(v.y),abs(h))*step(mod(cell.x,round(d)),.2);
        col=palette(.05+.26*front)*(.27+signal.x)*rung;
        col+=tint*(.61+.76*front)*exp(-(.94-.46*signal.z)*abs(v.y-h));
        col+=palette(.43)*(.61+.76*(1.-front))*exp(-(.94-.46*signal.w)*abs(v.y+h));
    } else if(id==6) { // Light Rays
        float n=round(b);
        float ray=(theta+t*.04*c)*n/TAU;
        float u=fract(floor(ray+.5)/n);
        float power=react(u+.5/n);
        float extent=grid.y*(d+.52*power);
        float edge=abs(fract(ray+.5)-.5)*TAU/n;
        float light=1.-smoothstep(.004*a,.012*a+.86/(r+1.),edge);
        light*=1.-smoothstep(.66*extent,extent+1.,r);
        col=palette(u+.05*t)*light*(.57+power)+tint*.87*exp(-.25*r);
    } else if(id==7) { // Club Strobe, only the passing ring gets a beat accent
        float ring=(r-t*a)/c;
        float wavefront=abs(fract(ring+.5)-.5)*c;
        float energy=react(abs(theta)/PI);
        float light=exp(-1.2*wavefront/min(b*(1.+.4*energy),c*.31));
        vec3 ink=palette(.13*floor(ring+.5)+.08*t+.12*energy);
        col=mix(ink,vec3(1.),beat*d)*light*(.74+.39*level+.17*cos(theta*6.+t));
    } else if(id==8) { // Waterfall
        float row=b>=.5 ? grid.y-cell.y-1. : cell.y;
        float age=row*min(30./a,127./(grid.y-1.));
        float power=max(0.,past(x,age)-c)/(1.-c);
        col=palette((.76*x-.26*power)*d)*power*(1.42-.47*age/127.);
        if(row<.5) col+=tint*(.16+.74*spec(x))*(.65+beat);
    } else if(id==9) { // Cell Block 4, successive generations grow from staggered seeds
        vec2 tile=floor(cell/6.);
        float clock=t*a*.11;
        float energy=react((tile.x+.5)/ceil(grid.x/6.));
        for(int i=0;i<2;++i) {
            float gen=floor(clock)-float(i);
            float age=(clock-gen)*9.;
            vec2 origin=tile*6.+floor(vec2(seed(tile+gen),seed(tile-gen+42.))*6.);
            vec2 dist=abs(cell-origin);
            float born=floor(max(dist.x,dist.y)+seed(cell+gen)*2.);
            float activeCell=step(seed(vec2(gen,tile.x*56.+tile.y)),b*1.65+d*beat*.46);
            float life=step(born,age)*exp(-abs(age-born)/(.78+c*.046+energy));
            col+=activeCell*palette(.07*born+.19*gen)*life*(.72+.66*energy);
        }
    } else if(id==10) { // Pitch Stream
        float age=(grid.x-cell.x-1.)*min(30./a,127./(grid.x-1.));
        vec4 note=texture(letters,vec2(.5,(age+.5)/128.));
        float power=note.a;
        float peak=.5+.5*(note.g-note.r)/max(power,.00001);
        float fill=max(0.,power-d)/(1.-d);
        float height=abs(v.y)*2./grid.y;
        col=palette(.78*peak)*(.25+.98*fill)*(1.-smoothstep(fill,fill+.04,height))*smoothstep(0.,.04,fill);
        col+=vec3(.67,.79,1.)*exp(-.9*abs(height-fill)*grid.y)*smoothstep(.01,.1,fill);
    } else if(id==11) { // Disco Drift
        float angle=t*.012*c;
        vec2 q=mat2(cos(angle),sin(angle),-sin(angle),cos(angle))*v/(b*(1.+beat*.19));
        q+=t*d*vec2(.78,.34);
        vec2 n=floor(q);
        vec2 midpt=abs(fract(q)-.5);
        float pattern=round(a);
        float check=mod(n.x+n.y,2.);
        if(pattern==1.) check=mod(n.x,2.);
        if(pattern==2.) check=1.-smoothstep(.26,.4,length(midpt));
        if(pattern==3.) check=.25+.75*seed(n);
        float edge=pattern==2. ? .22+.78*check :
                   1.-smoothstep(.38,.54,pattern==1.?midpt.x:max(midpt.x,midpt.y));
        float energy=react(seed(n));
        col=palette(.39*check+.13*sin(angle))*(.48+energy*(.45+.66*(1.-length(midpt))))*edge;
    } else if(id==12) { // GIF Matrix
        float scale=max(1.,floor(min(grid.x/40.,grid.y/16.)));
        vec2 origin=vec2(0.,(b-.5)*max(0.,grid.y-16.*scale));
        vec2 pixel=floor((v-origin)/scale)+.5;
        if(abs(pixel.x)<20. && abs(pixel.y)<8.) {
            float energy=react(pixel.x/40.+.5);
            col=visor(pixel,round(a),c*beat,d)*(1.+.52*energy);
        }
    } else { // Test Pattern
        float u=floor(x*16.)/16.;
        float border=step(min(min(cell.x,grid.x-1.-cell.x),min(cell.y,grid.y-1.-cell.y)),.1);
        float scan=mod(t*a-cell.x,grid.x);
        float bar=step(1.-.42*spec(u),y);
        vec3 color=palette(b/360.+u);
        col=color*(.36*step(y,.37)+.76*bar+.03);
        col+=tint*exp(-scan/(.45+.19*c))+.85*color*border*(.61+d*beat);
    }

    float lamp=max(col.r,max(col.g,col.b));
    col=mix(col,vec3(1.,.046,.015)*lamp,step(.5,param(7)));
    vec2 lens=fract(pos)-.5;
    float radius=length(lens);
    float aa=.66/(param(4)*ub.sceneInfo.y);
    float rim=.5*(1.-param(5));
    float cover=1.-smoothstep(rim-aa,rim+aa,radius);
    float shine=exp(-42.*dot(lens+.08,lens+.08));
    float halo=exp(-7.*radius*radius)*param(6);
    vec3 unlit=vec3(.027,.035,.048)*(.7+.54*shine);
    return (unlit+col*(.89+.31*shine))*cover+col*.5*halo+vec3(.005,.007,.012);
}
