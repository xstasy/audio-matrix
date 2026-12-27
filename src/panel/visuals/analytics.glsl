float trace(float d,float r) {
    return 1.-smoothstep(r,r+max(.0015,fwidth(d)),abs(d));
}
float grid(vec2 p) {
    vec2 d=abs(fract(p*5.+.5)-.5);
    return 1.-smoothstep(0.,.014,min(d.x,d.y));
}
vec2 stereoWave(int n) { return (n%2==0)?ub.stereo[n/2].xy:ub.stereo[n/2].zw; }
vec3 scene(vec2 p,vec2 uv,int id) {
    vec3 bg=vec3(.013,.018,.037)+tint*.03*max(0.,1.-dot(p,p)*.62);
    float x=uv.x;
    if(id==0){
        float count=round(param(0));
        bool radial=param(5)>.5;
        if(radial) x=fract(atan(p.x,p.y)/TAU+.5+.04*t);
        if(param(4)>.5) x=abs(2.*x-1.);
        float y=radial ? (length(p)-.28-bass*.04)*1.6 : (1.-uv.y)*(1.+.6*param(3))-.6*param(3);
        float v=spec((floor(x*count)+.5)/count);
        float bar=step(param(1)*.5,min(fract(count*x),1.-fract(count*x)));
        float led=param(2)>1.?step(.19,fract(abs(y)*param(2))):1.;
        float lum=(bar*led*step(abs(y),v)+param(7)*exp(-abs(abs(y)-v)*25.)*v);
        if(y<0.)lum*=param(3)*exp(y*6.);
        return bg+mix(tint,palette((x-.5)*param(6)+.18*abs(y)),.76)*lum*(.74+v*.52);
    }
    if(id==1){
        vec3 glow=vec3(0.);
        for(int i=-1;i<2;++i){
            float fi=float(i);
            float v=wave(x+fi*.002)*param(0)+fi*param(3);
            float d=abs(p.y-v);
            vec3 ink=mix(tint,palette((x+.21*fi)*param(4)),.7);
            glow+=(ink*trace(d,param(1))+ink*exp(-d*14.)*param(2)*.57)*(i==0?1.:.47);
        }
        return bg+glow*(1.-param(5)*.52*(.5+.5*sin(p.y*resolution.y*1.3)));
    }
    if(id==2){
        vec3 ink=mix(tint,palette(x*param(5)),min(1.,param(5)*7.));
        bg+=grid(p)*param(2)*tint*.34;
        if(param(4)>.5){
            float d=2.;
            vec2 a=vec2(0.);
            for(int i=0;i<80;++i){
                vec2 b=stereoWave(i*3)*param(0);
                vec2 ab=b-a;
                if(i>0)d=min(d,length(p-a-ab*clamp(dot(p-a,ab)/max(dot(ab,ab),1.e-6),0.,1.)));
                a=b;
            }
            return bg+ink*(trace(d,param(1))+.32*exp(-28.*d));
        }
        vec2 lr=stereoWave(int(clamp(x,0.,1.)*255.));
        float l=param(3)>.001?lr.x:wave(x),r=lr.y;
        float v=mix(l*param(0),spec(x)*1.52-.72,param(6));
        float d=abs(p.y-v-param(3));
        if(param(3)>.001) d=min(d,abs(p.y-mix(r*param(0),readSignal(x).w*1.52-.72,param(6))+param(3)));
        return bg+ink*(trace(d,param(1))+.26*exp(-65.*d));
    }
    if(id==3){
        // The peak values are carried separately from logarithmic spectra.
        float amp=p.x<0.?ub.peaks.x:ub.peaks.y;
        float y=(p.y+.81)/1.62;
        float d=abs(abs(p.x)-param(1)*.64)-param(1)*.5;
        if(y<0.||y>1.)return bg;
        vec3 color=mix(tint,vec3(1.,.18,.06),smoothstep(param(2),1.,y));
        float lit=step(y,1.+log(max(.0001,amp))/6.907755);
        return bg+color*(step(d,0.)*step(.14,fract(y*param(0)))*(.075+.91*lit)+lit*param(3)*.21*exp(-20.*max(0.,d)));
    }
    if(id==4){
        float aspect=resolution.x/resolution.y;
        vec2 q=vec2(abs(p.x)-aspect*.49,p.y)/min(aspect*.45,.94);
        if(p.x<0.)q.x=-q.x;
        vec2 edge=abs(q)-vec2(.89,.54);
        float panel=1.-smoothstep(.04,.05,length(max(edge,0.)));
        q.y+=.53;
        float a=atan(q.x,q.y),r=length(q);
        float angle=param(0);
        float value=p.x<0.?ub.peaks.x:ub.peaks.y;
        float needle=angle*(2.*clamp(1.+log(max(.0001,value))/4.4,0.,1.)-1.);
        vec3 face=tint*param(3)*(.41+.61*exp(-.72*r*r));
        vec3 mark=a>angle*.56?vec3(.86,.12,.03):vec3(.05);
        if(abs(a)<angle && r>.81 && r<.96) face=mix(face,mark,max(trace(r-.855,.004),step(.8,fract((a/angle+.999)*param(1)*.5))));
        if(r<.91)face=mix(face,vec3(.12,.04,.03),max(trace((a-needle)*r,param(2)),step(r,.13)));
        return mix(bg,face,panel);
    }
    if(id==5){
        float a=lettering(vec2(x,.5))*param(1);
        float bar=step(param(2),fract(x*512.))*step(abs(p.y),a);
        return bg+bar*palette(param(3)*(x-.5))*(1.-.5*abs(p.y))+.3*tint*trace(p.y,.001);
    }
    vec2 lr=readSignal(x).zw*param(2)*1.72-.82;
    vec2 delta=vec2(p.y)-lr;
    return bg+param(4)*grid(p)*.24+tint*(trace(delta.x,param(0))+.45*param(1)*step(delta.x,0.))+
        palette(param(3))*(trace(delta.y,param(0))+.45*param(1)*step(delta.y,0.));
}
