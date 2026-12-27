// Analytic meshes. Fade subpixel grids before they alias into moire.
mat2 turn(float a) { return mat2(cos(a), sin(a), -sin(a), cos(a)); }
float hashPt(vec2 x) {
    vec3 h = fract(x.xyx * vec3(.1831, .1532, .1419));
    h += dot(h, h.yzx + 12.76);
    return fract((h.x + h.z) * h.y);
}
float edge(float x, float w) {
    float stepPx = max(fwidth(x), .0003);
    float d = abs(fract(x + .5) - .5) / stepPx;
    return (1. - smoothstep(.16, .75, stepPx)) *
           (1. - smoothstep(.0, w, d) + .23 * exp(-d / max(w * 2., .2)));
}
float gleam(float x, float w) {
    float d = abs(x) / max(w, 1.5 / resolution.y);
    return 1. / (1. + d*d) + .21*exp(-.24*d);
}
float wires(vec2 q, float w) { return edge(q.x,w) + edge(q.y,w); }
vec2 knot(vec2 k,float motion) {
    return .5 + .31*sin(vec2(hashPt(k),hashPt(k+9.))*TAU + t*motion);
}
float span(vec2 p, vec2 a, vec2 b) {
    vec2 v=b-a;
    return length(p-a-v*clamp(dot(p-a,v)/max(.0001,dot(v,v)),0.,1.));
}

vec3 scene(vec2 p, vec2 uv, int id) {
    float a=param(0), b=param(1), c=param(2), d=param(3), e=param(4), f=param(5);
    float r=max(.001,length(p)), theta=atan(p.y,p.x+.00001);
    // Map the full spectrum around both halves of closed meshes without
    // jumping between treble and bass where the angular coordinate wraps.
    float band=react(abs(theta)/PI);
    vec3 col=tint*(.012+.04*exp(-2.*r*r));
    vec3 pearl=mix(tint,vec3(1.),.64);
    if (id==0) { // Acoustic Topology: three-dimensional shelf of decaying spectral ridges
        vec2 q=turn(-.16*sin(t*.15))*p;
        q.y-=.19*q.x;
        for(int j=0;j<36;++j) {
            float k=float(j);
            if(k>=a) break;
            float z=k/a;
            float x=q.x/(1.35-.52*z)+.5*z;
            float amp=react(.5+.5*sin(x*1.7+.15*z));
            float crest=exp(-2.5*x*x)*(.26+.24*cos(5.*x+t+z*6.)+amp*b);
            float h=(z-.5)*c+crest*(1.-.5*z)+.05*sin(8.*x-2.*t+10.*z);
            float v=q.y-h+.18;
            vec3 ink=palette(.43*z+.16*x+.17*amp);
            col=mix(col,ink*.045,.66*smoothstep(-.02,.02,v)*(1.-smoothstep(.025,.14,v)));
            col+=(ink+.28*pearl)*gleam(v,d*.0025)*(.74+.75*amp)*(1.-smoothstep(.81,1.17,abs(x)));
        }
    } else if (id==1) { // Waveform Wire: the same sample trace winds around every ring
        float radius=r/(.66+.003*b), phase=theta+t*.32;
        float trace=wave(.5+.47*sin(2.*phase+radius*1.7));
        float h=radius+.045*c*trace+.07*sin(phase*3.+t+radius*4.)*(1.+.55*mid+.85*band);
        float z=log(1.+h*.7)*a-t*1.4;
        vec3 ink=palette(h*.42+.06*sin(4.*theta));
        col+=ink*edge(z,d)*smoothstep(.08,.4,radius)*exp(-.36*radius)*(1.+.54*band);
        col+=pearl*gleam(h-.65-.08*bass,.005*d)*.75;
    } else if (id==2) { // Loop Wire: off-axis loops with an elliptical throat
        vec2 q=turn(.32*t)*p;
        q.x+=.36*sin(3.*q.y+t*.41)*r;
        q.y*=1.46;
        float h=length(q)+.056*c*wave(.5+.46*cos(theta))+.05*sin(theta*5.+2.*t);
        float z=h-.20-b*.002-bass*.06-.042*band;
        float rings=sqrt(abs(z)+.006)*a*.64-t*1.5;
        col+=palette(.23*sin(rings*.12)+.07*t)*edge(rings,d)*exp(-1.65*abs(z));
        col+=tint*(.25+.3*level)*exp(-7.*abs(z))+(.27+.55*band)*pearl*gleam(z,.008);
    } else if (id==3) { // Constellation Lattice: every edge joins the same animated nodes
        vec2 q=turn(.06*t)*p*a+vec2(.14*t,0.);
        vec2 k=floor(q), v=fract(q), n=knot(k,b);
        float sparkle=react(hashPt(k));
        for(int j=0;j<8;++j) {
            vec2 stepK=round(vec2(cos(float(j)*PI*.25),sin(float(j)*PI*.25)));
            vec2 end=stepK+knot(k+stepK,b);
            float dist=span(v,n,end);
            float gate=1.-smoothstep(.53+c,1.2+c,length(n-end));
            col+=palette(.15*stepK.x+sparkle*.27)*gleam(dist,e*.8)*gate*(.26+.7*sparkle);
        }
        float rad=length(v-n);
        col+=pearl*gleam(rad,d*(.018+.035*sparkle))+
             tint*gleam(rad-.11-.05*beat-.06*sparkle,.008)*step(.75,hashPt(k));
    } else if (id==4) { // Spider Wire: suspended silk sags between radial threads
        float ray=(theta+.15*sin(t*.32+r)) * round(a)/TAU;
        float sag=1.-pow(fract(ray)*2.-1.,2.);
        float shell=r*(1.+.13*c*sag)+.025*(bass+band)*cos(19.*r-3.*t);
        float glints=pow(max(0.,cos(3.*theta-1.3*t+5.*r)),14.);
        col+=mix(tint,pearl,glints)*(edge(ray,d)*.88+edge(shell*b-.4*t,d)*.68);
        col+=pearl*glints*edge(shell*b-.4*t,d*2.)*(.5+.6*high+.8*band);
    } else if (id==5) { // Wire Ripple 2: tilted, corrugated annulus
        vec2 q=turn(.17*sin(t*.4))*p/a;
        q.y*=1.52;
        float h=length(q);
        float u=atan(q.y,q.x+.00001);
        float folded=h+b*(.12*sin(7.*u+t+3.*h)+.06*cos(13.*u-2.*t)+.21*react(abs(u)/PI));
        float z=folded-.74;
        float sheen=pow(abs(cos(2.*u+z*7.-t*.5)),8.);
        col+=(palette(.32*folded+.14*sheen)+pearl*sheen)*edge(26.*z/max(.22,c)-t,d*1.65)
             *exp(-6.*z*z)*(1.+.7*beat);
        col+=tint*.16*exp(-9.*z*z);
    } else if (id==6) { // Wire Tunnel: radial ties and a double helix down the bore
        vec2 q=p-.19*vec2(sin(.42*t),cos(.64*t));
        float rr=max(length(q),.002);
        float z=-log(rr);
        float angle=atan(q.y,q.x+.00001)+z*c+.14*t;
        float pulse=cos(9.*z-2.7*t);
        float strand=react(.5+.5*cos(angle));
        z+=d*(.09*sin(5.*angle+z*3.+t)+.12*strand+.07*beat*pulse);
        vec2 lattice=vec2(z*a*.19+t*1.7,angle*round(b)/TAU);
        vec3 ink=palette(.12*z+.12*sin(angle));
        col+=(ink*wires(lattice,1.25)*(.83+.44*strand)+
              (ink+pearl*.6)*gleam(sin(angle+z*1.7+t),.025+.03*level))*
              smoothstep(.015,.24,rr)*(.66+.23*pulse+.5*bass);
    } else if (id==7) { // Wire Ripple: rings radiating from an impulse in perspective
        vec2 q=p*vec2(.88,1.88);
        float h=length(q);
        float front=h+.052*c*cos(h*9.-t*2.8)*sin(4.*theta+t)*(.35+bass+band);
        float z=front*a/(2.2*b)-1.6*t;
        float points=edge(theta*14./PI,2.)*(1.+band);
        col+=palette(.175*front+.06*t)*(edge(z,d)*(.68+e*.01*points)+.18*gleam(front-.7,.06))
             *exp(-.3*h*h);
    } else if (id==8) { // Landscape: silk contours and a luminous sun
        vec2 q=p-vec2(.36,.36);
        float sun=length(q);
        col+=palette(.33)*(.85*(1.-smoothstep(.23,.235,sun))+.21*exp(-4.*sun));
        for(int j=0;j<26;++j) {
            float z=float(j)/25.;
            float x=p.x+z*.55+t*b*.16;
            float dy=(.13*sin(x*3.2+z*4.+t*.37)+.04*sin(8.*x-t+16.*z))*a;
            float y=.14-1.28*z+dy+react(.5+.5*sin(x+z))*c*.15+
                    d*.036*sin(21.*x+6.*z+t*1.7);
            float h=p.y-y;
            vec3 ink=palette(.24*z+.08*sin(x*4.+z*6.));
            col=mix(col,ink*(.017+.086*pow(.5+.5*cos(x*4.+z*5.),3.)),1.-smoothstep(-.008,.003,h));
            col+=ink*gleam(h,.0035+.001*level)*(.74+.37*beat);
        }
    } else if (id==9) { // Procedural Landscape: fly between two ridges
        float horizon=.18+.06*sin(.51*t);
        float trough=p.x+.23*sin(.5*t+p.y);
        float ridge=react((abs(trough)-.32)*.75);
        float dy=horizon-p.y+(.26+.23*bass)*smoothstep(.32,1.24,abs(trough))*
                 (.72+.27*cos(6.*trough+t*.7)+.39*ridge);
        float z=1./max(dy,.001);
        vec2 q=vec2(trough*z*3.,z*a*.41-t*1.55);
        float flight=wires(q,c*2.)+.48*edge(q.x+q.y,c*1.2);
        col+=palette(.16+.13*sin(trough*2.))*(.25+.18*ridge)*exp(-6.*abs(dy));
        col+=tint*exp(-b*z*2.)*smoothstep(.01,.2,dy)*(flight*d*.53+.11);
        col+=pearl*gleam(abs(trough)*z-.38,.009)*smoothstep(.1,.6,dy)*.79;
    } else if (id==10) { // Terrain Mesh: tessellated peaks
        float x=p.x*115./b;
        float z=.2-p.y+.06*sin(4.*x+.39*t);
        z+=.008*d*(cos(x*5.+p.y*3.+t)+.29*sin(14.*x+t*1.7)+1.3*react(.5+.5*sin(x*2.)));
        float depth=1./max(z,.01);
        vec2 q=vec2(x*depth,depth*c*.006-t*.22)*a*.058;
        float v=wires(q,1.12)+.47*edge(q.x-q.y,1.12);
        col+=palette(.13+.12*sin(3.*x+z))*exp(-8.*abs(z))*.55;
        col+=palette(.15*z+.07*x)*(v+.09)*smoothstep(.02,.33,z)*(.78+.26*high);
    } else if (id==11) { // Fracture: tensioned ribbons split at the transients
        float x=p.x, twist=x*2.7+t*.77;
        float h=.28*sin(x*2.+t*.46)+wave(.5+.29*x)*.078*d;
        float width=.041*c*(.1+abs(cos(twist)))*(.9+.32*bass+.55*react(uv.x));
        float z=(p.y-h)/max(.02,width);
        float count=.5*(z+1.)*a+.47*sin(z*3.+x*2.+t);
        vec3 fiber=palette(.17*z+.17*sin(twist));
        col+=fiber*(edge(count,14.*b)+.21)*(1.-smoothstep(.91,1.04,abs(z)));
        col+=pearl*gleam(abs(p.y-h)-width,b*.043)*(.54+.46*abs(sin(twist)));
    } else if (id==12) { // Ether Weave: crossed belts on a globe
        float rr=r/(.78+.09*bass);
        float nz=sqrt(max(.001,1.-rr*rr));
        vec2 q=turn(t*d)*p;
        vec2 belt=vec2(atan(q.x,nz),atan(q.y,nz))*a;
        float latitude=react(.5+.5*q.y);
        belt+=c*.28*sin(belt.yx*.7+t+mid*1.45+latitude);
        float mesh=wires(belt,1.28);
        float rim=gleam(rr-1.,.006);
        col+=(palette(nz*.27+.07*t)*mesh*b+pearl*edge(belt.x,2.)*edge(belt.y,2.)*(.86+latitude))
             *(1.-smoothstep(.98,1.0,rr));
        col+=tint*(rim+.08*exp(-10.*abs(rr-1.)));
    } else if (id==13) { // Sound Brush: brush strokes following an oscilloscope arc
        float phase=theta-.22*t;
        float mark=.56+.15*cos(phase*3.+t)+c*.1*wave(.5+.41*sin(phase));
        float bristle=(r-mark)/(.06+.34*b+.04*bass+.10*band);
        float trail=bristle+.26*sin(6.*phase+bristle*2.+t*1.3);
        float fade=exp(-.8*bristle*bristle);
        col+=(palette(.22*sin(phase)+.11*trail)*edge(a*.33*trail,.35*d)
            + pearl*.6*gleam(trail,.068))*fade;
        col+=tint*(.23+.22*band)*fade*(.58+.42*cos(phase*7.-t));
    } else { // Tricentric: rotating rounded triangles
        float z=-log(r);
        float phase=theta+t*.36+c*z*.32;
        float corner=mod(phase+PI/3.,TAU/3.)-PI/3.;
        float tri=r*cos(corner);
        float front=log(max(.001,tri))+.12*sin(3.*phase+t)*bass+.12*band;
        float n=(front+1.16)*a*.14+t*b*.003;
        col+=palette(.14*z+.08*t)*(edge(n,d*.5)+.18*exp(-5.*abs(fract(n+.5)-.5)))
             *smoothstep(.035,.26,r);
        col+=pearl*(.65+.53*band)*gleam(corner,.022)*smoothstep(.18,.6,r);
    }
    return col;
}
