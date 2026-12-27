// Repeating ocean details are evaluated only in the cell under this pixel.
float seed(vec2 s) {
    vec3 a=fract(s.xyx*vec3(.1031,.103,.0973));
    a+=dot(a,a.yzx+33.33);
    return fract((a.x+a.y)*a.z);
}

float fringe(float x, float w) { return exp(-abs(x)/w); }
float fill(float d) { return 1.-smoothstep(-.002,.002,d); }

vec3 sea(vec2 p) {
    float z=clamp(.55+.43*p.y,0.,1.);
    float angle=(p.x-.61)/(2.3-p.y)+.055*cos(.33*t);
    float rays=sin(angle*36.+cos(t*.28))+sin(81.*angle+t*.35)+sin(112.*angle-t*.26);
    vec3 water=vec3(.008,.022,.08)+.14*tint;
    vec3 c=.13*water+water*(.25+.42*param(5)*(1.8+.43*rays))*z*z;
    for(int i=0;i<2;++i) {
        vec2 q=p*(23.+17.*float(i))-vec2(.12*sin(t),t*.39);
        vec2 cell=floor(q);
        float rnd=seed(cell);
        q=fract(q)-.2-.6*vec2(rnd,seed(cell.yx));
        c+=(.35+high)*water*exp(-13.*length(q))*smoothstep(.62,.93,rnd);
    }
    return c;
}

// A translucent bell, with contractions travelling through its trailing arms.
vec3 jelly(vec2 p, vec3 hue, float width, float arms, float tail, float pulse, float phase) {
    float a=sin(phase*1.74);
    p.x/=(.99+.085*pulse*(a-1.9*bass))*width;
    p.y/=(1.-.075*pulse*a);
    float rim=.059*cos(p.x*5.);
    float dy=p.y+rim;
    vec2 q=vec2(p.x,max(0.,dy)*1.16);
    float radius=length(q);
    float theta=atan(q.x,q.y+.0001);
    float fold=cos(14.*theta+.34*sin(phase)+radius*2.);
    // Follow each bell's anatomy so light stays attached as it contracts.
    float bloom=react(.5+.88*p.x);
    float shell=radius-.56-(.011+.012*bloom)*fold;
    float neck=length(vec2(p.x,dy*5.8))-.56;
    float crown=max(shell,-dy);
    float veins=pow(.5+.5*fold,7.);
    float domes=fill(crown)*(.19+(.23+.38*bloom)*veins+.18*sin(9.*radius));
    domes+=fringe(crown,.012)*.69+fringe(shell,.1)*smoothstep(-.02,.12,dy)*.47;
    domes+=(.45+.86*mid)*fringe(neck,.026)+.22*fill(neck);
    vec3 c=hue*domes*(1.+.85*bass)+vec3(.9,.8,1.)*fringe(shell,.006)*smoothstep(.03,.09,dy);

    float y=-dy/tail;
    if(y>.0 && y<1.65) {
        float sway=sin(5.3*y-phase);
        float u=(p.x+.13*y*sway+.035*sin(13.*y-phase))/(.54-.19*sin(y*2.5));
        float v=(.5+.5*u)*arms;
        float lobe=floor(v);
        float strand=react((lobe+.5)/arms);
        float limit=.88+.58*cos(lobe*.92+phase*.1)+.14*strand;
        float strength=(1.-smoothstep(limit*.62,limit,y))*step(abs(u),1.);
        float cord=abs(fract(v)-.5);
        float strands=(fringe(cord,.113)+.75*fringe(cord,.028))*strength;
        float glitter=pow(.5+.5*cos(32.*y-3.*phase+lobe),8.);
        c+=mix(hue,hue.brg,.66*y)*strands*(.59+.61*mid+.72*strand+glitter*(.6+.88*high+.94*strand));
        c+=hue*fringe(u,.32)*(.45+.34*cos(y*91.+u*3.))*(1.-.64*y);
    }
    return c;
}

vec3 moon(vec2 p) {
    float a=atan(p.y,p.x+.00001)+.16*t;
    float r=length(p)*(1.+param(3)*(.23*cos(t*2.)-.24*bass));
    float petals=cos(round(param(0))*a);
    float lobe=react(.5+.5*cos(a));
    float bell=.49+(.045+.025*lobe)*petals+.028*sin(3.*a+1.4*t);
    float tangle=a+param(2)*(.28*cos(r*5.2-t)+.075*cos(12.*r+3.*a-.7*t));
    float strands=round(param(1))*tangle;
    float curls=pow(.5+.5*cos(strands),9.)+.32*pow(.5+.5*cos(3.*strands),4.);
    float veil=fringe(r-bell,.018)+fringe(r-.66*bell,.008);
    float ring=abs(length(vec2(abs(p.x),abs(p.y))-vec2(.107))-.097);
    float lace=(.43+.33*petals+.24*cos(r*31.-2.*t))*fill(r-bell);
    float alpha=(.5+.4*mid+.66*lobe)*smoothstep(.08,.44,r)*(1.-smoothstep(.51,1.04,r+.13*sin(3.*a)));
    return sea(p)+tint*((1.-param(4))*lace+veil*.84+fringe(ring,.022))
           +mix(tint,tint.bgr,.6*r)*curls*alpha;
}

vec3 school(vec2 p, bool fish) {
    vec2 sun=p-vec2(.78,.35);
    vec3 col=fish?sea(p):mix(.12*tint.bgr,tint,.84*exp(-1.43*abs(p.y+.14)));
    if(!fish) {
        col+=vec3(1.,.78,.38)*(.52*exp(-2.*length(sun))+.91*fill(length(sun)-param(4)));
        for(int i=0;i<4;++i) {
            float k=float(i);
            float horizon=p.y+.38+.14*k+.085*sin(p.x*(2.+k)+k)+.028*sin(p.x*11.+k);
            col*=1.-(.52-.34*param(5))*fill(horizon);
        }
    }
    for(int i=0;i<3;++i) {
        float layer=float(i), d=param(0)*(.29+.21*layer);
        float scroll=t*param(3)*(.27+.08*layer);
        vec2 xy=vec2(p.x-scroll,p.y-.12*sin(2.8*p.x-t*.84+layer*.43));
        float width=fish?.35+.27*param(2):param(2)*(.52+high*.56);
        float distanceToFlock=abs(xy.y+.17*sin(xy.x*2.+.63*layer));
        if(fish) {
            vec2 body=p-vec2(.24*sin(t*.5),.11*cos(t));
            float size=length(body*vec2(.46,1.));
            float form=min(size-.52,max(abs(body.x+1.05)-.21,abs(body.y)-.27-.93*(body.x+1.05)));
            float hold=smoothstep(-.7,.52,sin(.61*t))*param(4);
            distanceToFlock=mix(distanceToFlock,form+width,hold);
            if(param(6)>0.) {
                float shape=lettering(.5+p*vec2(.37,-1.48));
                distanceToFlock=mix(distanceToFlock,width*(1.39-1.51*shape),param(6));
            }
        }
        vec2 tile=xy*d;
        vec2 cell=floor(tile);
        float h=seed(cell+layer);
        if(distanceToFlock>width*(h+.12)+.075*bass) continue;
        vec2 q=(fract(tile)-.5-(vec2(h,seed(cell.yx))-.5)*.26)/param(1);
        // Stable per-animal assignment prevents the pitch changing as the flock scrolls.
        float energy=react(seed(cell+vec2(17.,layer)));
        float flap=sin(t*(6.+3.*h)*param(3)+25.*h+1.5*energy);
        q.y+=.047*energy;
        if(fish) {
            q.y+=(.051+.034*energy)*sin(q.x*7.+t*5.+h*13.);
            float head=length(vec2(q.x-.05,2.6*q.y))-.21;
            float tail=max(q.x+.06,max(-q.x-.31,abs(q.y)+q.x*.48+.028));
            float lit=1.-smoothstep(-.03,.04,min(head,tail));
            col=mix(col,mix(tint*.26,vec3(1.),.5+.5*flap)*(.42+.6*mid+.75*energy+.23*layer),lit);
        } else {
            float span=abs(q.x);
            float wing=q.y-flap*span*(1.+.22*energy)+.062*sin(span*12.);
            float feather=1.-smoothstep(.007,.059,abs(wing)+.09*span);
            col=mix(col,.02*tint,(1.-.12*layer)*feather*step(span,.29));
        }
    }
    return col;
}

float bone(vec2 p, vec2 a, vec2 b) {
    vec2 axis=b-a;
    float h=clamp(dot(p-a,axis)/dot(axis,axis),0.,1.);
    return length(p-a-axis*h)-param(3)*(.014+.017*pow(abs(2.*h-1.),5.));
}

vec3 fossil(vec2 p) {
    vec3 background=vec3(.007,.013,.023)+tint*param(5)*.26*exp(-dot(p,p)*1.5);
    float stride=t*3.;
    p.y+=.034*param(1)*cos(stride*2.)+.03-.065*bass;
    float spine=.22+.24*sin(2.5*p.x+.32)+.03*sin(4.*p.x+stride)*param(1);
    float line=abs(p.y-spine)-.023*param(3);
    float outline=max(abs(p.x+.16)-1.12,line+.011*cos(p.x*87.));
    float ribs=round(param(2));
    float notch=(p.x-.23*p.y*p.y+.32)*ribs;
    float cage=max(abs(fract(notch)-.5)/ribs-.009*param(3),
                   max(length((p-vec2(.14,.18))*vec2(.79,1.))-.345,p.y-spine));
    outline=min(outline,cage);
    for(int i=0;i<2;++i) {
        float direction=i==0?1.:-1.;
        float gait=direction*param(1);
        vec2 hip=vec2(-.26,.09);
        vec2 knee=vec2(-.09+.16*gait*sin(stride),-.21);
        vec2 ankle=vec2(-.36+.34*gait*sin(stride+.38),-.64+.24*max(0.,gait*cos(stride)));
        outline=min(outline,min(bone(p,hip,knee)-.028,bone(p,knee,ankle)-.008));
        outline=min(outline,bone(p,ankle,ankle+vec2(.27,-.07)));
        vec2 elbow=vec2(.63+.07*direction,.025);
        outline=min(outline,min(bone(p,vec2(.58,.28),elbow),bone(p,elbow,elbow+vec2(.14,.11))));
    }
    vec2 q=p-vec2(.79,.48);
    float jaw=.25*param(0)*(.58+.45*sin(t*2.)+.67*level);
    float top=max(length((q-vec2(.16,.01))*vec2(.5,1.))-.165,-q.y-.028);
    top=max(top,.064-length(q-vec2(.05,.061)));
    top=max(top,.036-length(q-vec2(.35,.055)));
    float teeth=max(max(abs(q.x-.25)-.17,abs(q.y+.042)-.037),
                    abs(fract(q.x*17.)-.5)*.19-q.y-.073);
    outline=min(outline,min(top,teeth));
    outline=min(outline,bone(q,vec2(-.037,-.03),vec2(.413,-.082-jaw)));
    float marrow=react(.5+.4*p.x);
    float rim=param(4)*fringe(outline,.052+.033*marrow);
    return background+tint*(rim*(.56+.34*marrow)+fill(outline)*(.72+.15*sin(42.*p.y)+.2*marrow))
           +fringe(outline,.005)*.63;
}

vec3 surface(vec2 p,vec3 c) {
    if(param(6)>0.) {
        vec2 grid=p*vec2(7.,-28.);
        float glyph=lettering(fract(grid));
        c*=mix(1.,.27+glyph*2.9,param(6));
    }
    if(param(7)>0.) {
        float brightness=max(max(c.x,c.y),c.z);
        c=mix(c,palette(floor(brightness*8.)*.08)*brightness,param(7));
    }
    return c;
}

vec3 scene(vec2 p, vec2 uv, int id) {
    if(id==1) return moon(p);
    if(id==2 || id==4) return school(p,id==4);
    if(id==6) return fossil(p);
    vec3 c=sea(p);
    if(id==3) {
        for(int i=0;i<3;++i) {
            float k=float(i), z=.32+.31*k;
            vec2 tile=p*vec2(.43,.32)*param(0)*z;
            tile-=vec2(.14*cos(k+t*.4),.11*t*param(2)*z);
            tile.y+=.8*seed(vec2(floor(tile.x+.5),k))+.71*k;
            vec2 cell=floor(tile+.5);
            float h=seed(cell+k);
            vec2 q=(tile-cell-vec2(.12*sin(h*31.+t*.4),.11))*vec2(1.93,2.95);
            float variety=h*param(1);
            c+=jelly(q,mix(tint,tint.brg,h),.6+.83*variety,round(param(3)),
                     .48+.39*h,1.,t+43.*h)*param(4)*(1.-z*.76);
        }
        return surface(p,c);
    }
    if(id==5) {
        // Side-lit colony with strands spreading out into the current.
        for(int i=0;i<6;++i) {
            float k=float(i);
            float phase=t*(.65+.05*k)+k*17.;
            vec2 center=vec2(-1.6+.65*k,.24+.48*sin(phase*.51));
            vec2 q=(p-center)*(.88+.32*mod(k*3.,5.));
            q=vec2(.83*q.x-.55*q.y,.55*q.x+.83*q.y);
            q.x+=.13*sin(q.y*3.-phase)*max(0.,-q.y);
            c+=jelly(q,mix(tint,tint.gbr,k*.136),param(0),round(param(1)),
                     .91*param(2),param(3),phase)*param(4)*(.77-.06*k);
        }
        return c;
    }
    for(int i=0;i<3;++i) {
        float k=float(i), phase=t*(.8+.13*k)+5.*k;
        vec2 q=p-vec2(.13*sin(phase*.62),.33+.087*sin(phase));
        if(i>0) q=(q+vec2(i==1?-1.16:.98,.44*sin(phase*.4)))*2.6;
        c+=jelly(q,mix(tint,tint.bgr,.26*k),param(0),round(param(1)),.76*param(2),
                 param(3),phase)*param(4)*(i==0?1.:.34);
    }
    return surface(p,c);
}
