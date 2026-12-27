// Local particle coordinates keep the cost bounded at any density.
mat2 rot(float a) { return mat2(cos(a),sin(a),-sin(a),cos(a)); }
float rng(vec2 q) {
    vec3 n=fract(q.xyx*vec3(.1331,.1461,.1193));
    n+=dot(n,n.zxy+37.89);
    return fract((n.x+n.z)*n.y);
}
float light(float d,float w) {
    float s=abs(d)/max(w,.0001);
    return .96/(1.+s*s)+.22*exp(-.38*s);
}
float dust(vec2 q,float size,float scatter) {
    vec2 k=floor(q);
    vec2 h=vec2(rng(k),rng(k+16.));
    float r=length(fract(q)-.5-(h-.5)*.72*scatter);
    return light(r,size*(.44+h.x))*(.56+h.y);
}
float segment(vec2 p,vec2 a,vec2 b) {
    vec2 v=b-a;
    return length(p-a-v*clamp(dot(v,p-a)/max(.0001,dot(v,v)),0.,1.));
}
float dancer(vec2 q,float motion) {
    vec2 shoulder=vec2(.078*sin(motion),.39);
    vec2 hips=vec2(-.064*sin(motion),-.12);
    float h=length((q-shoulder-vec2(0,.204))*vec2(1.,.82))-.101;
    float width=.097+.05*smoothstep(.12,.41,q.y);
    h=min(h,segment(q,hips,shoulder)-width);
    for(int j=0;j<2;++j) {
        float s=j==0?1.:-1.;
        vec2 joint=shoulder+vec2(s*.12,.0);
        vec2 elbow=joint+vec2(s*.25,.136*sin(motion*s+.74));
        vec2 hand=elbow+vec2(s*.19,.206*cos(motion+s));
        vec2 knee=hips+vec2(s*.14+.103*cos(motion+s),-.32);
        vec2 foot=vec2(s*.21+.08*sin(motion),-.81+.1*max(0.,sin(motion)*s));
        h=min(h,min(segment(q,joint,elbow)-.054,segment(q,elbow,hand)-.042));
        h=min(h,min(segment(q,hips+vec2(.053*s,0),knee)-.072,segment(q,knee,foot)-.051));
    }
    return h;
}
float formula(vec2 p,float w) {
    // Integral of x dx = x squared / 2. Each mark is a vector stroke.
    float g=segment(p,vec2(-.74,-.39),vec2(-.58,.39));
    g=min(g,segment(p,vec2(-.74,-.39),vec2(-.86,-.32)));
    g=min(g,segment(p,vec2(-.58,.39),vec2(-.46,.36)));
    for(int j=0;j<3;++j) {
        vec2 q=p-vec2(j==0?-.41:(j==1?-.026:.53),j==2?.17:0.);
        g=min(g,segment(abs(q),vec2(.0),vec2(.072,.123)));
    }
    g=min(g,abs(length(p+vec2(.216,.042))-.064));
    g=min(g,segment(p,vec2(-.152,-.12),vec2(-.152,.177)));
    g=min(g,segment(vec2(p.x,abs(p.y)),vec2(.15,.05),vec2(.33,.05)));
    g=min(g,segment(p,vec2(.42,0),vec2(.82,0)));
    for(int j=0;j<2;++j) {
        vec2 q=(p-(j==0?vec2(.72,.30):vec2(.605,-.203)))*(j==0?1.35:.92);
        g=min(g,segment(q,vec2(-.069,.079),vec2(.066,.079)));
        g=min(g,segment(q,vec2(.066,.079),vec2(-.069,-.079)));
        g=min(g,segment(q,vec2(-.069,-.079),vec2(.066,-.079)));
    }
    return light(g,w);
}

vec3 scene(vec2 p,vec2 uv,int id) {
    float a=param(0), b=param(1), c=param(2), d=param(3);
    float r=max(.001,length(p)), th=atan(p.y,p.x+.00001);
    // Mirror the pitch axis across the two semicircles, keeping the polar seam continuous.
    float x=p.x,y=p.y,hit=react(abs(th)/PI);
    vec3 col=tint*(.011+.028*exp(-2.*r*r));
    vec3 pearl=mix(tint,vec3(1.),.79);
    if(id==0) { // Model Pulse: a faceted crystalline sculpture
        vec2 q=rot(.17*sin(t*.47))*p;
        float facet=react(.5+.58*q.y);
        q.x+=a*(wave(.5+.43*q.y)*.32+.23*facet*q.x);
        float k=abs(q.x)*1.41+abs(q.y)*.82-.71-.062*bass;
        float z=clamp(-k,0.,1.);
        vec2 s=vec2(q.x+.2*sin(3.*q.y+t)*z,q.y+.36*z);
        float phase=fract(s.y-t*c+.25*z);
        float pulse=light(phase-.5,d*(1.+.46*facet));
        vec3 ink=palette(s.x*.26+z*.56);
        col+=(ink*(dust(s*68.,.124,0.)+.18+z)+pearl*b*pulse)*
             (1.-smoothstep(-.005,.0,k));
        col+=tint*light(k,.004)*(1.+.67*beat);
    } else if(id==1) { // Ring Master
        for(int j=0;j<16;++j) {
            if(float(j)>=round(a)) break;
            float k=(float(j)+.5)/a;
            vec2 q=rot(.49*sin(t*.32+2.2*k))*p;
            q.y*=1.5+.29*cos(k*5.+t*.43);
            float h=length(q), angle=atan(q.y,q.x+.00001);
            float orbit=c*.022+.076*d*k+.12*react(k);
            float v=fract(angle*round(b)/TAU+t*(.5+k))-.5;
            float gap=length(vec2(v*TAU*h/b,h-orbit));
            col+=palette(.43*k)*(.76*light(gap,.007+.003*bass+.006*hit)+.17*light(h-orbit,.004));
        }
    } else if(id==2) { // Particle Equalizer: fields of points rise in narrow bands
        float frequency=(floor(uv.x*a)+.5)/a;
        float height=.047+max(spec(frequency),react(frequency))*c;
        vec2 g=vec2(x,y+t*.078)*a;
        g.x+=d*sin(5.*y+t*.66+3.*x)*.43;
        float s=dust(g,b*.064,.93);
        float h=abs(y)-height;
        col+=palette(.54*uv.x+.21*y)*(s*(1.-smoothstep(-.01,.065,h))+.29*light(h,.006));
        col+=tint*(.19+.17*react(uv.x))*exp(-4.*abs(y));
    } else if(id==3) { // Particle Burst: outward streaks separated by velocity
        for(int j=0;j<3;++j) {
            float layer=float(j);
            float spoke=(th/TAU+.5)*round(a)+layer*3.73;
            float seed=rng(vec2(mod(floor(spoke),round(a)),layer));
            float age=fract(t*(.32+seed*.42)+seed*8.);
            float range=age*c*(.68+seed+.26*beat+.32*react(seed));
            float side=(fract(spoke)-.5)*r*TAU/a;
            float gap=length(vec2(side,(r-range)*d));
            col+=palette(.42*seed+.07*layer)*light(gap,.0035*b)*(1.-age);
        }
        col+=pearl*.072/(.088+r*r*21.)*(.33+bass);
    } else if(id==4) { // Man In White: a figure shedding a constellation of sparks
        float h=dancer(p,t*c+mid*.53);
        vec2 q=p*a+vec2(.63*sin(y*8.+t*d),-t*4.);
        float rise=react(.53+.61*y);
        float sparks=dust(q,.143+.06*rise,.95);
        col+=tint*sparks*exp(-max(0.,h)*(6.-2.*rise)/b)*(.9+.69*level);
        col+=pearl*(.86*(1.-smoothstep(-.038,.0,h))+.68*light(h,.004));
    } else if(id==5) { // Flying Equations
        for(int j=0;j<3;++j) {
            float depth=fract(float(j)/3.+t*c*.009);
            vec2 q=rot(d*.41*sin(float(j)*2.+t*.41))*p*(1.48-depth)*b;
            vec2 g=q*vec2(.5,1.);
            float v=rng(floor(g));
            vec2 local=(fract(g)-.5)*vec2(2.,1.);
            local.y+=.076*sin(t*a+v*TAU);
            float band=react(v);
            float ink=formula(local,.016+.006*mid+.008*band);
            col+=palette(v*.31)*ink*pow(sin(PI*depth),2.)*(.63+.9*band);
        }
    } else if(id==6) { // Spirals
        float z=th/TAU+log(r)*c-.093*t;
        float arms=round(a);
        float u=z*arms;
        // Seed the same particle on either side of the polar seam.
        vec2 q=vec2(fract(z)*arms,(r+.11*t)*29.);
        float cover=light(fract(u)-.5,b*(1.+.3*hit));
        col+=palette(r*.39+.08*t)*(dust(q*vec2(4.,1.),d*.061,.62)+.18)*cover*
             smoothstep(.015,.23,r)*(1.+.9*hit);
    } else if(id==7) { // Fireworks: accelerated downward motion after each bloom
        for(int j=0;j<5;++j) {
            float age=t*d+float(j)*.38;
            float v=rng(vec2(floor(age),float(j)));
            age=fract(age);
            vec2 origin=vec2((v-.5)*2.64,.44*sin(68.*v)+.31);
            vec2 q=p-origin+vec2(0.,age*age*.91);
            float lane=(atan(q.y,q.x+.00001)/TAU+.5)*round(a);
            float seed=rng(vec2(floor(lane),v));
            float spark=react(seed);
            float speed=.31+.69*seed;
            float extent=speed*b*.27*(1.-exp(-age*c*2.4))*(1.+.12*beat+.15*spark);
            vec2 offset=vec2((fract(lane)-.5)*length(q)*TAU/a,(length(q)-extent)*.34);
            float flare=light(length(offset),.0035+.002*high+.003*spark);
            col+=(palette(v*.68)*flare+pearl*exp(-21.*length(q)-8.*age))*(1.-age*age);
        }
    } else if(id==8) { // Phase Flow: twin whirlpools joined along a figure eight
        vec2 q=vec2(abs(x)-.44,y-.22*x);
        q.x+=.22*y*sin(t*.31);
        float h=length(q);
        float winding=atan(q.y,q.x+.00001)*sign(x)/TAU;
        float v=(h-.09*t)*a+round(b*.03*a)*winding;
        vec2 g=vec2(fract(winding)*96.,fract(v));
        float density=light(h-.37-.12*react(abs(winding)*2.),.147);
        col+=palette(.16*sign(x)+h*.38)*(dust(g,c,.6)+light(fract(v)-.5,.063)*.38)*density*d;
    } else if(id==9) { // John Whitney: harmonic phase offsets on nested circles
        float count=round(a);
        // All circles share a radial pitch scale. Sample it once outside the orbit loop.
        float outer=.78+.13*bass;
        float ring=react(r/outer);
        for(int j=0;j<48;++j) {
            if(float(j)>=count) break;
            float v=(float(j)+1.)/count;
            float angle=(v*b+.1)*t+TAU*v;
            float size=v*outer;
            vec2 q=p-size*vec2(cos(angle),sin(angle));
            col+=palette(v*.63)*(light(length(q),c*(.0019+.0008*ring))+
                 (.073+.15*ring)*light(r-size,.0018*d));
        }
    } else if(id==10) { // Parametric Surfaces: projected points on a swept tube
        float phi=th+t*.32;
        float center=.52+.13*d*cos(3.*phi)+.098*hit;
        float h=(r-center)/(.086+.135*c+.028*hit);
        float depth=sqrt(max(.0,1.-h*h));
        vec2 q=vec2(fract(th/TAU+.5+.05*depth),acos(clamp(h,-1.,1.))/PI+t*.12);
        float sparks=dust(q*vec2(24.,4.)*round(b),.048*a,.04);
        col+=palette(.26*depth+.12*sin(phi))*sparks*(1.-smoothstep(.96,1.,abs(h)))*1.5;
        col+=tint*light(abs(h)-1.,.022)*.26;
    } else if(id==11) { // Morphing Particles: shift continuously from helix to a woven knot
        float u=.5+.5*sin(t*TAU/a);
        float body=mix(react(uv.x),hit,u);
        for(int j=0;j<2;++j) {
            float signJ=j==0?1.:-1.;
            float v=y-.38*sin(3.6*x+t)*signJ;
            float k=r-.58-.21*cos(3.*th+t)*signJ-.088*bass;
            float h=mix(v,k,u)-.052*body*signJ;
            vec2 q=rot(t*.11)*p;
            col+=palette(.21*signJ+.19*x)*(dust(q*61.,b*.159,.98)+.036*c)*
                 exp(-abs(h)*d)*(1.+level);
        }
    } else if(id==12) { // Particle Man: reveal the dancer as a moving point cloud
        vec2 q=p+.027*d*vec2(sin(c*y*6.+t),cos(c*x*6.-t))*beat;
        float h=dancer(q,.83*t+level);
        vec2 g=rot(.9*sin(t*.33))*q*b;
        float spark=react(rng(floor(g)));
        col+=palette(.35*y+.17*x)*dust(g,a*(.094+.046*spark),.85)*(.74+.61*level+.73*spark)*
             (1.-smoothstep(-.02,.093,h));
        col+=tint*.48*light(h,.014);
    } else if(id==13) { // Shape Morph
        vec2 q=rot(.31*t*a)*p;
        float u=.5+.5*cos(t*TAU/b);
        float h=mix(r,max(abs(q.x),abs(q.y)),u)-.63-.079*hit;
        float z=sqrt(max(.0,-h));
        vec2 grid=q*(1.+.51*z)*53.;
        float cells=dust(grid,c*(.13+.054*hit),.2);
        col+=palette(.27*z+.26*y)*cells*(1.-smoothstep(-.01,.015,h))*d*.017;
        col+=pearl*.32*light(h,.0035);
    } else if(id==14) { // Particulate Matter: a coiled shell of light
        float v=log(r*.9+.01)*a-th/TAU+t*.16;
        float u=fract(v);
        float size=sin(u*PI);
        vec2 q=vec2(fract(th/TAU),u)*vec2(round(b),12.);
        col+=palette(.24*size+.14*r)*dust(q,c*(1.+.36*hit),.13)*(size+.25)*exp(-d*r*r)*(.81+.58*level+.75*hit);
        col+=tint*.45*light(u-.94,.034)*exp(-r);
    } else if(id==15) { // Fluidic Balls: a smooth implicit surface around moving emitters
        float field=0.;
        for(int j=0;j<9;++j) {
            float u=float(j), phi=t*b*.028+u*2.4;
            vec2 q=p-a*vec2(sin(phi+.21*u),cos(phi*1.48));
            field+=(.019+.008*bass+.016*react((u+.5)/9.))/(.006+dot(q,q));
        }
        float iso=1./max(.03,field);
        float spark=dust(p*46.+t*.45,(.09+.039*hit)*c,.8);
        col+=palette(.23*field)*(spark+.46*exp(-iso))*smoothstep(.6,1.,field);
        col+=pearl*light(iso-d,.031+.018*hit);
    } else if(id==16) { // Wave Grid
        vec2 q=p*vec2(.78,1.24);
        float h=length(q);
        q.y+=c*.13*sin(h*8.-t*1.6)*(.45+.6*level+.76*react(uv.x))+.043*wave(uv.x);
        vec2 g=q*vec2(a,b)*.5;
        float points=light(length(fract(g)-.5),d);
        col+=palette(.21*h+.15*sin(t*.49-h*7.))*points*(.56+.77*spec(fract(h)));
    } else if(id==17) { // Tube Trails
        float filament=react(uv.x);
        for(int j=0;j<12;++j) {
            if(float(j)>=round(a)) break;
            float k=(float(j)+.5)/a;
            float phase=t*.72+k*TAU;
            float v=y-(.46+.09*react(k))*sin(x*d+phase)*cos(x*.54+t*.32)-.11*wave(k);
            float fade=fract(k+.28*x-.19*t);
            vec3 ink=palette(k*.65);
            col+=(ink*light(v,c*.125)+pearl*light(v+c*.037,c*(.024+.011*filament)))*
                 exp(-fade*68./b)*(.69+.41*mid+.45*filament);
        }
    } else if(id==18) { // White Holes
        for(int j=0;j<2;++j) {
            float side=j==0?1.:-1.;
            vec2 q=rot(t*.24)*p-vec2(side*b,.089*sin(t+side));
            float h=max(.008,length(q));
            float v=atan(q.y,q.x+.00001)/TAU;
            vec2 g=vec2(mod(v*94.+side*log(h)*c,94.),log(h)*28.-t*d);
            float eject=react(.5+side*(2.*abs(v)-.5));
            col+=palette(.2*side+.23*h)*dust(g,a*(.064+.025*eject),.88)*exp((-1.56+.61*eject)*h);
            col+=pearl*exp(-14.*h)*(.9+.77*bass);
        }
    } else if(id==19) { // Silk
        float u=y-.4*sin(2.2*x+.35*t)-.16*sin(3.*x-t*.76+level);
        float tension=react(uv.x);
        float v=u/(.16+d*.29+.19*cos(x*3.+t*.54)+.068*tension);
        vec2 g=vec2(x*.24-.087*t,v*c)*a;
        float spangle=dust(g,b*.053,.19);
        float threads=light(fract(g.y)-.5,.046+.032*tension);
        col+=palette(.16*x+.19*v)*(spangle+.6*threads+.063)*exp(-v*v);
    } else { // Trails: analytic arc segments follow independent circular paths
        for(int j=0;j<24;++j) {
            if(float(j)>=round(a)) break;
            float k=(float(j)+.5)/a;
            vec2 q=rot(k*PI)*p;
            q.y*=1.73;
            float h=length(q)-b*.004*(.39+.62*k)-.079*beat;
            float trail=fract((atan(q.y,q.x+.00001)-t*c*(.5+k))/TAU+3.*k);
            col+=palette(k*.68)*light(h,.007+.003*bass+.005*hit)*exp(-trail*d*(1.-.4*hit));
        }
    }
    return col;
}
