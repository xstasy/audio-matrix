// The panel rasterizes editable lettering once. All motion is driven here
// from that mask, the current audio snapshot and the running scene clock.
float textRand(vec2 p) {
    vec3 r=fract(p.xyx*vec3(.1012,.1021,.1099));
    r+=dot(r,r.yzx+17.76);
    return fract((r.x+r.z)*r.y);
}
mat2 turnType(float a) {
    return mat2(cos(a),sin(a),-sin(a),cos(a));
}
vec2 typeUV(vec2 p) { return vec2(.34,-1.36)*p+.5; }
float word(vec2 p) { return lettering(typeUV(p)); }
float spread(vec2 p,float w) {
    vec2 r=vec2(w,0.);
    return (word(p+r)+word(p-r)+word(p+r.yx)+word(p-r.yx))*.25;
}
float textNoise(vec2 p) {
    vec2 i=floor(p),f=fract(p);
    vec2 q=f*f*(3.-2.*f);
    return mix(mix(textRand(i),textRand(i+vec2(1,0)),q.x),
               mix(textRand(i+vec2(0,1)),textRand(i+1.),q.x),q.y);
}

// Small 3 by 5 glyphs. The same cell layout is used in the captions and
// the tunnel so even the smallest characters keep distinct strokes.
float glyph(vec2 uv,int n,int mode) {
    if(mode==2) {
        vec2 v=uv*vec2(2.,3.);
        float d=length(fract(v)-.5);
        return (1.-smoothstep(.22,.37,d))*step(.33,textRand(floor(v)+float(n)));
    }
    if(mode==3) return step(.06,min(uv.x,uv.y))*step(.09,min(1.-uv.x,1.-uv.y))*
                    step(1.-(float(n)+1.)/16.,uv.y);
    const int codes[16]=int[16](31599,29850,29671,31207,18925,31183,31695,18727,
                                31727,31215,23530,15049,29263,27556,29391,4815);
    vec2 v=uv*vec2(4.,6.)-.5;
    ivec2 pos=ivec2(floor(v));
    if(pos.x<0 || pos.x>=3 || pos.y<0 || pos.y>=5) return 0.;
    int bit=pos.x+3*pos.y;
    float value=float((codes[mode==0?n%2:n] >> bit)&1);
    return value*(1.-smoothstep(.35,.53,length(fract(v)-.5)));
}
float codeField(vec2 p,int mode) {
    vec2 g=p*vec2(24.,-16.);
    float seed=textRand(vec2(floor(g.x),3.));
    g.y-=floor(t*(4.+9.*seed));
    vec2 id=floor(g);
    int symbol=int(textRand(id+floor(t*4.)) * 16.);
    return glyph(fract(g),symbol,mode)*(.32+.68*fract(id.y*.085+seed));
}

vec3 speech(vec2 p) {
    int style=int(round(param(0)));
    int reveal=int(round(param(1)));
    float speed=180./param(2);
    float phase=mod(t,speed+param(3))/speed;
    float progress=clamp(phase,0.,1.);
    vec2 q=(p-vec2(0.,param(4)))/param(5);
    q/=1.+.053*beat;
    float voice=react(typeUV(q).x);
    q.y-=param(7)*(.042+.15*mid+.052*voice)*sin(q.x*4.6+2.*t);
    if(reveal==4) q.y+=(1.-progress)*1.5;
    if(reveal==3) {
        float hash=textRand(vec2(floor(q.y*43.),floor(t*20.)));
        q.x+=(hash-.5)*.63*step(progress,typeUV(q).x+.11)*(1.-progress);
    }
    float x=typeUV(q).x;
    float frontier=reveal==2?floor(progress*16.)/16.:progress;
    float lit=step(x,frontier);
    float alpha=word(q);
    if((reveal==1 || reveal==2) && style!=13) alpha*=lit;
    float halo=spread(q,.026)*.5+spread(q,.064)*.24+spread(q,.112)*.12;
    if((reveal==1||reveal==2) && style!=13) halo*=lit;
    vec3 ink=tint;
    vec3 bg=vec3(.012,.014,.026)+.061*tint*exp(-dot(p,p));
    vec3 picture=palette(.15*p.x+.28*p.y+.073*t+.12*sin(p.x*4.+t+level));
    picture*=.5+.5*spec(.5+.31*p.x);
    if(style==1 || style==2) {
        float chars=codeField(q*2.5,style-1);
        ink*=.18+1.43*chars;
    }
    if(style==3) bg+=codeField(p,1)*tint*(.32+.44*level);
    if(style==4||style==7) {
        bg=style==4?tint:picture;
        ink=vec3(.024,.025,.046);
    }
    if(style==5) {bg=picture*.71;ink=vec3(.99);}
    if(style==6) ink=picture*1.36;
    if(style==8) {
        vec2 f=fract(q*vec2(98.,48.));
        ink*=.38+.62*step(.14,min(f.x,f.y));
    }
    if(style==9) {
        bg+=vec3(.55,.051,.15)*word(q+vec2(.035,.046));
        ink*=1.-.43*step(.72,length(fract(47.*q)-.5)*1.6);
    }
    if(style==10) alpha=clamp(2.5*abs(alpha-spread(q,.011)),0.,1.);
    if(style==11) bg=vec3(0.,1.,0.);
    if(style==12) bg=vec3(0.,.06,1.);
    if(style==13) ink=mix(vec3(.92),tint,lit);
    if(reveal==2 && progress<1.) {
        float cursor=step(abs(x-frontier),.004)*step(abs(q.y),.21);
        alpha=max(alpha,cursor);
    }
    return mix(bg,ink,alpha)+tint*halo*param(6)*(.65+.35*level+.76*voice);
}

vec3 typeStack(vec2 p) {
    int arrangement=int(round(param(0)));
    int count=int(round(param(1)));
    float spacing=param(2)*(.83+.72*bass);
    float twist=param(3)*(.82+.85*mid);
    vec3 col=vec3(.019,.015,.042)+tint*.055*exp(-dot(p,p));
    if(arrangement==4) {
        vec2 v=p*vec2(.81,.94)*float(count)*.23;
        float row=react(.5+.5*p.y);
        v.y+=twist*p.x;
        v.x+=floor(v.y)*.45+.09*t*spacing+.045*row;
        v.y+=.06*param(4)*sin(v.x*3.+t);
        vec2 q=(fract(v)-.5)*vec2(3.23,.86);
        col+=word(q)*mix(tint,palette(floor(v.y)*.127+.03*t),.62)*(1.+.4*row);
        if(param(5)>.5) col=mix(col,tint,word(p));
    } else {
        for(int i=19;i>=0;--i) {
            if(i>=count) continue;
            float k=float(i), z=k/float(count-1);
            bool fixedFace=i==0 && param(5)>.5;
            float layer=fixedFace?0.:react(z);
            vec2 q=p;
            if(!fixedFace) {
                float motion=t*.47+z*3.2;
                if(arrangement==0 || arrangement==6) {
                    q=turnType(z*twist*.41)*(q-vec2(.19*sin(t*.37)*z,(z-.28)*spacing))/
                        (.97-.23*z);
                } else if(arrangement==1) {
                    q.y+=.35;
                    q=turnType((z-.42)*twist*2.1)*q;
                    q.y-=.35+z*.33*spacing;
                } else if(arrangement==2) {
                    q=turnType(twist*k*.36+t*.2)*(q-.32*spacing*vec2(cos(motion),sin(motion)))/
                        (.91-.56*z);
                } else if(arrangement==3) {
                    q=turnType(TAU*k/float(count)+t*twist)*p;
                    q.y-=.38+.39*spacing;
                    q*=max(2.65,float(count)*.64);
                } else {
                    float a=textRand(vec2(k,1.))*TAU+t*.1;
                    vec2 delta=vec2(cos(a),sin(a));
                    q=turnType(twist*sin(a))*(p-spacing*z*delta);
                    q*=1.+z*.6;
                    if(abs(q.x-sin(k*8.3)*1.11)>.24) continue;
                }
                q.y+=.038*layer+param(4)*(.01+.047*high)*sin(9.*q.x+motion);
            }
            float mask=word(q);
            if(arrangement==6) {
                float field=length(q-vec2(.65+.24*cos(t),0.))-.57*param(6);
                mask=max(mask,1.-smoothstep(-.012,.012,field));
            }
            vec3 ink=i==0?tint:palette(.09+z*.59+.023*t);
            float bevel=word(q+vec2(.007,-.013));
            col=mix(col,ink*.28,bevel);
            col=mix(col,ink*(1.-.49*z)*(.97+.14*level+.43*layer),mask);
        }
    }
    vec2 dots=fract(p*82.)-.5;
    float printInk=.55*step(.2,length(dots))+.45*textRand(floor(p*470.));
    return col*(1.-param(7)*printInk);
}

vec3 dataTunnel(vec2 p) {
    float radius=max(length(p),.001);
    float angle=radius>.001?atan(p.y,p.x):0.;
    // Mirror the full spectrum around the tunnel. The two sides meet at
    // treble at the top and bass at the bottom, including the angular seam.
    float pitch=abs(.5-abs(angle)/PI);
    pitch=angle>0.?1.-pitch:pitch;
    float spoke=react(pitch);
    float audioWave=param(4)*(.115*bass+.074*beat+.048*spoke);
    float distanceAlong=-log(radius)*.53;
    float warp=audioWave*cos(round(param(5))*angle+4.*distanceAlong-t*2.9);
    float depth=distanceAlong+warp;
    vec3 ink=vec3(0.);
    int mode=int(round(param(0)));
    for(int i=0;i<2;++i) {
        float z=float(i);
        float layers=round(param(1))*(.57+.18*z);
        float ring=layers*(depth+.29*t*param(2))+.43*z;
        float index=floor(ring);
        // Attach a note to each travelling ring, independent of frame rate.
        float ringEnergy=react(abs(2.*fract(index/layers*.5)-1.));
        float roll=angle/TAU+param(3)*(.22*t+.026*index)+(.014*mid+.009*ringEnergy)*sin(index*.3+t);
        float around=roll*(mode==4?9.:round(4.51*layers));
        float rnd=textRand(vec2(floor(around),index));
        float rain=fract(textRand(vec2(floor(around),z))+.068*index-t*param(2)*.71);
        float intensity=mix(.55+.45*rnd,.035+1.3*pow(rain,4.),param(6));
        vec2 cell=fract(vec2(around,ring));
        float code;
        if(mode==4) code=lettering(vec2(1.-cell.x,cell.y));
        else if(mode==3) code=glyph(cell,int(15.*spoke),mode);
        else code=glyph(vec2(1.-cell.x,cell.y),int(rnd*16.),mode);
        float pulse=beat*exp(-4.*abs(fract(depth*2.-t*.8)-.5));
        vec3 hue=mix(tint,palette(.05*index+.07*t),.19+z*.09);
        if(max(tint.r,max(tint.g,tint.b))-min(tint.r,min(tint.g,tint.b))<.12) hue=tint;
        float rim=pow(abs(2.*cell.y-1.),18.);
        float glow=param(7)*((.27+.28*ringEnergy)*rim+.063*intensity+.27*code);
        ink+=(code+glow)*intensity*hue*(1.+.19*high+.46*spoke*spoke+.27*ringEnergy+pulse)*(1.-.62*z);
    }
    return vec3(.008,.004,.018)+ink*smoothstep(.04,.65,radius);
}

vec3 textParticles(vec2 p) {
    vec3 col=tint*.027*exp(-dot(p,p));
    float density=sqrt(param(2)*.19);
    float drift=param(5)/500.;
    float clock=t*param(1)*.00014;
    float cycle=param(7)*pow(.5+.5*sin(clock),3.);
    for(int i=0;i<4;++i) {
        float z=float(i)/3.;
        float grid=density*(1.28-.73*z);
        vec2 plane=p*(1.+param(0)*.004*z);
        vec2 id=floor(plane*grid);
        vec2 pt=fract(plane*grid)-.5;
        float n=textRand(id);
        float age=fract(n+clock*.34);
        float a=TAU*textRand(id+4.7);
        vec2 direction=vec2(cos(a),sin(a));
        pt+=.28*vec2(cos(a+clock),sin(a-clock));
        vec2 center=(id+.5)/grid;
        float energy=react(typeUV(center).x);
        vec2 scatter=direction*age*age*drift*(.073+(2.+level)*z)+vec2(0.,age*age*z*.29);
        vec2 rest=center*(1.+cycle*.17)+scatter+direction*(.013*beat+cycle*(.08+.32*z));
        float opacity=word(rest);
        float size=.0067*param(3)*(1.+beat*(param(6)-1.))*(1.+.85*energy);
        float dotLight=exp(-dot(pt,pt)/size);
        vec3 hue=mix(tint,palette(.09*center.x+.11*z+.021*t),.42);
        col+=hue*opacity*(dotLight+.08*param(4))*(1.36-.93*z)*(1.-age*age*.57);
    }
    return col+spread(p,.061)*tint*param(4)*.38*(1.-cycle);
}

vec3 textRays(vec2 p) {
    vec2 lamp=vec2(.75*sin(.51*t),.21*cos(.73*t));
    vec2 delta=lamp-p;
    float rayBand=react(abs(atan(delta.y,delta.x+.00001))/PI);
    vec2 ray=delta*param(2)*(.82+.32*level+.36*rayBand)/34.;
    float front=param(7)>.5?clamp(fract(t*.18)*1.82,0.,1.):1.;
    vec2 samplePoint=p+ray*textRand(floor(p*resolution.y));
    float intensity=1., shaft=0.;
    for(int i=0;i<34;++i) {
        samplePoint+=ray;
        shaft+=word(samplePoint)*step(typeUV(samplePoint).x,front)*intensity;
        intensity*=param(1);
    }
    float alpha=word(p)*step(typeUV(p).x,front);
    vec3 color=mix(tint,palette(p.x*param(5)*.41),.71);
    color=mix(vec3(.79),color,param(6));
    float glow=spread(p,.034)*.22*param(4)*step(typeUV(p).x,front);
    vec3 beams=color*(1.-exp(-shaft*param(3)*(.7+.4*bass+.75*rayBand)));
    return param(0)*(beams+alpha*(.61+.42*color)+glow*color)+vec3(.017,.008,.021);
}

vec3 textEffects(vec2 p) {
    int effect=int(round(param(0)));
    float clock=t*param(2);
    float band=react(effect==3 || effect==4 ? .5+.5*p.y : typeUV(p).x);
    float strength=param(1)*(.68+.51*level+.16*beat+.52*band);
    float phase=fract(clock/param(6));
    float visible=mix(1.,smoothstep(.0,.18,phase)*(1.-smoothstep(.79,1.,phase)),param(5));
    vec2 q=p/(.91+.09*visible+.031*bass);
    float n=textNoise(q*6.+vec2(0.,-2.2*clock));
    float block=textRand(vec2(floor(q.y*31.),floor(clock*13.)));
    vec3 color=tint;
    if(effect==0) q+=strength*.033*vec2(cos(q.y*11.+clock*2.),sin(q.x*8.+clock*4.));
    if(effect==1) q.y-=strength*(.072*sin(q.x*4.+clock*3.1)+.05*wave(typeUV(q).x));
    if(effect==2) q+=.13*strength*(n-.5);
    if(effect==3 || effect==4) q.x+=strength*(block-.5)*step(.67,block)*.47;
    if(effect==5) q.y-=n*n*strength*(.1+.08*high);
    int decor=int(round(param(3)));
    if(decor==1) color=mix(tint,palette(q.x*.24+t*.04),.86);
    if(decor==2) color*=.56+.44*step(.46,fract(q.y*93.));
    if(decor==3) color*=.41+.59*step(.4,fract(q.y*43.+abs(fract(q.x*19.)-.5)*2.));
    if(decor==4) color*=.41+.59*step(.4,fract((q.y+q.x)*64.));
    if(decor==5) color*=.58+.42*step(.25,length(fract(61.*q)-.5));
    int mode=int(round(param(7)));
    vec3 bg=vec3(.009,.011,.024);
    if(mode==1) bg+=tint*.096*exp(-dot(p,p));
    if(mode==2) bg+=tint*.041*step(.68,fract(p.y*94.));
    if(mode==3) bg+=palette(.1*t+p.y*.36)*.12;
    vec3 ink=word(q)*color;
    if(effect==4) {
        vec2 split=vec2(.038*strength*(.34+block),0.);
        ink+=vec3(1.,.03,.16)*word(q-split)*.64+vec3(.01,.53,.84)*word(q+split)*.77;
    }
    if(effect==5) {
        float flame=0.;
        for(int i=1;i<=8;++i) {
            float z=float(i)/8.;
            flame+=word(q-vec2((n-.5)*.13*z,z*strength*(.43*n+.15)))*(1.-z)*.24;
        }
        ink=ink*(.4+n)+vec3(1.,.23,.012)*flame*1.63;
    }
    float outline=abs(word(q)-spread(q,.012));
    return bg+visible*(ink+param(4)*outline*vec3(1.2+.62*band));
}

vec3 scene(vec2 p,vec2 uv,int id) {
    if(id!=2) p/=min(1.,resolution.x/resolution.y/1.58);
    if(id==0) return speech(p);
    if(id==1) return typeStack(p);
    if(id==2) return dataTunnel(p);
    if(id==3) return textParticles(p);
    if(id==4) return textRays(p);
    return textEffects(p);
}
