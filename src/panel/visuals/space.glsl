mat2 turn(float a) {return mat2(cos(a),sin(a),-sin(a),cos(a));}
float glow(float d,float w) {return exp(-abs(d)/w);}
float polar(vec2 p) {return atan(p.y,p.x+.000001);}
vec2 unitArc(float a) {return vec2(cos(a),sin(a));}

float randomCell(vec2 p) {
    vec3 a=fract(p.xyx*vec3(.1031,.103,.0973));
    a+=dot(a,a.yzx+33.33);
    return fract((a.x+a.y)*a.z);
}

float haze(vec2 p) {
    float sum=0., gain=.52;
    for(int i=0;i<4;i++) {
        vec2 q=floor(p), f=fract(p);
        f=f*f*(3.-2.*f);
        float l=mix(randomCell(q),randomCell(q+vec2(1.,0.)),f.x);
        float h=mix(randomCell(q+vec2(0.,1.)),randomCell(q+1.),f.x);
        sum+=mix(l,h,f.y)*gain;
        gain*=.51;
        p=mat2(1.82,1.16,-1.16,1.82)*p;
    }
    return sum;
}

float stars(vec2 p,float density,float width) {
    vec2 tile=p*density;
    vec2 id=floor(tile);
    float n=randomCell(id);
    vec2 q=fract(tile)-.14-.72*vec2(n,randomCell(id+13.2));
    return glow(length(q),width)*smoothstep(.45,.91,n)*(.84+.24*cos(n*99.+t)+high*.43);
}

vec3 ether(vec2 p) {
    float n=haze(p*1.28);
    vec3 c=vec3(.004,.005,.018)+pow(n,4.)*(.34*tint+.15*tint.brg);
    c+=vec3(.7,.79,1.)*(stars(p,31.,.038)+.57*stars(p,62.,.031));
    return c;
}

vec3 sun(vec2 p, vec3 color,float size) {
    float r=length(p)/size;
    float plasma=haze(p/size*2.4+t*.36);
    float corona=react(abs(polar(p))/PI);
    float fire=glow(r-.94,.29+.17*corona)*(.36+plasma*1.57+.31*corona);
    float flare=glow(p.y,.009)*glow(r,2.9);
    vec3 c=color*(glow(r,1.75)*.64+fire+flare*.61);
    return c+vec3(1.,.84,.58)*(.3+plasma*.88)*(1.-smoothstep(.82,1.,r));
}

vec3 planet(vec2 p,vec3 base,float size) {
    vec2 q=p/size;
    float r=dot(q,q);
    vec3 n=vec3(q,sqrt(max(0.,1.-r)));
    float light=.22+max(0.,dot(n,vec3(-.63,.26,.73)));
    float bands=haze(n.xy*vec2(2.8,9.)+vec2(.14*t,0.));
    return base*light*(.73+.52*bands)+vec3(.25,.52,.85)*glow(r-1.,.15);
}

vec3 binary(vec2 p,bool trails) {
    float phase=param(2)*t;
    vec2 pt=unitArc(phase)*vec2(1.,param(1))*param(0);
    float size=param(3)*(1.+.23*bass);
    vec3 c=ether(p);
    vec3 cool=tint.brg*.81+.16;
    if(trails) {
        vec2 orbit=vec2(p.x,p.y/param(1));
        float r=length(orbit);
        float a=polar(orbit)-phase;
        float charge=react(.5+.5*cos(a));
        float drift=(.074+.046*charge)*sin(7.*a+t);
        float dust=stars(turn(-phase)*orbit,64.,.12);
        float train=glow(r-param(0)+drift,.096+.035*charge);
        vec3 hue=mix(tint,cool,.5+.5*cos(a));
        c+=param(4)*hue*train*(.51+1.99*dust+glow(r-param(0),.024));
    } else {
        vec2 axis=turn(-polar(pt))*p;
        float d=max(.06,length(pt));
        float u=axis.x/d;
        float stream=axis.y+.19*sin(u*PI)*d;
        float flow=react(.5+.5*u);
        float flicker=.71+.29*cos(26.*u+t*3.)+.36*flow;
        c+=param(4)*mix(tint,cool,smoothstep(-d,d,axis.x))*glow(stream,.057+.031*flow)
             *(1.-smoothstep(.71,1.,abs(u)))*(1.21+mid)*flicker;
    }
    return c+sun(p-pt,cool,size*.84)+sun(p+pt,tint,size);
}

vec3 galaxy(vec2 p) {
    vec2 axis=turn(-.26)*p;
    axis.y/=param(3);
    axis=turn(-t*param(2))*axis;
    float r=length(axis);
    float twist=param(1)*log(1.+r);
    vec2 spiral=turn(twist)*axis;
    float spiralAngle=round(param(0))*polar(spiral);
    float gas=haze(spiral*3.);
    // Trace the bands outwards along the winding arms.
    float pitch=react(r*.81);
    float arms=smoothstep(-1.,1.,cos(spiralAngle+gas*2.1+.44*pitch));
    float body=exp(-1.58*r*r);
    float dust=stars(axis,129.,.138)+.69*stars(axis,63.,.081);
    float lanes=arms*gas+(.23+.71*arms)*dust*param(4)*(1.+.61*pitch);
    vec3 hue=mix(vec3(1.,.76,.53),tint,smoothstep(.02,.57,r));
    vec3 c=ether(p)+body*hue*lanes*(.93+.4*mid+.53*pitch);
    c+=vec3(1.,.85,.74)*glow(r,param(5)*(1.+.53*bass))*1.5;
    return c;
}

vec3 warp(vec2 p) {
    p-=param(3)*unitArc(.57*t);
    float r=max(.0001,length(p));
    float a=polar(p)/TAU;
    vec3 c=.34*ether(p);
    for(int i=0;i<3;i++) {
        float k=float(i);
        float count=round(param(1)*(.81+k*.23));
        float u=(a+param(2)*(.08*r-.046*t))*count;
        float h=randomCell(vec2(mod(floor(u),count),k));
        float flare=react(h);
        float z=fract(h*19.+t*.088*param(0));
        float distanceToHead=r-1.82*z*z;
        float stroke=glow(fract(u)-.5,.074)*glow(distanceToHead,.021+z*z*param(4)*(1.+.72*flare));
        c+=mix(tint,tint.bgr,h*.81)*stroke*z*(1.5+.6*mid+1.1*flare);
    }
    return c+.22*tint*glow(r,.46);
}

vec3 nova(vec2 p,bool bang) {
    float phase=fract(t*param(0));
    float r=length(p);
    float a=polar(p);
    float radius=param(1)*(.13+sqrt(phase)*.87);
    float spokes=a*round(param(2))/TAU;
    float seed=randomCell(vec2(floor(spokes),2.3));
    float shock=react(abs(a)/PI);
    float filament=glow(fract(spokes)-.5,.13+.043*shock)*seed;
    float gas=haze(p*4.+.36*t);
    float shell=glow(r-radius*(1.+.071*shock)+.19*(gas-.5),param(3)*(.37+.82*gas+.23*shock));
    vec3 hue=mix(tint,tint.brg,.43*gas);
    vec3 background=ether(p);
    vec3 c=background;
    if(bang) {
        vec2 field=p/(.32+phase);
        c+=hue*(.51*shell+filament*glow(r-seed*radius,.27)+2.3*stars(field,54.,.075));
        c+=vec3(1.,.77,.6)*glow(r,.14+phase*.21)*param(4)*(1.54+bass);
    } else {
        c+=hue*(shell*(1.43+mid)*gas+filament*glow(r-radius,.36))*param(4);
        c+=sun(p,tint,.073+.13*(1.-phase)+.041*bass);
    }
    return mix(c,background,smoothstep(.83,1.,phase)*.79);
}

vec3 disk(vec2 p,float tilt,float time,vec3 hue) {
    vec2 q=vec2(p.x,p.y/tilt);
    float r=length(q);
    float dust=haze(turn(2.9*r-time)*q*vec2(5.,9.));
    // Inner orbits carry bass. Higher frequencies light progressively wider orbits.
    float heat=react((r-.13)*.86);
    float band=sin(69.*r+3.8*dust+time+.93*heat);
    float mass=glow(r-.53,.49)*(.57+(.27+.19*heat)*band+.37*dust+.16*heat);
    return mix(hue,vec3(1.,.85,.58),.23*mass)*mass*(.26+mid*.42+dust);
}

vec3 cradle(vec2 p) {
    vec2 q=turn(param(2))*p;
    vec3 c=ether(p)+disk(q,param(3),t*.38,tint)*param(0);
    float width=.02+(.14+.079*react(abs(q.y)))*abs(q.y);
    float jet=glow(q.x+.03*sin(13.*q.y+t),width)*exp(-1.7*abs(q.y));
    c+=param(1)*jet*vec3(.56,.84,1.)*(.67+high+.16*sin(43.*abs(q.y)-5.*t));
    return c+sun(q,tint,param(4)*(1.+.32*bass));
}

vec3 debris(vec2 p) {
    vec2 orbit=vec2(p.x,p.y/param(2));
    float a=polar(orbit), r=length(orbit);
    float belt=param(1);
    vec3 c=ether(p)+sun(p,tint,.13+.074*bass);
    for(int i=0;i<5;i++) {
        float k=float(i);
        float u=(a-t*param(3)*(.52-.077*k))*round(param(4))/TAU;
        float seed=randomCell(vec2(mod(floor(u),round(param(4))),k));
        float lift=react(seed);
        float lane=belt*(.78+.1*k)+.08*sin(a*3.+k)+.034*lift;
        vec2 q=vec2((fract(u)-.5)*TAU*lane/param(4),r-lane-.06*seed);
        float radius=param(0)*(.009+.051*seed*seed)*(.86+.21*mid+.34*lift);
        float rock=length(q)-radius*(1.+.16*sin(5.*polar(q)+t+k));
        vec3 metal=mix(tint,vec3(.75,.8,.85),seed*.7);
        c=mix(c,metal*(.21+.76*smoothstep(-radius,radius,-q.y)),1.-smoothstep(0.,.005,rock));
    }
    return c;
}

vec3 tendrils(vec2 p) {
    vec2 q=turn(-param(3))*p;
    float count=round(param(1));
    float tension=react(.5+.35*q.x);
    float width=param(4)*(.23+.063*tension);
    vec3 c=ether(p)+tint*glow(q.y,.58)*param(2)*.21;
    for(int i=0;i<8;i++) {
        float k=float(i);
        if(k>=count) break;
        float angle=3.2*q.x+t*.66+TAU*k/count;
        float y=q.y-(.22+.06*bass+.063*tension)*sin(angle)-.26*sin(q.x*1.27+t*.43);
        float strand=sin(y*37.+q.x*61.+t);
        float d=abs(y)-width*(.88+.12*strand);
        vec3 braid=tint*(.53+.31*strand)*(.81+.25*cos(angle));
        c=mix(c,braid,1.-smoothstep(-.004,.004,d));
        c+=.52*tint*glow(d,.014);
    }
    return c+vec3(1.,.67,.28)*stars(q-vec2(t*.12,0.),param(0)*.36,.064)*(.7+high);
}

vec3 rings(vec2 p) {
    if(param(5)>.5) return tendrils(p);
    vec3 c=ether(p);
    vec2 plane=turn(-.33)*p;
    vec2 q=vec2(plane.x,plane.y/param(3));
    float r=length(q);
    float size=param(4)*(.91+.17*bass);
    vec3 orbit=vec3(0.);
    float arc=react(abs(polar(q))/PI);
    for(int i=0;i<8;i++) {
        if(float(i)>=round(param(1))) break;
        float k=float(i);
        float path=size+.19+.12*k;
        float dust=stars(turn(t/(1.+k))*q,param(0),.12);
        orbit+=mix(tint,tint.gbr,k*.097)*(.41*glow(r-path,.013+.009*arc)+(2.+1.4*arc)*dust*glow(r-path,.049));
    }
    float mask=1.-smoothstep(size-.005,size,length(p));
    c=mix(c,planet(p,tint,size),mask)+orbit*(1.-mask*step(0.,plane.y));
    return c+tint*param(2)*glow(length(p)-size,.047);
}

vec3 hole(vec2 p,bool storm) {
    vec2 q=turn(-param(3))*p;
    float r=max(.0001,length(q));
    float size=param(0)*(1.+.089*bass);
    float v=size/(r+.017);
    vec3 c=ether(q*(1.-v*v));
    if(storm) {
        vec2 warped=turn(2.1*param(1)*v)*q;
        float spray=stars(turn(-.34*t)*warped,83.,.136);
        c+=disk(warped,param(2),.48*t,tint)*(1.1+spray);
    } else {
        float bend=param(1)*.84*size*pow(min(1.,v),1.38);
        vec2 warped=vec2(q.x,q.y-bend);
        c+=disk(warped,param(2),.53*t,tint);
    }
    c*=smoothstep(size-.001,size+.009,r);
    float flare=react(abs(polar(q))/PI);
    c+=tint*param(4)*(.76*glow(r-size,.013)+.37*glow(r-1.19*size,.066))*(.78+.63*mid+.75*flare);
    if(!storm) c+=disk(q,param(2)*.69,.71*t,tint)*smoothstep(-.14,.16,-q.y);
    return c;
}

vec3 orbitSystem(vec2 p,bool growing) {
    float tilt=growing?param(2):param(1);
    float speed=growing?param(0):param(3);
    vec2 q=turn(-.13)*p;
    vec2 plane=vec2(q.x,q.y/tilt);
    vec3 c=ether(p);
    if(growing) c+=disk(q,tilt,t*speed,tint)*param(1);
    c+=sun(q,tint,(growing?.12:param(4))*(1.+.22*bass));
    float orbitLight=react(abs(polar(plane))/PI);
    for(int i=0;i<8;i++) {
        float k=float(i);
        float radius=growing?param(4):.29+.17*k;
        float a=t*speed/(.21+radius*1.56)+2.4*k;
        vec2 pos=radius*unitArc(a)*vec2(1.,tilt);
        float size=growing?param(3):(.028+.056*exp(-abs(k-4.)*.55))*param(2);
        if(!growing) {
            c+=tint*glow(length(plane)-radius,.004+.003*orbitLight)*param(0)*(1.+.47*orbitLight);
            if(i==5) c+=vec3(.85,.7,.57)*glow(length((q-pos)*vec2(1.,2.7))-1.68*size,.007);
        }
        vec3 base=growing?tint.bgr:palette(.18*k);
        if(length(q-pos)<=size)
            c=mix(c,planet(q-pos,base,size),1.-smoothstep(size-.004,size,length(q-pos)));
        if(growing) {
            c+=tint*stars(turn(.29*t)*plane,69.,.12+.054*orbitLight)*glow(length(plane)-radius,.18);
            break;
        }
    }
    return c;
}

vec3 wrinkle(vec2 p) {
    float r=length(p);
    float w=sin(r*param(0)-t*param(2)*7.)*(.77+.72*bass+.48*react(r*.73));
    vec2 q=turn(.43*param(1)*w/(.61+r))*p;
    q.y+=.36*param(4)*w/(1.+r);
    vec2 grid=q*param(3)*.31;
    vec2 width=vec2(.043)+.46*fwidth(grid);
    vec2 lines=exp(-abs(fract(grid)-.5)/width)*.071/width;
    return ether(p)+mix(tint,tint.brg,.44+.39*w)*max(lines.x,lines.y)*(.34+glow(w,.8));
}

vec3 tunnel(vec2 p) {
    float r=length(p);
    float a=polar(p);
    float depth=1./(.16+r);
    vec2 tube=turn(param(3)*(depth+.61*t))*p;
    float angle=polar(tube);
    float u=angle*round(param(4))/TAU;
    float pulse=react(abs(angle)/PI);
    float v=depth*2.4+t*param(1)+(.79+.16*pulse)*sin(a*3.+t);
    float rib=glow(fract(u)-.5,.071+.047*pulse)+glow(fract(v)-.5,.073);
    float sparks=stars(tube,param(0),.133);
    vec3 c=mix(tint,tint.brg,.47+.4*sin(v*1.5))*(.15+rib+sparks)*glow(r-.52,.65);
    return c*smoothstep(param(2),param(2)+.13,r)+ether(p)*(1.+.87*bass);
}

// Rough land masses use angular coordinates. No network imagery or live data.
float landmass(vec2 uv,vec2 center,vec2 size,float angle) {
    vec2 q=uv-center;
    q.x=mod(q.x+PI,TAU)-PI;
    return length((turn(angle)*q)/size);
}

vec3 earth(vec2 p,bool data) {
    float size=.688+.047*bass;
    vec2 q=p/size;
    float r=length(q);
    vec3 c=ether(p);
    vec3 n=vec3(q,sqrt(max(0.,1.-r*r)));
    if(r<1.) {
        vec2 uv=vec2(atan(n.x,n.z)+t*param(0),asin(q.y));
        uv.x=mod(uv.x+PI,TAU)-PI;
        float continent=landmass(uv,vec2(.28,.09),vec2(.42,.69),-.24);
        continent=min(continent,landmass(uv,vec2(1.38,.81),vec2(1.6,.46),.02));
        continent=min(continent,landmass(uv,vec2(1.62,.41),vec2(.43,.38),-.3));
        continent=min(continent,landmass(uv,vec2(2.34,-.44),vec2(.34,.26),-.42));
        continent=min(continent,landmass(uv,vec2(-1.82,.81),vec2(.64,.57),-.51));
        continent=min(continent,landmass(uv,vec2(-1.14,-.33),vec2(.32,.68),.3));
        float noise=haze(uv*8.);
        float coast=continent-.81-.44*noise;
        float land=1.-smoothstep(-.04,.041,coast);
        float lit=clamp(dot(n,vec3(-.74,.39,.54)),0.,1.);
        float signal=react(.5+uv.y/PI);
        if(data) {
            vec2 graph=fract(uv*round(param(1))/PI);
            float grid=glow(graph.x-.5,.037)+glow(graph.y-.5,.037);
            c=tint*(.041+grid*.25+land*param(4)*noise+glow(coast,.05)*.57);
            c+=tint*stars(uv,55.,.13+.055*signal)*land*(1.3+signal);
        } else {
            float clouds=smoothstep(.65-.35*param(1),.84,haze(uv*vec2(5.,12.)+.24*t));
            vec3 base=mix(.58*tint,vec3(.24,.61,.31)*(.37+noise),land);
            float ice=smoothstep(1.27-param(5),1.61-param(5),abs(q.y)+.33*noise);
            base=mix(base,vec3(.76,.91,1.),ice);
            c=mix(base,vec3(.87,.92,1.),clouds)*(.13+lit);
            c+=vec3(1.,.67,.35)*stars(uv,96.,.118+.054*signal)*param(2)*land*(1.-lit)*(1.+signal);
        }
    }
    if(data) {
        float a=polar(p)/TAU;
        float i=(a+.5)*round(param(2));
        float seed=randomCell(vec2(floor(i),1.));
        float packetPower=react((floor(i)+.5)/round(param(2)));
        float d=r-.88-sin(fract(i)*PI)*param(3)*(.79+.23*mid+.37*packetPower)*seed;
        float packet=glow(fract(i-t*.52)-.5,.11);
        c+=tint.bgr*glow(d,.019)*(.53+1.42*packet);
    } else {
        float f=spec(abs(polar(p))/PI);
        c+=tint*glow(r-1.07,.018+.19*f*param(4))*param(4)*f;
    }
    return c+tint*glow(r-1.,.045)*(data?.67:param(3));
}

vec3 scene(vec2 p,vec2 uv,int id) {
    if(id==0 || id==7) return binary(p,id==7);
    if(id==1) return warp(p);
    if(id==2) return galaxy(p);
    if(id==3 || id==8) return nova(p,id==8);
    if(id==4) return cradle(p);
    if(id==5) return debris(p);
    if(id==6) return rings(p);
    if(id==9 || id==10) return hole(p,id==10);
    if(id==11 || id==12) return orbitSystem(p,id==11);
    if(id==13) return wrinkle(p);
    if(id==14) return tunnel(p);
    return earth(p,id==15);
}
