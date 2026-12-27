// Original procedural tribute. Echoes use delayed phases of the active signal,
// keeping the output independent of any previous window or swapchain.
mat2 spin(float a) { return mat2(cos(a),sin(a),-sin(a),cos(a)); }
float hash(vec2 p) {
    vec3 h=fract(p.xyx*vec3(.1437,.1279,.1723));
    h+=dot(h,h.yzx+19.78);
    return fract((h.x+h.z)*h.y);
}
float glow(float h,float w) {
    float s=abs(h)/max(w,.0001);
    return 1./(1.+s*s)+.19*exp(-.26*s);
}
float trace(float u,float w,float dx) {
    return glow(fract(u+.5)-.5,dx*w)*(1.-smoothstep(.16,.63,dx));
}
float trace(float u,float w) {
    return trace(u,w,max(.0001,fwidth(u)));
}
float sq(vec2 p) { return max(abs(p.x),abs(p.y)); }
float cell(vec2 p) {
    vec2 m=floor(p), u=fract(p);
    u=u*u*(3.-2.*u);
    return mix(mix(hash(m),hash(m+vec2(1,0)),u.x),
               mix(hash(m+vec2(0,1)),hash(m+1.),u.x),u.y);
}
float slit(float q,float w) { return 1.-smoothstep(w-.005,w+.005,abs(q)); }
float oval(vec2 q,vec2 size) { return length(q/size)-1.; }
float silhouette(vec2 q) {
    // An original cut-paper profile looking right.
    float h=oval(q-vec2(-.07,.31),vec2(.41,.52));
    h=min(h,oval(q-vec2(.094,.067),vec2(.24,.288)));
    h=min(h,oval(q-vec2(-.132,-.297),vec2(.16,.44)));
    h=min(h,oval(q-vec2(-.16,-.89),vec2(.79,.44)));
    h=min(h,oval(q-vec2(.342,.19),vec2(.074,.044)));
    h=min(h,oval(q-vec2(.298,.019),vec2(.063,.034)));
    h=min(h,oval(q-vec2(-.43,.506),vec2(.197,.187)));
    return h;
}
vec3 scene(vec2 p,vec2 uv,int id) {
    float a=param(0), b=param(1), c=param(2), d=param(3);
    float x=p.x,y=p.y,r=max(length(p),.001);
    float th=atan(y,x+.00001), ang=th/TAU+.5;
    // Mirror angular bands at the seam so circular surfaces stay closed.
    float hit=react(abs(th)/PI), low=.07*bass+.055*beat;
    vec3 pearl=mix(tint,vec3(1.),.75);
    vec3 col=tint*(.014+.037*exp(-2.*r*r));
    if(id==0) { // Spiral Bloom
        float h=r-low-.081*hit;
        float u=fract((ang+.038*t+d*h*.071)*round(a))-.5;
        float z=length(vec2(h*2.45/b-.88,u/c))-.81;
        float iridescence=.56+.44*cos(4.*z+t+2.*th);
        vec3 ink=palette(.24*iridescence+.12*h);
        col+=(ink*(.37*slit(z,.72)+glow(z,.031))+.58*pearl*glow(z+.26,.023))*
              smoothstep(.04,.19,r);
        col+=tint*exp(-8.*r)*(.72+hit);
    } else if(id==1) { // Spectrum Starburst
        float u=(ang+.021*t)*round(a);
        float sector=mod(floor(u),round(a));
        float peak=react((sector+.5)/round(a));
        float inner=.085+.45*b+low;
        float outer=inner+.082+c*.2*(peak+.17*sin(sector*2.47)+.21);
        float spark=glow(fract(u)-.5,d*1.85);
        col+=palette(.3*peak+.17*sin(th))*spark*smoothstep(inner-.043,inner,r)*
             (1.-smoothstep(outer-.03,outer,r));
        col+=pearl*(glow(r-inner,.006)+glow(r-outer,.014)*spark);
    } else if(id==2) { // Feedback Dream: spatial afterimages in a folding vortex
        float z=log(.08+r);
        float v=round(a)*(th+z*b+.23*t);
        float fold=react(.5+.5*cos(th+z*b+.23*t));
        float h=z*3.+sin(v)*c*(1.+.41*fold)+wave(.5+.4*cos(v))*.35;
        float trail=fract(h+.51*t);
        col+=palette(.15*h+.2*sin(v))*exp(-d*trail)*smoothstep(.035,.22,r);
        col+=pearl*.31*trace(h+.51*t,.84);
    } else if(id==3) { // Vector Echoes
        float spread=react(uv.x);
        for(int j=0;j<32;++j) {
            if(float(j)>=round(a)) break;
            float k=float(j)/a;
            float v=abs(y)-.043-k*(.46+.14*spread)*b;
            float curve=.11*sin(x*3.+t-k*4.)+c*wave(fract(uv.x+.1*k))+.12*level;
            float h=v-curve*(1.-k*.6)-x*x*.11;
            col+=palette(k*.42+.14*x)*glow(h,.0026*d)*(1.-k*.68);
        }
    } else if(id==4) { // Liquid Drift
        vec2 q=spin(.24*sin(t*.21))*p;
        float swell=.18*wave(.5+.31*q.x), width=react(.5+.31*q.x);
        for(int j=0;j<8;++j) {
            if(float(j)>=round(a)) break;
            float k=(float(j)+.5)/a-.5;
            float v=q.y-c*k-.22*sin(2.*q.x+t*d+k*3.)-swell;
            float u=v/(b*(.31+.17*cos(q.x*3.+t+k*5.)+.093*width));
            col+=palette(.32*k+.08*u)*(.18*slit(u,1.)+glow(u-1.,.035)+.6*glow(u+.86,.09));
        }
    } else if(id==5) { // Dream Wallpaper
        vec2 g=spin(t*.07)*p*a;
        vec2 q=abs(fract(g)-.5);
        float u=sin(q.x*b+t)+sin(q.y*b+t)+cos(length(q)*c-t+.67*mid);
        float warp=u*(.62+.31*react(length(q)*1.414))+d*(q.x+q.y);
        col+=palette(.22*warp)*(.29+.48*pow(.5+.5*cos(6.*warp),4.))+
             pearl*.34*trace(warp,1.);
    } else if(id==6) { // Deep Space Feedback
        float z=-log(r);
        vec2 q=vec2(mod(ang*128.+c*sin(6.*z+t),128.),z*19.+t*(2.+b*5.));
        float seed=hash(floor(q));
        float streak=length((fract(q)-.5)*vec2(1.,1.-.84*b));
        col+=palette(seed*.48)*glow(streak,d*(.057+.029*hit))*step(1.-a,seed)*smoothstep(.04,.32,r);
        float h=.43+low+.19*c*wave(.5+.5*sin(th))+.048*hit;
        col+=tint*glow(r-h,.008)+pearl*.34*glow(r-h-.042,.004);
    } else if(id==7) { // Filament
        float center=.21*sin(x*1.83-t*.54)+d*.27*wave(uv.x);
        float braid=a*(.29+abs(x)/c)*(1.+.37*react(uv.x));
        for(int j=0;j<9;++j) {
            float k=float(j)/9.;
            float v=x*b+t*.79+k*TAU;
            float h=y-center-braid*cos(v);
            col+=palette(.42*k+.12*x)*glow(h,.003+.003*high)*(.7+.34*sin(v));
        }
    } else if(id==8) { // Lightwell
        float z=th+.037*d*sin(r*14.-t+th*4.)+.11*t;
        float count=round(72.*a);
        float lane=(z/TAU+.5)*count;
        float rayId=mod(floor(lane),count);
        float lengthRay=(.12+.53*hash(vec2(rayId,3.)))*b+.33*react((rayId+.5)/count)*c;
        float ray=glow(fract(lane)-.5,.056)*smoothstep(.02,.14,r);
        col+=palette(.14*r+.21*sin(th))*(ray*(1.-smoothstep(.73,1.,r/lengthRay))+.084*exp(-r*3.));
        col+=pearl*glow(r-low,.071)*(.58+bass);
    } else if(id==9) { // Rocky Descent: fly into a ravine of layered rock
        float z=-log(.04+r);
        // Sample each octave along a closed circle to join the tunnel walls.
        float depth=z*b+t*.57;
        vec2 q=(p/r)*(a/TAU)+vec2(.31,1.)*depth;
        float lowFreq=cell(q*.52);
        float mineral=cell(q+lowFreq*3.)+.41*cell(q*3.);
        float h=min(1.,r*(.38+.95*mineral));
        float vein=trace(mineral*c+depth*.47,d);
        float ore=react(mineral/1.41);
        col+=palette(.16*mineral+.04*z)*h*(.056+.5*lowFreq+vein*(.54+.32*level+.75*ore));
        col+=tint*.28*exp(-11.*abs(r-.12-.07*bass));
    } else if(id==10) { // Basic Shapes
        vec2 q=spin(t*.16)*p;
        for(int j=0;j<12;++j) {
            if(float(j)>=round(a)) break;
            float k=float(j)/a;
            vec2 s=spin(b*k+t*.15)*q;
            float shape=j%3==0?r:(j%3==1?sq(s):max(-s.y,.866*abs(s.x)+.5*s.y));
            float pulse=react((float(j)+.5)/a);
            float h=shape-(.13+k*.67)*c-low-.066*pulse;
            col+=palette(k*.47)*glow(h,d*.0025)*(1.+.37*pulse);
        }
    } else if(id==11) { // Lensfield
        float rad=.56*a+low;
        float inside=1.-smoothstep(rad-.006,rad+.002,r);
        float nz=sqrt(max(.0,1.-r*r/(rad*rad)));
        float v=ang*round(c)+.18*t+nz*1.8;
        float rings=(r+.18*nz+.059*hit)*b;
        vec2 slope=vec2(dFdx(v),dFdy(v));
        slope-=round(slope/round(c))*round(c);
        float glass=trace(v,.81,abs(slope.x)+abs(slope.y))+trace(rings,1.08);
        col+=palette(nz*.27+.14*sin(th))*(glass*(.29+.53*inside)+glow(r-rad,d*.17));
        col+=pearl*(.37*glow(r-.114,.012)+.59*glow(nz-.36,.07))*inside;
    } else if(id==12) { // Orbit Loom
        for(int j=0;j<16;++j) {
            if(float(j)>=round(a)) break;
            float k=float(j)/a;
            float v=th*round(b)+k*TAU+t*.54;
            float h=r-.65*c-.33*d*cos(v)-.088*sin(2.*th+k*TAU-t)-.065*hit;
            col+=palette(.44*k+.09*cos(v))*glow(h,.0034+.002*beat+.002*hit)*(.66+.33*sin(v));
        }
    } else if(id==13) { // Magnetic Lattice
        float field=react(r/c);
        for(int j=0;j<4;++j) {
            if(float(j)>=round(a)) break;
            float k=float(j)/a;
            vec2 q=spin(k*PI+sin(r*2.-t*.52)*d*.32)*p/c;
            q+=(.117+.061*field)*sin(3.*q.yx+t*.77+k*TAU+mid);
            vec2 g=q*b;
            col+=palette(.27*k+.14*r)*(trace(g.x,.69)+trace(g.y,.69))*
                  exp(-dot(q,q))*.55;
        }
    } else if(id==14) { // Dotwell
        vec2 q=p-.23*vec2(sin(.37*t),cos(.46*t));
        float z=-log(max(.003,length(q)));
        float theta=atan(q.y,q.x+.00001)/TAU;
        vec2 g=vec2((theta+z*c)*round(a),z*b*.11+t*2.);
        float column=fract((floor(g.x)+.5)/round(a));
        float dotSize=d*(.36+.09*level+.19*react(column));
        col+=palette(.14*z+.18*cos(theta*TAU))*glow(length(fract(g)-.5),dotSize)*
             smoothstep(.09,.32,length(q));
    } else if(id==15) { // Glasscoil
        float phase=x*(2.+c*5.)+t;
        float arc=a*sin(phase)*.58+.16*sin(x*1.4+t*.32)+.09*wave(uv.x);
        float v=(y-arc)/(b*(1.+.38*react(.5+.5*x/d)));
        float cover=slit(x,d);
        float shade=sqrt(max(.0,1.-v*v));
        col+=palette(.26*shade+.08*cos(phase))*(.52*shade+.66*glow(abs(v)-1.,.06))*cover;
        col+=pearl*glow(v-.49,.059)*cover*(.56+.35*cos(phase));
    } else if(id==16) { // Emberflux
        vec2 q=spin(.24*t)*p;
        q.y+=.16*a*sin(x*2.+t);
        q+=.13*b*sin(q.yx*c+t*d+level);
        float h=length(q)-.56-low-.065*hit;
        float ash=hash(floor(q*139.));
        col+=palette(.17*sin(q.x*5.+t))*exp(-6.*abs(h))*(.33+pow(ash,9.)*1.56);
        col+=pearl*glow(h,.007+.005*hit)*(.61+.34*beat);
    } else if(id==17) { // Fractal Mosaic
        vec2 q=spin(.095*t)*p*a;
        for(int j=0;j<6;++j) {
            if(float(j)>=round(b)) break;
            q=spin(radians(c)+.09*sin(t+mid))*abs(fract(q)-.5)*2.16;
            float v=sq(q)-.33-.051*hit-.059*react((float(j)+.5)/round(b));
            col+=palette(float(j)*d/720.+.07*r)*glow(v,.014)*.52;
        }
    } else if(id==18) { // Chromatic Contours
        vec2 q=p*a+vec2(.08*t,-.09*t);
        float h=cell(q)+d*.45*cell(2.7*q+t*.16)+.092*wave(uv.x);
        float ridge=glow(fract(h*b)-.5,c*(1.+.88*react(h/(1.+.45*d))));
        col+=palette(.58*h)*(.14+.19*h+ridge*(.63+.37*beat));
    } else if(id==19) { // Neon Rain
        float lane=(x+d*y*.36+.06*sin(4.*y+t)*mid)*a*.24/b;
        float seed=hash(vec2(floor(lane),1.));
        float z=fract(y*.54+t*(.29+.67*seed)+seed*11.);
        float charge=react(seed);
        float streak=glow(fract(lane)-.5,.057+.094*seed);
        col+=palette(.28*seed)*streak*(exp(-8.*z/(c*(1.+charge)))+.07)*(.77+.42*charge);
        col+=pearl*glow(z,.012)*streak;
    } else if(id==20) { // Phosphor Waterfall
        float k=abs(x)/b;
        float ridge=c*.29*react(fract(k*.62));
        float z=(y+.69-ridge-.1*sin(x*5.+t))/d;
        float height=z+.056*sin(11.*z+4.*x-t*1.24);
        float line=trace(height*a,1.02);
        float fade=smoothstep(-.04,.07,z)*(1.-smoothstep(.52,1.,z));
        col+=palette(.31*height+.087*k)*line*fade;
        col+=tint*.49*glow(z,.014);
    } else if(id==21) { // Interference Garden
        vec2 q=spin(radians(d)+t*.19)*p*a;
        vec2 gap=vec2(c+.17*bass,0.);
        float v=length(q-gap),w=length(q+gap);
        float field=sin(v*b-2.*t+.77*react(.5+q.x/(3.*a)))+
                    sin(w*b-2.*t+mid+.77*react(.5-q.x/(3.*a)));
        col+=palette(.21*field+.05*r)*pow(abs(field)*.5,3.)+
             pearl*.32*glow(field,.079)*exp(-r);
    } else if(id==22) { // Radial Machines: interlocking aperture blades
        float k=(r-.38*c-low)*a;
        float ring=floor(k);
        float sector=ang*round(b)+mix(-1.,1.,mod(ring,2.))*t*.16;
        float tooth=slit(fract(sector)-.5,.24);
        float charge=react((ring+fract(floor(sector)/round(b)))/a);
        float h=fract(k)-.21-d*tooth*(1.+.21*charge);
        vec3 metal=mix(tint,pearl,.5+.5*cos(th*2.+ring*.7));
        col+=metal*(.071+.54*glow(h,.066+.043*charge)+.34*glow(fract(sector)-.5,.05))*
             smoothstep(-.1,.26,k)*(1.-smoothstep(.47,.91,k/a));
    } else if(id==23) { // Electric Ink
        vec2 q=p*vec2(a,a/d);
        q+=c*.41*sin(q.yx*2.+vec2(.52*t,-.69*t));
        float h=cell(q)+.078*wave(uv.x);
        float thread=trace(h*b,.76+.62*react(h));
        col+=palette(.28*h+.058*y)*thread*(.41+.6*cell(p*4.-t*.11)+.26*level);
    } else if(id==24) { // Reactive Portrait
        vec2 q=p/b;
        q.x+=c*.43*wave(.5+.43*y)+d*sin(r*21.-t*2.+mid);
        q=spin(.043*sin(t*.76))*q;
        float edge=silhouette(q);
        vec3 ink=palette(.17*q.y+.09*sin(5.*q.x+t));
        float aura=react(.5+.5*q.y);
        float ghost=silhouette(q+vec2(a*(.089+.08*beat+.12*aura),0.));
        col+=ink*(.29*slit(ghost+.41,.42)+.68*glow(ghost,.017));
        col=mix(col,ink*(.16+.38*cell(q*5.+t*.19)),1.-smoothstep(-.005,.006,edge));
        col+=pearl*glow(edge,.009+.011*aura);
    } else if(id==25) { // Prism Cathedral
        float v=round(b)*(ang+t*.024);
        float z=r*a/c+.15*sin(v*TAU)+.15*hit;
        vec2 facet=abs(fract(vec2(v,z))-.5);
        float seam=facet.x+facet.y*d-.36;
        float glass=.5+.5*sin(3.*mod(floor(v),round(b))+5.*floor(z)+t+1.25*hit);
        col+=palette(.44*glass+.11*r)*(glow(seam,.056)+.29*slit(seam,.31))*
             smoothstep(.11,.31,r);
        col+=pearl*.64*glow(r-.19-low,.008);
    } else if(id==26) { // Laser Rings
        for(int j=0;j<16;++j) {
            if(float(j)>=round(a)) break;
            float k=(float(j)+.5)/a;
            vec2 q=spin(t*.21+k*c)*p;
            q.y*=1.+d*abs(sin(.49*t+k*PI));
            float distanceToRing=length(q)-b*(.27+.57*k)-.045*hit-.064*react(k);
            col+=palette(.43*k)*glow(distanceToRing,.003+.003*beat)*.76;
        }
    } else if(id==27) { // Pixel Cascade
        float lane=uv.x*round(a);
        float seed=hash(vec2(floor(lane),3.));
        float kick=react((floor(lane)+.5)/round(a));
        vec2 g=vec2(lane,uv.y*round(b)-t*(1.+4.*seed)-d*kick);
        vec2 tile=fract(g)-.5;
        float strength=hash(floor(g));
        float shine=tile.y>.28*c?1.22+.48*kick:.73;
        col+=palette(.31*strength+.21*seed)*slit(sq(tile),.48*c)*strength*shine;
    } else { // Particle Ribbons
        float lift=react(uv.x);
        for(int j=0;j<24;++j) {
            if(float(j)>=round(a)) break;
            float k=(float(j)+.5)/a;
            float h=y-d*(.32+.12*lift)*sin(1.75*x+k*TAU+t)*cos(t*.37-x*.75)-.13*wave(k);
            float v=fract(.18*x+k-.17*t);
            float bead=glow(fract(v*85.)-.5,.17);
            col+=palette(.47*k+.08*x)*glow(h,c)*(bead+.27)*exp(-3.*v/b)*(.74+level);
        }
    }
    return col;
}
