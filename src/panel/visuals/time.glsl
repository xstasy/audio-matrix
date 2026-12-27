// Clock faces use the selected local time. Only the decorations follow t.
float clockRand(vec2 cell) {
    vec3 h = fract(cell.xyx * vec3(.1031,.103,.0973));
    h += dot(h, h.yzx + 33.33);
    return fract((h.x + h.y) * h.z);
}
mat2 clockRotate(float a) {
    return mat2(cos(a), sin(a), -sin(a), cos(a));
}
float fillClock(float d) {
    float w = max(fwidth(d)*.6, .0006);
    return 1.-smoothstep(-w,w,d);
}
float clockBox(vec2 p,vec2 b,float radius) {
    vec2 q = abs(p)-b+radius;
    return length(max(vec2(0.),q))+min(max(q.x,q.y),0.)-radius;
}
float segment(vec2 p,vec2 a,vec2 b) {
    vec2 d = b-a;
    return length(p-a-d*clamp(dot(p-a,d)/dot(d,d),0.,1.));
}
vec2 faceUV(vec2 p) { return .5+p*vec2(.36,-1.44); }
float face(vec2 p) { return lettering(faceUV(p)); }
float haze(vec2 p,float r) {
    vec2 x = vec2(r,0.);
    return (face(p+x)+face(p-x)+face(p+x.yx)+face(p-x.yx))*.25;
}
float motes(vec2 p,float size) {
    vec2 id = floor(p);
    float u = clockRand(id);
    vec2 pt = fract(p)-vec2(.2+.6*u,.2+.6*clockRand(id+5.2));
    float d = length(pt)/max(.001,size);
    return exp(-d*d)*(.55+.45*cos(t*(1.+high)+u*TAU))*step(.54,u);
}

vec3 waterBeads(vec2 p) {
    float strength = param(6)*(.35+bass);
    p += strength*.08*vec2(sin(8.*p.y+t),sin(p.x*11.+1.5*t));
    vec2 ref = vec2(0.);
    float sparkle = 0., shade = 0.;
    for (int i=0;i<3;++i) {
        float fi = float(i);
        vec2 pos = p*(6.+fi*13.) + vec2(fi*31.,t*param(3)*(.45+fi));
        pos.y += clockRand(vec2(floor(pos.x),fi))*2.;
        vec2 id = floor(pos);
        float r = clockRand(id);
        // Larger, foreground beads answer the lower frequencies.
        float energy = react((fi+r)/3.);
        vec2 drop = fract(pos)-.5 + .21*vec2(sin(r*19.),cos(r*53.));
        drop.y *= .86;
        float radius = (.11+.21*r+.15*beat*param(5)+.047*energy)*(i==0?.79:1.);
        float d = length(drop)/radius;
        float cover = step(r,.16+param(2)*.78+beat*param(5))*(1.-smoothstep(.88,1.,d));
        vec3 normal = vec3(drop/radius, sqrt(max(0.,1.-d*d)));
        ref += cover*normal.xy*(param(1)-1.)*.23/(fi+1.);
        float specular = pow(max(0.,dot(normal,vec3(-.41,.57,.71))),20.);
        sparkle += cover*((.8+.72*energy)*specular+.38*pow(max(0.,d),4.)+.28*max(0.,-normal.y));
        shade += cover*(.36+.32*normal.y);
    }
    vec2 q = p+ref;
    vec3 sky = mix(tint,palette(.11*sin(t*.27+3.*q.x)),.34);
    vec3 bg = sky*(.035+.26*exp(-1.3*dot(q,q))+.12*exp(-7.*abs(q.y-.5*sin(q.x))));
    vec2 fringe = ref*param(4)*6.;
    vec3 type = vec3(face(q+fringe),face(q),face(q-fringe));
    return (bg+type*(.53+.34*sky)+.07*sky*haze(q,.027))*(1.-min(shade,.78))
        + sparkle*(.68+.32*sky);
}

vec3 chronoDust(vec2 p) {
    vec3 bg = vec3(.011,.009,.022)+tint*.04*exp(-1.4*dot(p,p));
    float pull = param(5), depth = param(1);
    for(int i=0;i<3;++i) {
        float z = float(i);
        float scale = (102.-z*29.)/sqrt(param(2));
        vec2 q = p;
        float drift = t*param(6)*(3.+z);
        q.y -= sin(3.4*q.x+drift)*depth*(.012+.04*z)*(.38+level);
        q.x += z*.023*depth*cos(3.*p.y+drift);
        vec2 cell = floor(q*scale);
        vec2 center = (cell+.5)/scale;
        float n = clockRand(cell+z*17.);
        float energy = react(n);
        vec2 d = fract(q*scale)-.5;
        d += .25*vec2(sin(32.*n+drift),cos(12.*n-drift));
        float angle = n*TAU+drift;
        vec2 target = center + vec2(cos(angle),sin(angle))*
            (.003+z*depth*.03+.025*beat) / sqrt(pull);
        float amount = face(target);
        float size = .025*param(2)*(1.5+n+.5*high+1.23*energy);
        float light = exp(-dot(d,d)/size);
        vec3 ink = mix(tint,palette(.057*param(4)*t+center.x*.13+n*.13),.52);
        ink = mix(vec3(.86),ink,param(3));
        bg += ink*light*(amount*(1.7-z*.49+.46*energy)+.25*step(.96,n));
    }
    return bg+face(p)*tint*.12;
}

vec3 fluidTime(vec2 p) {
    float phase = t*param(1);
    vec2 q = p*vec2(1.,1.48);
    float visc = 1.-.78*param(2);
    vec2 center = vec2(.52*sin(phase*.37), .19*cos(phase*.66));
    vec2 offset = q-center;
    float radius = length(offset);
    float energy = react(radius*.57);
    float theta = radius*param(4)*2.1-phase*3.4+.58*energy;
    float other = length(q+center.yx)*18.-phase*2.3;
    float ripple = sin(theta)+.54*sin(other)+.27*sin(9.*q.x+phase);
    float crest = pow(.5+.5*cos(theta),.2/param(5));
    float force = visc*(.011+.018*bass+.016*param(6)*beat);
    vec2 displaced = p + force*vec2(sin(other),ripple);
    vec2 normal = vec2(.47*cos(other)+.15*sin(theta),ripple)*visc;
    vec2 e = vec2(.013,0.);
    float letter = face(displaced);
    normal += param(3)*vec2(face(displaced+e)-face(displaced-e),
                              face(displaced+e.yx)-face(displaced-e.yx));
    float stripe = .5+.5*cos(5.*p.y+normal.y*1.7+.28*cos(normal.x));
    float shine = pow(stripe,7.);
    vec3 water = tint*(.035+.1*stripe+.23*shine+crest*(.12*(.4+bass)+.33*energy));
    water += vec3(.4,.68,.93)*pow(shine,3.)*.16;
    vec3 surface = mix(water,.16+(.63+.21*mid)*tint+.26*shine,letter);
    surface += vec3(.63,.79,1.)*max(0.,normal.y+.35*normal.x)*(.13+.08*high);
    return surface*exp(-.37*p.y*p.y);
}

vec3 displaceTime(vec2 p) {
    vec2 cells = p*49.;
    vec2 id = floor(cells);
    // Keep the three assignments while spreading their partials across cells.
    float x = (id.x+.5)/49.;
    float energy = react(.5+x/2.77);
    float band = x<-.45 ? mix(bass,energy,.44)*param(3)
               : x>.45 ? mix(high,energy,.44)*param(5)
                        : mix(mid,energy,.44)*param(4);
    vec2 local = fract(cells)-.5;
    float n = clockRand(id);
    float pulse = exp(-ub.clockTime.w*7.);
    float vibration = sin((t+2.*n)*(2.+8.*param(1)));
    float push = (.22*band+.024*pulse)*param(2)*vibration;
    vec2 q = (id+.5)/49. + push*vec2(.18*sin(n*58.),.27*cos(n*34.));
    float glyph = face(q);
    float block = 1.-smoothstep(.37,.5,max(abs(local.x),abs(local.y)));
    float intensity = (.6+.42*n+band*.26+.11*pulse)*(.49+.09*param(6));
    float sparkle = motes(cells*.24+vec2(.4*t,0.),.061);
    vec3 ink = mix(tint,palette(.14*p.x+.12*n),.67);
    float falloff = exp(-3.8*abs(p.y));
    return vec3(.009,.012,.026)+tint*.054*falloff+sparkle*.28*ink+
        ink*(glyph*(.25+.92*block)*intensity+.14*face(p)+.1*haze(p,.04));
}

// One connected fossil silhouette with a curved vertebral column, rib cage,
// articulated legs and a separate jaw. Used as a museum exhibit in Time Slip.
float fossil(vec2 p) {
    float arc = .23+.22*cos(2.15*(p.x-.08));
    float tail = min(p.x+1.44,.4-p.x);
    float joints = fract((p.x+1.44)*26.);
    float spine = max(abs(p.y-arc)-(.013+.018*clamp(p.x+1.33,0.,1.))*(.85+.3*sin(PI*joints)), -tail);
    float scale = smoothstep(-1.44,-.64,p.x);
    float bones = min(spine,max(abs(p.y-arc-.036*scale)-.018*scale,
                               max(-tail,(abs(joints-.5)-.16)*.05)));
    if(abs(p.x)<.64) {
        for(int i=0;i<9;++i) {
            float k = float(i)/8.;
            float h = .22+.18*sin(k*PI);
            vec2 r = p-vec2(-.35+k*.7,.42-.1*abs(k-.6));
            float f = -r.y/h;
            float rib = abs(r.x+.07*sin(PI*f)-.045*f)-.011;
            bones = min(bones,max(rib,max(-f,f-1.)*h));
        }
        bones = min(bones,length(p-vec2(-.35,.29))-.071);
        for(int i=0;i<2;++i) {
            float s = float(i)*2.-1.;
            vec2 hip = vec2(-.34,.3);
            vec2 knee = vec2(-.31+s*.14,.085);
            vec2 ankle = vec2(-.39+s*.17,-.11);
            vec2 toe = vec2(-.3+s*.15,-.21);
            bones = min(bones,segment(p,hip,knee)-.037);
            bones = min(bones,segment(p,knee,ankle)-.024);
            bones = min(bones,segment(p,ankle,toe)-.019);
            bones = min(bones,segment(p,toe,toe+vec2(.12,.008))-.017);
            bones = min(bones,length(p-knee)-.049);
            vec2 elbow = vec2(.37+s*.025,.15);
            bones = min(bones,segment(p,vec2(.32,.32),elbow)-.018);
            bones = min(bones,segment(p,elbow,elbow+vec2(.12,.026))-.012);
        }
    }
    bones = min(bones,segment(p,vec2(.38,.37),vec2(.66,.57))-.03);
    vec2 skull = clockRotate(.19)*(p-vec2(.85,.54));
    float cranium = min(clockBox(skull,vec2(.236,.077),.046),
                        length((skull+vec2(.13,-.02))*vec2(.8,1.))-.134);
    cranium = max(cranium,.054-length(skull+vec2(.127,-.04)));
    cranium = max(cranium,.037-length(skull-vec2(.013,.005)));
    cranium = max(cranium,.022-length(skull-vec2(.18,.02)));
    float teeth = max(abs(fract((skull.x+.04)*23.)-.5)*.076-.017-(skull.y+.074)*.35,
                      max(abs(skull.x-.07)-.148,abs(skull.y+.092)-.027));
    bones = min(bones,min(teeth,cranium));
    return min(bones,segment(skull,vec2(-.19,-.047),vec2(.202,-.18-.045*beat))-.017);
}

vec3 daftTime(vec2 p) {
    float bend = param(5)*(.022+.042*mid);
    vec2 q = p + bend*vec2(sin(9.*p.y+t),.6*cos(8.*p.x+t*1.7));
    if(param(6)>.5) q.y += .39;
    float front = face(q);
    float depth = 0.;
    for(int i=1;i<=6;++i) {
        vec2 edge = q+float(i)*param(1)*vec2(-.0015,.0018);
        depth = max(depth,face(edge));
    }
    float bevel = abs(haze(q,.004+.005*param(2))-front);
    float energy = react(faceUV(q).x);
    float h = .48-.39*tanh(17.*(q.y+.04*cos(q.x*4.+t*.43)))+.11*sin(q.y*40.);
    vec3 chrome = mix(vec3(.08,.12,.21),vec3(.96,.98,1.),h);
    chrome += tint*pow(max(0.,cos(14.*q.y+.39*cos(3.*q.x+t)+.35*energy)),14.)*(.7+high);
    chrome = (chrome-.45)*param(4)+.45;
    float beam = pow(max(0.,1.-abs(q.y-.07*sin(q.x*2.+t))*.7),8.);
    vec3 bg = vec3(.017,.017,.029)+tint*beam*(.19+.22*level);
    if(param(6)>.5) {
        float bones = fossil(p-vec2(0.,.04));
        bg += tint*(fillClock(bones)*(.62+.34*level)+.29*exp(-55.*abs(bones)));
    }
    vec3 back = mix(bg,tint*(.64+.33*energy),depth);
    return mix(back,chrome,front)+bevel*param(3)*.24*tint+.11*beam*tint;
}

vec2 clockLeaves(vec2 p) {
    vec2 uv = faceUV(p);
    vec2 clip = abs(uv-.5);
    return texture(letters,clamp(uv,0.,1.)).rg*step(max(clip.x,clip.y),.5);
}
vec3 flipClock(vec2 p) {
    bool date = round(param(7))==2.;
    bool six = param(0)>=.5 || date;
    float pitch = six ? 1.002 : 1.31;
    float index = six ? clamp(round(p.x/pitch),-1.,1.) : (p.x<0.?-.5:.5);
    vec2 q = p-vec2(pitch*index,.067);
    // Mirror the face below the plinth.
    float mirror = step(q.y,-.38);
    float originalY = q.y;
    if(mirror>.5) q.y = -.76-q.y;
    vec2 size = vec2(pitch*(six?.414:.44),.343);
    float edge = clockBox(q,size,.047);
    // The bitmap is tightly fitted around four or six digits. Map each pair
    // onto its own card and leave a gutter for the independent colon lights.
    vec2 word = vec2(q.x*(six?1.04:.93)+index*(six?.965:1.15),q.y);
    // The colon sits between the leaves and never flips.
    float dots = six ? abs(abs(p.x)-.502) : abs(p.x);
    float colon = length(vec2(dots,abs(q.y)-.115))-.031;
    float elapsed = ub.clockTime.w;
    if(date) elapsed += 3600.*ub.clockTime.x+60.*ub.clockTime.y+ub.clockTime.z;
    else if(!six) elapsed += ub.clockTime.z;
    float phase = smoothstep(0.,min(six&&!date?1.:2.,param(6)),elapsed);
    float angle = cos(PI*phase);
    // Only turn a leaf if its displayed digits change. Midnight and minute
    // rollovers can change several pairs together.
    bool turn = true;
    if(!date && round(param(7))!=3.) {
        if(index<0.) turn = ub.clockTime.y==0. && ub.clockTime.z==0.;
        else if(six && index==0.) turn = ub.clockTime.z==0.;
    }
    if(!turn) angle = -1.;
    vec2 still = clockLeaves(word);
    float digit = q.y>0. ? still.y : still.x;
    float shade = q.y>0. ? .96 : .76;
    if(angle*q.y>0. && abs(q.y)<.343*abs(angle)) {
        vec2 turning = clockLeaves(vec2(word.x,q.y/max(.003,abs(angle))));
        digit = angle>0. ? turning.x : turning.y;
        shade = (.24+.74*abs(angle))*(q.y>0. ? 1. : .82);
    }
    digit *= 1.-smoothstep(six?.386:.467,six?.397:.482,abs(q.x)*(six?1.04:.93));
    vec3 faceColor = vec3(.105,.114,.139)+param(1)*(.04+.026*cos(7.*p.x+2.*q.y));
    vec3 card = mix(faceColor,vec3(.96)+.04*tint,digit)*shade;
    card *= .12+.88*smoothstep(.003,.009,abs(q.y));
    float energy = react(.5+p.x/(pitch*(six?3.:2.)));
    card += tint*(.46+.63*energy)*param(2)*exp(-155.*abs(edge))*(.65+.35*q.y);
    float hinge = clockBox(vec2(abs(q.x)-size.x+.018,q.y),vec2(.015,.033),.008);
    card = mix(card,vec3(.16+.12*cos(q.y*130.)),fillClock(hinge));
    vec3 bg = vec3(.009,.012,.021)+tint*(.041*exp(-dot(p,p))+.07*motes(p*11.+.07*t,.1));
    vec3 front = mix(bg,card,fillClock(edge));
    front += tint*(fillClock(colon)+.26*exp(-29.*abs(colon)))*(.32+level*.55)*param(4);
    front += .12*tint*exp(-18.*abs(edge))*(.2+bass+1.37*energy);
    float reflection = param(3)*exp(4.*(originalY+.38));
    vec3 result = mix(front,bg+front*reflection,mirror);
    float amp = p.x<0. ? ub.peaks.x : ub.peaks.y;
    float vu = clamp(1.+log(max(.00001,amp))*.14476,0.,1.);
    float u = abs(p.x)/(pitch*(six?1.4:.94));
    float blocks = step(.18,fract(u*round(param(5))))*step(u,1.);
    float light = (1.-smoothstep(.007,.012,abs(p.y+.32)))*blocks;
    return result+mix(tint,vec3(1.,.2,.08),smoothstep(.8,1.,u))*light*(.08+.92*step(u,vu));
}

vec3 echoTime(vec2 p) {
    vec3 result = tint*(.038*exp(-.3*dot(p,p))+.13*motes(11.*p+vec2(.17*t,.1*t),.083));
    vec2 q = (p+vec2(0.,.135))/(1.+.047*bass);
    float tilt = .5+.5*sin(.23*t);
    for(int i=12;i>=1;--i) {
        float z = float(i);
        if (z>round(param(2))) continue;
        float energy = react((z-.5)/max(1.,round(param(2))));
        vec2 d = clockRotate(z*param(6)*cos(.15*t))*
            (q-param(3)*vec2(.11*(tilt-.5),.124)*(z+.55*energy))/pow(param(4),z);
        vec3 color = palette(z*.054+t*.019);
        result += color*pow(param(5),z)*face(d)*(.63+mid*.46+.59*energy);
    }
    float front = face(q);
    float halo = haze(q,.024)+haze(q,.07)*.37;
    vec3 metal = mix(tint,vec3(1.),.53+.28*sin(12.*q.y));
    result = mix(result,metal,front);
    result += (.17+.18*level+.14*react(faceUV(q).x))*tint*param(1)*halo;
    if(q.y<-.39) result += tint*face(vec2(q.x,-.78-q.y+.009*sin(q.x*40.+t)))*
                                    .31*exp(5.*(q.y+.39));
    return result;
}

vec3 timeSlip(vec2 p) {
    float orbit = sin(t*param(6)*.55);
    vec2 q = (p-vec2(orbit*.096,.065))/max(.02,param(4)/39.6);
    q.x *= 1.+.035*orbit;
    float bone = fossil(q);
    vec3 bg = vec3(.018,.017,.024);
    float beam = .075+.115*max(0.,p.y);
    for(int i=-1;i<=1;++i) {
        float x = float(i);
        float dx = abs(p.x-x*(.46+.45*p.y)-orbit*.15);
        beam += .24*exp(-dx*dx/(.014+.069*max(0.,1.-p.y)));
    }
    vec3 spot = tint*(param(5)/50000.)*beam*(.7+.29*mid);
    float glints = motes(19.*p+vec2(-.083*t,.18*t),.053);
    bg += spot*(.8+.75*glints);
    vec3 ivory = mix(vec3(.98,.91,.72),tint,.51)*(.48+.42*beam+.16*level);
    float energy = react((q.x+1.44)/2.53);
    bg += tint*exp(-46.*abs(bone))*(.055+.14*high+.47*energy);
    ivory += tint*.15*energy;
    bg = mix(bg,ivory,fillClock(bone));
    float scale = .52+.31*log(1.+param(3));
    vec2 sign = (p-vec2(param(1)*.0025,-.695+param(2)*.004))/scale;
    float reflected = step(sign.y,-.39);
    if(reflected>.5) sign.y = -.78-sign.y+.008*sin(p.x*19.+t);
    float x = abs(sign.x);
    float colon = 1.-smoothstep(.042,.073,param(0)>.5?abs(x-.5):x);
    vec3 lamp = mix(.72+.28*tint,palette(.14),colon);
    vec3 digits = lamp*face(sign)*(1.+colon*(bass+high)) + tint*haze(sign,.036)*(.17+level*.19);
    return bg + digits*mix(1.,.18,reflected);
}

vec3 timeBalls(vec2 p) {
    float size = round(param(2));
    vec2 pos = p*size;
    float field = 0.;
    vec2 slope = vec2(0.);
    float velocity = 0.;
    for(int i=-1;i<=1;++i) for(int j=-1;j<=1;++j) {
        vec2 id = floor(pos)+vec2(i,j);
        vec2 rest = (id+.5)/size;
        float alive = face(rest);
        float seed = clockRand(id)*TAU;
        vec2 drift = vec2(cos(t*1.43+seed),sin(t*1.6-seed));
        vec2 delta = pos-(id+.5)-(.13+.17*level+beat*param(6)*.48)*drift;
        float weight = alive*exp(-dot(delta,delta)*(6.-param(3)*2.8));
        field += weight;
        slope += delta*weight;
        velocity += weight*drift.y;
    }
    float energy = react(faceUV(p).x);
    float threshold = .79-.61*param(1)-.076*energy;
    float mask = smoothstep(threshold-.054,threshold+.054,field);
    vec3 normal = normalize(vec3(slope,max(.038,field-.26)*.57));
    float sun = max(0.,dot(normal,normalize(vec3(-.43,.58,.69))));
    float edge = pow(max(0.,1.-normal.z),2.);
    vec3 metal = mix(tint,palette(velocity*.32*param(4)+param(5)*t*.16),max(param(4),param(5)));
    vec3 shaded = metal*(.2+.76*sun+(.48+.51*energy)*edge)+vec3(pow(sun,18.)+.17*edge);
    vec3 bg = (.016+.045*exp(-dot(p,p)))*tint;
    bg += metal*face(p)*(.08+.14*param(3));
    return mix(bg,shaded,mask)+metal*(.14+high*.12)*field;
}

float clockLevel(float x) {
    return clamp(1.+log(max(.00001,x))*.144765,0.,1.);
}
vec3 broadcast(vec2 p) {
    p /= param(1);
    float radius = length(p);
    float angle = fract(atan(p.x,p.y)/TAU+1.);
    float segments = 60.*angle;
    float dots = abs(fract(segments+.5)-.5);
    float seconds = ub.clockTime.z;
    float ring = param(2)/750.;
    float leds = length(vec2(dots*.1,radius-ring*.86))-.016;
    float index = mod(round(segments),60.);
    float lit = step(index,seconds);
    float split = param(4)>.5 ? 2.*abs(angle-.5) : angle;
    float energy = param(4)>.5 ? clockLevel(p.x<0.?ub.peaks.x:ub.peaks.y) : level;
    float outer = max(abs(radius-ring)-.027,(abs(fract(angle*144.)-.5)-.39)*.043);
    vec3 neon = mix(tint,palette(split*.7+t*param(5)),min(1.,param(5)*3.));
    float vu = .14+.86*step(split,energy);
    vec3 result = vec3(.009,.014,.023)+tint*.034*exp(-dot(p,p));
    result += neon*vu*(fillClock(outer)+param(3)*.37*exp(-56.*abs(outer)));
    float dotGlow = fillClock(leds)+param(3)*.47*exp(-59.*abs(leds));
    result += tint*dotGlow*(.08+.92*lit+.53*step(abs(index-seconds),.1));
    float tick = max(dots*.068-.008,abs(radius-ring*.76)-.025);
    result += tint*step(mod(index,5.),.15)*fillClock(tick)*.78;
    // Short mirrored bars surround the central LED time display.
    vec2 q = p*(.85/ring);
    float u = q.x+.5;
    float bar = react((floor(u*48.)+.5)/48.);
    if(abs(q.x)<.48) {
        float h = abs(q.y)-.194;
        result += neon*step(.19,fract(48.*u))*step(.17,fract(h*70.))*
            step(0.,h)*step(h,.26*bar)*param(6);
    }
    vec2 panel = q*116.;
    float d = length(fract(panel)-.5);
    float dotMask = mix(.71,1.-smoothstep(.32,.5,d),smoothstep(320.,720.,resolution.y));
    float digit = face((floor(panel)+.5)*2.59/116.);
    result += tint*digit*(dotMask*(.98+.31*level)+param(3)*.29);
    return result;
}

// Rounded strokes for the numbers printed on the analogue dial.
float clockNumber(vec2 p, int n) {
    float d;
    if(n==0) d = abs(length(vec2(p.x,max(abs(p.y)-.34,0.)))-.41);
    else if(n==1) {
        d = min(segment(p,vec2(.065,.73),vec2(.065,-.76)),
                segment(p,vec2(-.22,.53),vec2(.065,.73)));
    } else if(n==2) {
        float arc = abs(length(p-vec2(0.,.34))-.403);
        d = max(arc,min(.34-p.y,max(-p.x,.08-p.y)));
        d = min(d,segment(p,vec2(.307,.08),vec2(-.41,-.735)));
        d = min(d,segment(p,vec2(-.41,-.735),vec2(.41,-.735)));
    } else if(n==3) {
        vec2 q = vec2(p.x+.027,abs(p.y)-.375);
        d = max(abs(length(q)-.375),min(-q.x,-q.y));
        d = min(d,segment(p,vec2(-.16,0.),vec2(.04,0.)));
    } else if(n==4) {
        d = min(segment(p,vec2(.18,.744),vec2(-.468,-.275)),
                segment(p,vec2(.18,.744),vec2(.18,-.75)));
        d = min(d,segment(p,vec2(-.468,-.275),vec2(.465,-.275)));
    } else if(n==5) {
        d = min(segment(p,vec2(-.32,.74),vec2(.35,.74)),
                segment(p,vec2(-.32,.74),vec2(-.398,-.04)));
        d = min(d,max(abs(length(p-vec2(-.017,-.303))-.446),min(-p.x,-p.y-.09)));
    } else if(n==6||n==9) {
        if(n==9) p = -p;
        d = abs(length(p-vec2(0.,-.31))-.44);
        d = min(d,segment(p,vec2(-.38,-.09),vec2(.15,.747)));
    } else if(n==7) {
        d = min(segment(p,vec2(-.407,.75),vec2(.41,.75)),
                segment(p,vec2(.41,.75),vec2(-.199,-.762)));
    } else {
        d = min(abs(length(p-vec2(0.,.394))-.35),abs(length(p-vec2(0.,-.355))-.405));
    }
    return d-.085;
}
vec2 clockDirection(float unit) {
    return vec2(sin(TAU*unit),cos(TAU*unit));
}
vec3 braun(vec2 p) {
    bool desk = param(0)>.5;
    float dark = step(.5,param(1));
    float radius = length(p);
    float angle = fract(atan(p.x,p.y)/TAU+1.);
    float light = dot(clockDirection(param(4)/360.),p);
    vec3 wall = mix(vec3(.66,.68,.72),vec3(.032,.037,.059),dark);
    vec3 paper = mix(vec3(.965,.957,.927),vec3(.093,.101,.127),dark);
    vec3 ink = mix(vec3(.07,.072,.086),vec3(.93,.938,.95),dark);
    float shell = desk ? clockBox(p,vec2(.89),.108) : radius-.9;
    vec3 bg = wall*(.83+.09*light);
    bg *= 1.-.42*exp(-11.*max(0.,shell+.051*light));
    vec3 rim = mix(paper*.69,paper*.99+.19,clamp(.52-.54*light,0.,1.));
    bg = mix(bg,rim,fillClock(shell));
    bg = mix(bg,paper*(1.-.19*exp(-39.*abs(shell+.046))),fillClock(shell+.046));

    float u = p.x+.5;
    float spectrum = react((floor(u*46.)+.5)/46.);
    float bars = step(.24,fract(u*46.))*step(.25,fract(p.y*48.));
    if(abs(p.x)<.5 && abs(p.y)<.35*spectrum)
        bg += tint*bars*.52*param(6);
    float ticks = angle*60.;
    float minute = round(ticks);
    bool big = mod(minute,5.)==0.;
    float delta = abs(ticks-minute)*.08;
    float mark = max(delta-(big?.009:.0033),abs(radius-(big?.739:.764))-(big?.052:.026));
    bg = mix(bg,ink,fillClock(mark));
    int hour = int(mod(round(angle*12.)+11.,12.))+1;
    if(param(3)>.5 && radius>.44 && radius<.69) {
        vec2 number = (p-clockDirection(float(hour)/12.)*.586)/.077;
        float glyph;
        if(hour>=10)
            glyph = min(clockNumber(number+vec2(.47,0.),1), clockNumber(number-vec2(.39,0.),hour-10));
        else glyph = clockNumber(number,hour);
        bg = mix(bg,ink,fillClock(glyph));
    }
    float vu = clockLevel(p.x<0.?ub.peaks.x:ub.peaks.y);
    float arc = max(abs(radius-.82)-.009,delta-.029);
    float amount = step(abs(angle-.5)*2.,vu);
    bg = mix(bg,tint,param(7)*(.12+.88*amount)*fillClock(arc));
    float sub = ub.clockTime.w;
    if(param(2)>=.5 && param(2)<1.5) sub=0.;
    else if(param(2)>=1.5 && param(2)<2.5) sub=floor(sub*2.)*.5;
    else if(param(2)>=2.5) sub=floor(sub*16.)/16.;
    float s = (ub.clockTime.z+sub)/60.;
    float m = (ub.clockTime.y+s)/60.;
    float h = (ub.clockTime.x+m)/12.;
    vec2 hourHand=clockDirection(h),minuteHand=clockDirection(m),secondHand=clockDirection(s);
    float hands = min(segment(p,-.087*hourHand,.422*hourHand)-.025,
                      segment(p,-.115*minuteHand,.724*minuteHand)-.016);
    float second = segment(p,-.197*secondHand,.76*secondHand)-.007;
    bg *= 1.-.21*exp(-95.*abs(hands));
    bg = mix(bg,ink,fillClock(hands));
    bg = mix(bg,tint,max(fillClock(second),fillClock(radius-.043)));
    bg += param(5)*.071*exp(-35.*pow(abs(light+.29),2.))*fillClock(shell+.042);
    return bg;
}

vec3 scene(vec2 p,vec2 uv,int id) {
    float aspect = resolution.x/resolution.y;
    p /= min(1.,aspect/(id>=9?1.:1.62));
    if(id==0) return waterBeads(p);
    if(id==1) return chronoDust(p);
    if(id==2) return fluidTime(p);
    if(id==3) return displaceTime(p);
    if(id==4) return daftTime(p);
    if(id==5) return flipClock(p);
    if(id==6) return echoTime(p);
    if(id==7) return timeSlip(p);
    if(id==8) return timeBalls(p);
    if(id==9) return broadcast(p);
    return braun(p);
}
