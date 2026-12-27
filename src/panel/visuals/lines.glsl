// Distances in the view plane give smooth cores with softer coloured halos.
mat2 spin(float v) { return mat2(cos(v),sin(v),-sin(v),cos(v)); }
float stroke(float v,float w) {
    float h=abs(v)/max(1.4/resolution.y,w);
    return .87/(1.+h*h)+.18*exp(-h*.18);
}
float repeatLine(float x,float width,float px) {
    return stroke(fract(x+.5)-.5,px*width)*(1.-smoothstep(.11,.68,px));
}
float repeatLine(float x,float width) {
    return repeatLine(x,width,max(fwidth(x),.0001));
}
float noise2(vec2 v) {
    vec3 h=fract(v.xyx*vec3(.1351,.1721,.1129));
    h+=dot(h.yzx,h+37.25);
    return fract((h.x+h.y)*h.z);
}
float trace(vec2 p,vec2 a,vec2 b) {
    vec2 v=b-a;
    return length(p-a-v*clamp(dot(p-a,v)/max(.0001,dot(v,v)),0.,1.));
}

vec3 scene(vec2 p,vec2 uv,int id) {
    float a=param(0),b=param(1),c=param(2),d=param(3);
    float r=max(.001,length(p)), th=atan(p.y,p.x+.00001);
    float x=p.x, y=p.y;
    vec3 col=tint*(.009+.025*exp(-r*r)), white=mix(tint,vec3(1.),.6);
    if(id==0) { // Chevron Flow: strobing louvers and a reflection in wet tiles
        float h=y+.48;
        float z=abs(h)+min(0.,h)*.11*sin(63.*h+t);
        float lane=abs(x)*a;
        float peak=react(fract((floor(lane)+.5)/a));
        float mark=z*b+abs(x)*c-t*1.2-.32*peak*c;
        float lum=.16+(.8+.42*peak)*pow(.5+.5*cos(mark*1.68),5.);
        float mask=1.-smoothstep(.26,.49,abs(fract(lane)-.5));
        col+=(palette(.12*abs(x)+.11*z)*repeatLine(mark,d)*lum*(.3+.7*mask)
              +tint*.23*exp(-6.*z)+white*stroke(z,.006)*.53)*(h<0.?.42:1.);
    } else if(id==1) { // Vortex Tunnel: braided colour channels down an offset funnel
        vec2 q=p-.24*vec2(sin(.71*t),cos(.43*t));
        float rho=max(.001,length(q)), z=-log(rho);
        float v=(atan(q.y,q.x+.00001)+z*b+.32*t+.12*sin(z*5.-t+mid*2.))*round(a)/TAU;
        // Each strand keeps its frequency as it winds down the funnel.
        float charge=react(fract(round(v)/round(a)));
        float split=c*(.025+beat*.09+.12*charge);
        // Adjacent pixels can be one full turn apart across atan's branch cut.
        vec2 slope=vec2(dFdx(v),dFdy(v));
        slope-=round(slope/round(a))*round(a);
        float px=abs(slope.x)+abs(slope.y);
        vec3 strands=vec3(repeatLine(v-split,d,px),repeatLine(v,d,px),repeatLine(v+split,d,px));
        float ripples=pow(.5+.5*cos(13.*z+2.*t),4.);
        col+=strands*(.26+palette(z*.22+t*.05))*(.48+ripples+level*.18+.37*charge)*smoothstep(.02,.23,rho);
    } else if(id==2) { // Flow Lines: a hovering ribbon fan, reflected in a rippling floor
        float h=y+.55;
        vec3 light=vec3(0.);
        float lift=react(uv.x);
        for(int j=0;j<12;++j) {
            if(float(j)>=round(a)) break;
            float u=(float(j)+.5)/round(a)-.5;
            float v=x*2.+t*.5+c*.061*u;
            float amp=sin(v)*cos(.89*v-t*.53)+.62*wave(.5+.28*x+.11*u);
            float curve=.59+u*d*.009+.068*b*amp+(.06+.09*lift)*sin(v*3.+2.*t+u);
            float dist=abs(h)-curve+(h<0.?.017*sin(h*96.+t+x*7.):0.);
            light+=palette(.41*u+x*.08)*stroke(dist,.0036+.0045*level)*.65;
        }
        col+=light*(h<0.?.33:1.)+tint*exp(-abs(h)*11.)*.18;
    } else if(id==3) { // Ridge Lines: nested relief receding toward a vanishing point
        float ridge=exp(-1.32*x*x)*(.53+.19*cos(x*4.-t*.38)+.068*sin(8.*x+t)+.25*react(.5+.5*x));
        float z=y-ridge*b+.12;
        z+=.048*sin(11.*z+t*1.6+x*3.)*c;
        float line=z*a*.42-.7*t;
        float weight=smoothstep(-1.1,-.42,z)*(1.-smoothstep(.14,.34,z));
        col+=palette(.21*z+.16)*repeatLine(line,d)*weight*(.66+.41*high);
        col+=tint*.12*exp(-7.*abs(z-.18));
    } else if(id==4) { // Beam Wall: lines descend and turn across the floor
        float h=max(0.,-.08-y);
        float floorZ=sqrt(h*h+a*a)-a;
        float xx=x/(1.+1.93*floorZ);
        float u=(abs(xx)-c)*b;
        float displaced=u+wave(.48+.32*xx)*d*sin(y*2.+t);
        float power=react(fract(round(u)/b));
        float sweep=fract(.42*y+.3*abs(xx)-.37*t);
        col+=(palette(.12*abs(xx)+.19*power)*repeatLine(displaced,1.3)*
              (.23+.76*power+.65*exp(-sweep*7.)) + white*stroke(xx,.002)*.4)
              *smoothstep(-.45,.15,u);
        col+=tint*.16*exp(-11.*abs(y+.18));
    } else if(id==5) { // Lissajous: both branches of the exact harmonic relation
        vec2 q=spin(t*.09)*p/vec2(1.08,.77);
        vec2 u=acos(clamp(q,-1.,1.));
        float gap=length(max(abs(q)-1.,vec2(0.)));
        float phase=radians(c)+t*.8+wave(.5+.33*x)*.43;
        // Vary the pen width along the curve while keeping its harmonics.
        float ink=react(u.x/PI);
        for(int j=0;j<2;++j) {
            float v=round(b)*u.x+(j==0?1.:-1.)*round(a)*u.y+phase;
            float w=max(.003,d*.013*length(vec2(a,b)))*(1.+.86*ink);
            col+=palette(.17*u.x+.18*float(j))*stroke(2.*sin(v*.5),w)*exp(-gap*160.);
        }
    } else if(id==6) { // Line Dance: twisted star of chord tips
        float blade=(th+t*.34+d*r)*round(a)/TAU;
        float u=fract(blade)-.5, spoke=mod(floor(blade),round(a));
        float reach=.033*b+.32+(.11+c*.008)*react((spoke+.5)/round(a));
        float loc=r/reach;
        float strand=(u+.3*sin(loc*3.4+t+spoke*1.4))*r/a;
        col+=palette(.29*loc+.21*cos(spoke))*stroke(strand,.0015)*
             smoothstep(.09,.29,loc)*(1.-smoothstep(.96,1.02,loc));
        col+=white*stroke(loc-1.,.008)*exp(-13.*abs(u));
    } else if(id==7) { // Concentric Rings: syncopated gaps travel around the circles
        float k=(r-b*.46)/(.34*c);
        float ring=floor(k+.5);
        float phase=th*(1.+mod(ring,3.))+t*mix(-.6,.43,mod(ring,2.))+ring*.67;
        float pulse=react((ring+.5)/a);
        float meter=.58+.42*sin(phase+beat*.45+.81*pulse);
        float ends=smoothstep(-.6,1.,k)*(1.-smoothstep(a-2.,a,k));
        col+=palette(ring/a*.58)*stroke((k-ring)*c,d)*smoothstep(.12,.65,meter+pulse*.39)*ends;
    } else if(id==8) { // Resonate: an animated toroidal spring
        float omega=th+.4*t;
        vec2 q=spin(.44*sin(t*.28))*p;
        float z=length(q*vec2(1.,1.28))-.34-c-.15*sin(3.*omega+bass);
        float v=omega*round(a)/TAU;
        float h=length(vec2(z,sin(PI*v)*.085))-.065-.32*b-.049*react(abs(th)/PI);
        col+=palette(.13*sin(omega)+.14*z)*stroke(h,d*.12)*(.73+high*.41);
        col+=tint*.33*exp(-7.*abs(z));
    } else if(id==9) { // Nexus Lattice: a reflective diagonal mesh under tension
        vec2 q=vec2(x,abs(y+.32)-.32);
        float tension=react(uv.x);
        q.y+=a*sin(5.*x-t+2.*mid+1.2*tension)+d*.002*sin(38.*y+2.*t)*step(y,-.32);
        q.x+=.19*sin(3.*q.y+t*.61+.34*bass);
        vec2 g=spin(.73)*q*b;
        float u=repeatLine(g.x,1.05),v=repeatLine(g.y,1.05);
        col+=(palette(.26*q.y+.14*x)*.49*(u+v)+white*u*v*c*(1.+tension))*(y<-.32?.28:1.);
    } else if(id==10) { // Line Morph: a pulsating superellipse folds into a clover
        float power=3.8+2.5*sin(.41*t);
        float shape=pow(pow(abs(x),power)+pow(abs(y),power),1./power);
        float v=shape+.04*b*sin(5.*th+2.*t)+.14*react(abs(th)/PI)+.16*sin(3.*th+t);
        float u=(v-.65)*a;
        col+=palette(.24*v+.15*cos(th))*repeatLine(u,.96)*(.01*d)*exp(-8.*(v-.65)*(v-.65));
        col+=tint*c*.042*exp(-5.*abs(v-.65));
    } else if(id==11) { // Line Weave: string art chords between two rotating rings
        vec2 q=p*vec2(1.,1.+.23*c);
        float count=round(a), inner=.8+.06*beat;
        float strand=react(length(q)/.88);
        float width=.0021*(1.+.56*strand), ink=d*.0062*(1.+.32*strand);
        for(int j=0;j<64;++j) {
            if(float(j)>=count) break;
            float v=TAU*float(j)/count, w=v*round(b)-t*.46;
            vec2 start=vec2(cos(v),sin(v))*.88;
            vec2 end=vec2(cos(w),sin(w))*inner;
            col+=palette(float(j)/count*.65)*stroke(trace(q,start,end),width)*ink;
        }
    } else if(id==12) { // Linear Chaos: a high frequency field sliced by broad meanders
        vec2 q=p*a*560.;
        q+=.23*sin(q.yx*2.1+vec2(.43,-.35)*t);
        float z=sin(q.x*1.8-t*.41)+sin(2.5*q.y+.72*t)+.32*cos(4.*(q.x-q.y)+level);
        z+=c*(.21+.31*react(uv.y))*sin(13.*q.x+t)*cos(7.*q.y-t);
        col+=palette(.34*z+.13*mid)*repeatLine(z*b*.26,1.02)*(.47+d*.25);
        col+=white*stroke(z,.018)*d*.39;
    } else if(id==13) { // Linear Music: spectral ticks with a continuously curved axis
        float v=mix(x*.31,th/TAU,d)+.5;
        float tick=(floor(v*a)+.5)/a;
        float height=b*(.032+.32*react(tick));
        float axis=abs(mix(y,r-.52,d));
        float bar=1.-smoothstep(.16*c,.23*c,abs(fract(v*a)-.5));
        col+=palette(.52*tick)*(bar*(1.-smoothstep(height,height+.005,axis))+
             .52*bar*stroke(axis-height,.008)+.15*stroke(axis,.011));
    } else if(id==14) { // Node Nebula: clusters of orbiting nodes with luminous spokes
        vec2 q=spin(.07*t)*p*a, cell=floor(q), offset=fract(q)-.5;
        float seed=noise2(cell);
        vec2 hub=.16*vec2(cos(seed*47.+t),sin(seed*16.-t));
        float charge=react(seed);
        for(int j=0;j<10;++j) {
            if(float(j)>=round(b)) break;
            float ang=TAU*float(j)/b+t*c*(seed-.5);
            vec2 arm=(.39+.06*charge)*vec2(cos(ang),sin(ang));
            vec3 ink=palette(seed*.38+.08*sin(ang));
            col+=ink*(.38*stroke(trace(offset,arm,hub),.007)+stroke(length(offset-arm),d*.52));
        }
        col+=white*stroke(length(offset-hub),d*(.79+charge));
    } else { // Lumin Thread: a bright filament with gently separated echoes
        float lift=react(uv.x);
        float offset=wave(uv.x)*.17;
        for(int j=0;j<24;++j) {
            if(float(j)>=round(a)) break;
            float u=(float(j)+.5)/round(a)-.5;
            float phase=t*c+u*3.1;
            float z=y-(.34+.12*lift)*sin(1.81*x+phase)*cos(2.2*x-.4*t)-u*b-offset;
            float head=fract(x*.27-.29*t+.73*u);
            col+=palette(u*.31+.083*x)*stroke(z,d*.0015)*(.31+1.13*exp(-8.*head));
        }
    }
    return col;
}
