// Screen-space strokes and grids use physical pixels even in a detached view.
float trace(float d,float r) {
    float width=max(fwidth(d),.0001);
    return 1.-smoothstep(r,r+width,abs(d));
}
float grid(vec2 p,float spacing) {
    vec2 d=abs(fract(p*resolution.y*.5/spacing+.5)-.5)*spacing;
    return 1.-smoothstep(.12,1.1,min(d.x,d.y));
}
float db(float amplitude) { return 8.68589*log(max(amplitude,.000001)); }
vec3 backdrop(vec2 p) {
    return vec3(.01,.015,.033)+tint*.038*max(0.,1.-dot(p,p)*.52);
}

// The engine supplies log-spaced bands from 20 Hz through 20 kHz.
float binForHz(float hz) { return log(hz/20.)/6.907755; }
float scaledBin(float x, float lo,float hi,int scale) {
    x=clamp(x,0.,1.);
    if(scale==0) return mix(binForHz(lo),binForHz(hi),x);
    if(scale==1) return binForHz(exp(mix(log(lo+700.),log(hi+700.),x))-700.);
    if(scale==2) return binForHz(600.*sinh(mix(asinh(lo/600.),asinh(hi/600.),x)));
    return binForHz(mix(lo,hi,x));
}
vec3 gradient(int mode,float x,float h) {
    if(mode==0) return tint;
    if(mode==1) return mix(mix(vec3(.09,.94,.29),vec3(1.,.84,.05),smoothstep(.47,.8,h)),
                           vec3(1.,.08,.018),smoothstep(.79,.95,h));
    if(mode==2) return palette(.68*x+.12*h-.22);
    if(mode==3) return palette(x);
    if(mode==4) return mix(vec3(.77,.025,.05),vec3(1.,.82,.14),h*h);
    if(mode==5) return mix(vec3(.12,.32,.46),vec3(.92,.99,1.),h);
    if(mode==6) return mix(vec3(.008,.44,.075),vec3(.53,1.,.65),h);
    if(mode==7) return mix(vec3(.97,.24,.03),vec3(1.,.94,.55),h);
    return mix(tint,palette(.22*x-.13*h),.53);
}
float pastBin(float x,float age,int channel) {
    vec4 sampleData=texture(letters,vec2(signalUV(x),(.5+age*30.)/128.));
    return channel==0?sampleData.a:(channel==1?sampleData.r:sampleData.g);
}
float analyzerLevel(vec2 lr,int channel) {
    return channel==0?max(lr.x,lr.y):(channel==1?lr.x:lr.y);
}
// Assign each discrete FFT row to one bar. Keep its exact position for
// history and hold, including the highest row at the far edge of the plot.
float barPeak(float slot,float count,float lo,float hi,int scale,int channel,out float bin) {
    float last=bandCount()-1.;
    // Avoid round-trip error at the endpoints on Mel and Bark axes.
    float left=slot==0.?binForHz(lo):scaledBin(slot/count,lo,hi,scale);
    float right=slot==count-1.?binForHz(hi):scaledBin((slot+1.)/count,lo,hi,scale);
    int first=int(ceil(clamp(left,0.,1.)*last));
    int end=int(ceil(clamp(right,0.,1.)*last));
    if(slot==count-1.) end=int(floor(clamp(right,0.,1.)*last+.001))+1;
    int rows=end-first;
    if(rows<=0) {
        // A nonlinear axis can spread one row across several bars.
        bin=scaledBin((slot+.5)/count,lo,hi,scale);
        return analyzerLevel(bandsAt(bin).rg,channel);
    }
    // Very broad octave slices have bounded cost. Include both endpoints
    // and visit every row when there are at most 32 in the bar.
    int taps=min(rows,32);
    float stride=float(rows-1)/float(max(1,taps-1));
    int winner=first;
    float peak=-1.;
    for(int i=0;i<taps;++i) {
        int row=first+int(round(float(i)*stride));
        float value=analyzerLevel(texelFetch(spectrumData,ivec2(row,0),0).rg,channel);
        if(value>peak) { winner=row; peak=value; }
    }
    bin=float(winner)/last;
    return peak;
}
vec3 analyzer(vec2 p,vec2 uv) {
    int slicing=int(round(param(1))),style=int(round(param(2))),origin=int(round(param(3)));
    int mirror=int(round(param(4))),scale=int(round(param(12))),colors=int(round(param(13)));
    vec3 bg=backdrop(p);
    float refl=param(5);
    float x=origin<2?uv.x:1.-uv.y;
    float y=origin<2?1.-uv.y:uv.x;
    float pixels=origin<2?resolution.x:resolution.y;
    if(origin%2==1) y=1.-y;
    if(style==3 || style==4 || style==7) {
        vec2 q=p/min(1.,resolution.x/resolution.y);
        // Use the smallest inner circumference so bass pulses never change
        // the bar count. Orbit compresses the vertical axis in projection.
        pixels=PI*.26*min(resolution.x,resolution.y);
        if(style==4) {
            pixels/=1.52;
            q.y*=1.52;
            q*=1.-.22*q.y;
        }
        x=fract((length(q)>.0001?atan(q.x,q.y):0.)/TAU+.5+.04*t);
        y=(length(q)-.26-bass*.05)*1.46;
    } else {
        y=y*(1.+.64*refl)-.64*refl;
        if(any(lessThan(uv,vec2(0.))) || any(greaterThan(uv,vec2(1.)))) return bg;
    }
    int channel=mirror==2?(x<.5?1:2):0;
    if(mirror>0) x=abs(2.*x-1.);
    float lo=param(10),hi=param(11);
    bool line=slicing==6 || style==5 || style==6;
    float bin,value,count=1.;
    if(line) {
        bin=scaledBin(x,lo,hi,scale);
        value=analyzerLevel(bandsAt(bin).rg,channel);
    } else {
        const float slices[6]=float[6](0.,24.,12.,6.,3.,1.);
        // Reserve at least one illuminated physical pixel per bar after
        // spacing, accounting for the separate halves of mirrored plots.
        pixels*=ub.sceneInfo.y*(mirror>0?.5:1.);
        count=min(bandCount(),max(1.,floor(pixels*(1.-param(0)))));
        if(slicing>0) count=min(count,ceil(slices[slicing]*log2(hi/lo)));
        float slot=min(floor(x*count),count-1.);
        value=barPeak(slot,count,lo,hi,scale,channel,bin);
    }
    float smoothed=0.;
    for(int i=1;i<=4;++i) smoothed+=pastBin(bin,float(i)*.045,channel);
    // Normalized attack remains responsive when history has just started.
    float magnitude=mix(value,max(.69*value,.25*smoothed),param(15));
    vec3 color=gradient(colors,x,clamp(abs(y),0.,1.));
    float glow=param(14);
    float light;
    if(line) {
        if(style==5) bg+=grid(p,56.)*.12*tint;
        float delta=abs(y)-magnitude;
        light=trace(delta,.003)+.18*step(delta,0.)+glow*.7*exp(-48.*abs(delta));
        if(style==6) {
            for(int i=1;i<=9;++i) {
                float z=float(i)*.1;
                float bx=(x-.5)/(1.-.41*z)+.5;
                float old=pastBin(scaledBin(bx,lo,hi,scale),z*2.4,channel);
                float d=abs(y)-old*(1.-.59*z)-.41*z;
                bg+=palette(z*.48+x*.33)*trace(d,.002)*(.76-.56*z)*step(abs(bx-.5),.5)*step(.001,old);
            }
        }
    } else {
        // Fractional pixel coverage keeps subpixel gaps from dropping bars.
        float pitch=pixels/count;
        float gap=pitch*param(0);
        float edge=pitch*(.5-abs(fract(x*count)-.5));
        float bar=1.-clamp(.5*(gap+1.)-edge,0.,min(1.,gap));
        float led=style==1||style==7?step(.86*param(7),fract(abs(y)*round(param(6)))):1.;
        float lit=step(abs(y),magnitude)*step(.0001,magnitude);
        light=bar*led*lit*(style==2?.22+.83*magnitude:.86+.23*magnitude);
        light+=glow*exp(-abs(abs(y)-magnitude)*23.)*magnitude;
        if(style==2) light+=.62*lit*pow(sin(PI*fract(x*count)),4.);
    }
    // Sample the recent FFT history, then let older local peaks fall with gravity.
    if(param(8)>0. && y>magnitude) {
        float hold=param(8)*.001;
        float cap=magnitude;
        for(int i=1;i<=12;++i) {
            float age=float(i)*(hold+.63)/12.;
            float fall=max(0.,age-hold);
            cap=max(cap,pastBin(bin,age,channel)-param(9)*fall*fall);
        }
        float px=1./min(resolution.x,resolution.y);
        light+=(1.-smoothstep(.002,.002+px,abs(y-cap)))*step(.003,cap);
    }
    if(y<0.) light*=refl*exp(5.*y);
    return bg+light*color;
}

// .rg is a biased signed stereo waveform and .b is the spectrum. An empty
// row has alpha zero and contributes no trace, even during the first frame.
vec4 scopeSample(float x,float age,bool spectrum) {
    float samples=spectrum?bandCount():512.;
    float u=(.5+(samples-1.)*clamp(x,0.,1.))/float(textureSize(letters,0).x);
    vec4 s=texture(letters,vec2(u,(.5+age)/8.));
    s.rg=(s.rg*2.-1.)*s.a;
    return s;
}
vec4 scopeSample(float x,float age) { return scopeSample(x,age,false); }
float selectChannel(vec2 pair,int channel) {
    if(channel==1) return pair.x;
    if(channel==2) return pair.y;
    return (pair.x+pair.y)*.5;
}
float triggerOffset(int mode,int channel) {
    if(mode==0) return 0.;
    float signY=mode==2?-1.:1.;
    // Auto follows whichever crossing comes first.
    if(mode==3 && selectChannel(scopeSample(0.,0.).rg,channel)>0.) signY=-1.;
    float previous=signY*selectChannel(scopeSample(0.,0.).rg,channel);
    for(int i=1;i<=32;++i) {
        float x=float(i)/128.;
        float y=signY*selectChannel(scopeSample(x,0.).rg,channel);
        if(previous<0. && y>=0.) return x-y/max(.00001,y-previous)/128.;
        previous=y;
    }
    return 0.;
}
float scopeXY(vec2 p,bool delay,float gain,float windowSize,float thickness,float halo,float spread,float trails) {
    float result=0.;
    for(int row=0;row<2;++row) {
        if(row>0 && trails<=0.) break;
        float d=2.;
        vec2 last=vec2(0.);
        for(int i=0;i<=80;++i) {
            float x=float(i)*windowSize/80.;
            vec2 q=scopeSample(x,float(row)).rg;
            if(delay) q.y=scopeSample(fract(x+.071),float(row)).r;
            q*=gain;
            vec2 edge=q-last;
            float u=clamp(dot(p-last,edge)/max(dot(edge,edge),1.e-6),0.,1.);
            if(i>0) d=min(d,length(p-last-edge*u));
            last=q;
        }
        result+=(trace(d,thickness)+halo*exp(-d/spread))*(row==0?1.:.47*trails);
    }
    return result;
}
vec3 scope(vec2 p,vec2 uv,bool luminous) {
    int view=int(round(param(0))),channel=int(round(luminous?param(15):param(1)));
    float amplitude=luminous?param(1):param(5);
    float windowSize=luminous?param(2)/512.:1./param(4);
    float px=2./resolution.y;
    float thickness=.5*px*(luminous?param(10):param(8));
    float spread=max(px,luminous?.136*param(11):px*param(10));
    float halo=luminous?param(12):param(9);
    float persistence=luminous?param(4):param(11);
    int display=luminous?int(round(param(5))):0;
    float crt=luminous?param(6):0.;
    vec3 bg=backdrop(p);
    if(luminous && param(8)>.5) bg+=tint*grid(p,param(9))*.13;
    if(!luminous && param(2)>.5) bg+=tint*grid(p,resolution.y*.1)*param(3);
    if(view==0 && (luminous?param(8):param(2))>.5) {
        float divisions=luminous?param(9):resolution.y*.1;
        vec2 ticks=abs(fract(p*2.5*resolution.y/divisions+.5)-.5);
        float ruler=max(step(abs(p.x),.019)*step(ticks.y,.07),step(abs(p.y),.019)*step(ticks.x,.07));
        bg+=tint*(.17*ruler+.08*trace(min(abs(p.x),abs(p.y)),.0003));
    }
    if(luminous) {
        float noise=fract(52.982*fract(dot(gl_FragCoord.xy,vec2(.06711,.00584))+t*3.8));
        bg+=vec3(noise-.5)*param(7)*.24;
    }
    if(!luminous) p.y-=param(6);
    vec3 ink=vec3(0.);
    if(view==4 || view==6) {
        ink=tint*scopeXY(p,view==6,amplitude,min(1.,windowSize),thickness,halo,spread,persistence);
    } else {
        bool spectrum=view==2 || (view==3 && p.y<0.);
        bool polar=view==5;
        float u=polar?fract((length(p)>.0001?atan(p.y,p.x):0.)/TAU+.5):uv.x;
        if(!luminous) u+=param(7);
        if(view==3) p.y=mod(p.y,1.)*2.-1.;
        if(polar) p.y=(length(p)-.55)*2.;
        bool bands=display==2 && !spectrum && !polar;
        bool split=channel==3 && !bands && !polar;
        if(split) {
            channel=p.y>0.?1:2;
            p.y=mod(p.y,1.)*2.-1.;
        }
        float x=spectrum?u:fract(u*windowSize);
        if(!luminous && !spectrum) {
            float start=triggerOffset(int(round(param(15))),channel);
            x=fract(x+start);
        }
        if(!luminous && param(14)<.5) {
            float last=spectrum?bandCount()-1.:511.;
            x=round(x*last)/last;
        }
        float width=luminous?.01*param(3):0.;
        float hue=luminous?param(14):param(13);
        vec3 color=mix(tint,palette(hue*(u+(split&&channel==2?.55:0.)+(display==1?.16*t:0.))),min(1.,hue*6.));
        for(int i=0;i<8;++i) {
            if(i>0 && persistence<=0.) break;
            float age=float(i);
            vec4 s=scopeSample(x,age,spectrum);
            if(width>0.) {
                vec4 neighbors=.5*(scopeSample(x-.008,age,spectrum)+scopeSample(x+.008,age,spectrum));
                s=mix(s,neighbors,width*.71);
            }
            float weight=i==0?1.:.49*persistence*exp(-age*(1.18-persistence));
            float y=selectChannel(s.rg,channel)*amplitude;
            if(spectrum) {
                float v=s.b;
                if(i==0 && channel>0) v=readSignal(x)[channel+1];
                y=1.8*amplitude*v-.89;
            }
            if(display==3) y=y*(1.-age*.074)-age*.064;
            if(bands) {
                float lane=clamp(round(p.y*1.5),-1.,1.);
                float energy=lane>0.?high:(lane<0.?bass:mid);
                color=mix(tint,palette(hue*(lane+.25*u)),.77);
                y=.66*lane+y*(.19+.42*energy);
            }
            float delta=abs(p.y-y);
            float line=trace(delta,thickness)+halo*exp(-delta/spread);
            if(!luminous && param(12)>.5) {
                float zero=spectrum?-.89:0.;
                line+=.21*step((p.y-zero)*(p.y-y),0.);
            }
            ink+=s.a*line*weight*color;
        }
    }
    if(luminous) ink*=param(13);
    return (bg+ink)*(1.-crt*.4*(.5+.5*sin(gl_FragCoord.y*PI*.94)));
}

// 3 by 5 meter legends. Cells are aligned on an upright pixel grid even
// when horizontal meters are used. 10 is a minus, 11 and 12 label L and R.
float mark(vec2 q,int n) {
    const int masks[13]=int[13](31599,29850,29671,31207,18925,31183,31695,18727,31727,31215,
                                448,29257,23275);
    ivec2 cell=ivec2(floor(q+vec2(1.5,2.5)));
    if(cell.x<0 || cell.y<0 || cell.x>=3 || cell.y>=5) return 0.;
    return float((masks[clamp(n,0,12)] >> (cell.x+3*cell.y))&1);
}
float number(vec2 q,float v) {
    int digits=int(min(99.,round(abs(v))));
    float shape=mark(q-vec2(4,0),digits%10);
    if(digits>=10) shape+=mark(q,digits/10);
    if(v<-.5) shape+=mark(q+vec2(digits>=10?4.:0.,0),10);
    return shape;
}
vec3 heat(int style,float h) {
    if(style==0) return gradient(1,h,h);
    if(style==1) return mix(vec3(.02,.97,1.),vec3(.52,.09,.98),h);
    if(style==2) return mix(vec3(.97,.89,.07),vec3(1.,.08,.018),h);
    if(style==3) return mix(vec3(.02,.89,1.),vec3(.95,.19,.77),h)+pow(h,8.);
    if(style==4) return tint;
    return palette(h);
}
vec3 peakMeter(vec2 p,vec2 uv) {
    int style=int(round(param(0))),orientation=int(round(param(1)));
    bool horiz=orientation==0;
    vec2 dim=horiz?resolution:resolution.yx;
    vec2 pixel=(uv-.5)*resolution;
    vec2 q=horiz?pixel:vec2(-pixel.y,pixel.x);
    int side=q.y<0.?0:1;
    float width=min(param(2),dim.y*.32);
    float center=orientation==2?.28*dim.y:.5*(width+param(3));
    float across=abs(q.y)-center;
    float extent=dim.x*.37;
    float y=(q.x+extent)/(2.*extent);
    float lo=param(6),hi=param(7);
    float value=db(ub.peaks[side]);
    float held=db(ub.peaks[side+2]);
    float h=clamp((value-lo)/(hi-lo),0.,1.);
    float cap=(held-lo)/(hi-lo);
    vec3 bg=backdrop(p);
    float d=abs(across)-.5*width;
    float font=clamp(min(dim.x*.008,dim.y*.008),1.,4.);
    if(param(8)>.5) {
        float stepDb=dim.x>580.?6.:12.;
        float tick=stepDb*round(mix(lo,hi,y)/stepDb);
        float distanceDb=(mix(lo,hi,y)-tick)*dim.x*.74/(hi-lo);
        if(tick>=lo && tick<=hi) {
            float div=step(abs(distanceDb),.8)*step(2.,d)*step(d,6.);
            float offset=abs(q.y)-center-.5*width-font*4.8-5.;
            vec2 v=horiz?vec2(distanceDb,offset*sign(q.y)):vec2(offset*sign(q.y),-distanceDb);
            bg+=vec3(.48,.56,.66)*(div+number(v/font,tick));
        }
    }
    float sidePos=q.y-(side==0?-center:center);
    if(param(11)>.5) {
        vec2 v=horiz?vec2(q.x+dim.x*.43,sidePos):vec2(sidePos,dim.x*.43-q.x);
        bg+=tint*mark(v/(1.33*font),11+side);
    }
    if(param(10)>.5) {
        vec2 v=horiz?vec2(q.x-dim.x*.43,sidePos):vec2(sidePos,-q.x-dim.x*.43);
        if(value< -99.) bg+=vec3(.48)*(mark(v/font-vec2(2,0),10)+mark(v/font+vec2(2,0),10));
        else bg+=vec3(.88)*number(v/font,value);
    }
    if(y<0. || y>1.) return bg;
    float section=round(dim.x*.74/max(4.,.012*dim.x));
    float segment=1.;
    if(style==1) segment=step(.19,fract(y*section));
    if(style==2) {
        float pitch=dim.x*.74/section;
        vec2 cell=fract(vec2(y*section,across/pitch+.5))-.5;
        segment=1.-smoothstep(.26,.42,length(cell));
    }
    float lit=step(y,h)*step(.00001,h);
    vec3 color=heat(int(round(param(15))),y);
    float glow=param(14)*exp(-max(0.,d)*.16)*lit;
    bg+=glow*color*.27;
    if(d>0.) return bg;
    vec3 bar=color*(.057+.89*lit)*segment;
    if(param(12)>.5 && cap>=0. && abs(y-cap)*2.*extent<.5*param(13))
        bar=vec3(.96,.98,1.);
    if(param(9)>.5 && y>.968 && held>-.05) bar=vec3(1.,.05,.014);
    return bar+bg;
}
vec3 vuMeter(vec2 p) {
    float aspect=resolution.x/resolution.y;
    bool above=aspect<1.18;
    int side=(above?p.y<0.:p.x>0.)?1:0;
    vec2 q=above?(p-vec2(0.,side==0?.48:-.48))/min(aspect*.94,.76)
                :(p-vec2(side==0?-.49:.49,0.)*aspect)/min(aspect*.483,1.52);
    vec3 bg=backdrop(p);
    int style=int(round(param(0)));
    float roundness=style==1?.14:.058;
    vec2 corner=abs(q)-vec2(.944,.564)+roundness;
    float frame=length(max(corner,0.))+min(0.,max(corner.x,corner.y))-roundness;
    if(frame>.042) return bg;
    if(frame>0.) return mix(vec3(.045),vec3(.42),.45+.35*q.y+.18*cos(120.*frame));
    bool dark=style>=3 && style!=7;
    vec2 center=q+vec2(0.,.49);
    float a=length(center)>.0001?atan(center.x,center.y):0.;
    float r=length(center);
    float sweep=param(6);
    float ref=param(1);
    // Put the reference at 0 VU. Overshoot reserves space past the 0 mark.
    float margin=100./param(2);
    float value=clamp(1.+(db(ub.peaks[side])-ref)/30.,0.,1./margin)*margin;
    float held=clamp(1.+(db(ub.peaks[side+2])-ref)/30.,0.,1./margin)*margin;
    float needle=sweep*(2.*value-1.);
    float peak=sweep*(2.*held-1.);
    float scale=.5+.5*a/sweep;
    vec3 face=dark?vec3(.023,.031,.043)+tint*param(9)*.087: tint*param(9)*(.53+.64*exp(-.72*r*r));
    if(style==1) face*=.76+.15*q.y;
    if(style==2) face=mix(face,vec3(.977),.56);
    if(style==7) face+=.34*smoothstep(-.15,.2,q.y+.26*q.x);
    if(style==9) face+=palette(.18*q.x+.05)*.27;
    vec3 scaleInk=dark?tint:vec3(.08,.045,.035);
    vec3 hot=vec3(.94,.114,.046);
    vec3 markColor=scale>margin?hot:scaleInk;
    float div=round(param(7));
    if(abs(a)<=sweep) {
        float tick=step(abs(fract(scale*div+.5)-.5),.094);
        float stripe=trace(r-.828,.004);
        if(r>.83 && r<.921) stripe=max(stripe,tick);
        if(style==1 || style==8) stripe+=trace(r-.768,.011);
        if(style==5) stripe*=.55;
        face=mix(face,markColor,clamp(stripe,0.,1.));
        if(style==6 || style==8 || style==9) {
            float led=step(.12,fract(scale*div))*step(.64,r)*step(r,.732);
            face+=markColor*led*(scale<value?.89:.09);
        }
    }
    // Show the reference and intermediate scale marks in VU, allowing
    // enough space on little panels to retain a readable face.
    for(int i=0;i<=3;++i) {
        float label=-30.+10.*float(i);
        float theta=(2.*margin*float(i)/3.-1.)*sweep;
        vec2 offset=center-.986*vec2(sin(theta),cos(theta));
        face=mix(face,scaleInk,number(offset*vec2(1.,-1.)/.014,label));
    }
    face=mix(face,scaleInk,mark((q-vec2(-.735,-.36))*vec2(1.,-1.)/.027,11+side));
    if(param(3)>.5) {
        float led=length(q-vec2(.715,-.36));
        face=mix(face,hot*(held>=margin?.98:.26),1.-smoothstep(.035,.044,led));
        if(held>=margin) face+=hot*.56*exp(-28.*led);
    }
    if(param(10)>.5 && held>0. && r>.78 && r<.94)
        face=mix(face,hot,trace(a-peak,.01));
    if(style!=6 && r<.91) {
        float d=abs((a-needle)*r);
        if(style==4 || style==3) face+=tint*.8*exp(-33.*d);
        face=mix(face,dark?vec3(.98):vec3(.135,.052,.016),trace(d,param(8)));
    }
    if(r<.102) face=vec3(.043)+vec3(.27)*exp(-55.*abs(r-.073));
    return face;
}

vec3 timeline(vec2 p,vec2 uv) {
    vec3 bg=backdrop(p);
    float x=uv.x;
    if(x<0. || x>1.) return bg;
    vec3 lr=texture(letters,vec2(x,.5)).rgb;
    float y=p.y;
    float amp=lr.z;
    if(param(1)>.5) {
        amp=y>0.?lr.x:lr.y;
        y=mod(y,1.)*2.-1.;
    }
    float h=amp*param(4);
    int colors=int(round(param(3)));
    vec3 ink=tint;
    if(colors==1) ink=mix(tint,palette(param(6)*(lr.z+abs(y)*.51)),.82);
    if(colors==2) ink=palette(param(6)*(lr.x*.35+lr.y*.21+lr.z*.44+abs(y)));
    if(param(2)>.5) {
        float marker=abs(fract((1.-x)*param(0)+.5)-.5);
        bg+=vec3(.15)*step(marker,.61*param(0)/resolution.x);
    }
    float bar=step(param(5),fract(x*512.))*step(abs(y),h);
    float edge=trace(abs(y)-h,.001)*step(.001,h);
    return bg+tint*.49*trace(y,.002)+ink*(edge+bar*param(7)*(.61+.39*abs(y)));
}

vec3 spectrumColor(int mode,float h) {
    float k=h*h;
    vec3 value=tint;
    if(mode==0) value=vec3(.38*k,.93,.42*h);
    if(mode==1) value=palette(.77-h*.82);
    if(mode==2) value=vec3(1.8,.09+1.2*h,.66*k*k);
    if(mode==3) value=mix(mix(vec3(.46,.04,.52),vec3(.12,.85,.84),h*1.6),vec3(.99,.96,.14),smoothstep(.49,1.,h));
    if(mode==4) value=mix(vec3(.53,.07,1.),vec3(1.,.97,.21),h);
    if(mode==5) value=mix(vec3(.36,.06,.68),vec3(1.,.59,.47),h);
    if(mode==6) value=mix(vec3(.45,.03,.32),vec3(1.6,1.1,.08),h);
    if(mode==7) value=mix(vec3(.1,.37,.65),vec3(1.,.92,.29),h);
    if(mode==8) value=vec3(h,1.-h,1.);
    if(mode==9) value=mix(vec3(.47,.21,.97),vec3(.97,.23,.14),h)+.5*sin(PI*h);
    if(mode==10) value=vec3(k*k,1.,k*k);
    if(mode==11) value=vec3(.2*k,.32+.74*h,.69+.52*h);
    if(mode==12) value=mix(vec3(.82,.18,.89),vec3(1.4,.72,.06),h);
    return value*min(1.,1.23*h);
}
vec3 spectrum(vec2 p,vec2 uv) {
    vec3 bg=backdrop(p)*param(6);
    int mode=int(round(param(7))),channel=int(round(param(0)));
    float y=1.-uv.y;
    if(min(uv.x,y)<0. || max(uv.x,y)>1.) return bg;
    float bin=scaledBin(uv.x,20.,20000.,int(round(param(2))*3.));
    if(channel==3) {
        channel=y>.5?1:2;
        y=fract(2.*y);
    }
    if(mode!=1) {
        float age=y*4.2/param(3);
        float power=pastBin(bin,age,channel);
        float previous=pastBin(bin,age+.03333,channel);
        power=mix(power,.5*(power+previous),param(1));
        if(param(5)<.5) power=floor(power*12.)/12.;
        bg+=spectrumColor(int(round(param(4))),power);
    }
    bg+=tint*param(12)*grid(p,52.)*.32;
    if(mode!=0) {
        vec2 lr=readSignal(bin).zw;
        float amp=channel==0?max(lr.x,lr.y):lr[channel-1];
        amp=mix(amp,.5*(amp+pastBin(bin,.068,channel)),param(1));
        float height=mode==2?.26:.88;
        vec3 line=channel==2?palette(param(11)):tint;
        float d=y-.025-amp*height*param(10);
        float halo=trace(d,param(8)/resolution.y);
        bg+=line*(halo+param(9)*step(d,0.));
    }
    return bg;
}

vec3 scene(vec2 p,vec2 uv,int id) {
    if(id==0) return analyzer(p,uv);
    if(id==1) return scope(p,uv,true);
    if(id==2) return scope(p,uv,false);
    if(id==3) return peakMeter(p,uv);
    if(id==4) return vuMeter(p);
    if(id==5) return timeline(p,uv);
    return spectrum(p,uv);
}
