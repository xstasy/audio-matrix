layout(location=0) in vec2 uv;
layout(location=0) out vec4 fragColor;
layout(binding=1) uniform sampler2D sensor;
layout(binding=2) uniform sampler2D suspended;
layout(binding=3) uniform sampler2D plumeBlur;

const mat2 rotate=mat2(-.737369,.67549,-.67549,-.737369);

// Integrate the aperture in linear light. A sample closer to the camera
// must cover this pixel with its own disk before it can obscure the bed.
// Focused detail stays on the original pixel grid, including at 4K.
vec3 develop(vec2 p,vec4 center) {
    float radius=min(abs(center.a),.013*ub.lens.w);
    if (radius<=.56) return center.rgb;
    vec2 pitch=1./ub.lens.zw;
    vec2 direction=vec2(.907,.421);
    float weight=1.;
    vec3 light=center.rgb*center.rgb;
    int count=radius<2.6 ? 12 : (radius<6. ? 26 : 52);
    for (int i=0;i<count;i++) {
        float r=radius*sqrt((float(i)+.5)/float(count));
        vec4 tap=textureLod(sensor,p+pitch*direction*r,0.);
        float cover=smoothstep(r-.9,r+.9,abs(tap.a));
        float nearer=smoothstep(.1,1.5,tap.a-center.a);
        float w=mix(1.,cover,nearer);
        light+=w*tap.rgb*tap.rgb;
        weight+=w;
        direction=rotate*direction;
    }
    return mix(center.rgb,sqrt(light/weight),smoothstep(.56,1.43,radius));
}
// Integrate premultiplied paint and coverage with the same aperture.
// The camera sees the sharp bed through gaps in a defocused plume.
vec4 developPlume(vec2 p) {
    vec4 paint=texture(suspended,p);
    float radius=min(texture(plumeBlur,p).r,.013*ub.lens.w);
    if (radius<=.56 || paint.a<.002) return paint;
    vec2 direction=vec2(.421,-.907);
    vec2 pitch=radius/ub.lens.zw;
    vec4 sum=paint;
    int count=radius<3. ? 10 : (radius<7. ? 20 : 40);
    for (int i=0;i<count;i++) {
        float r=sqrt((float(i)+.5)/float(count));
        sum+=textureLod(suspended,p+pitch*direction*r,0.);
        direction=rotate*direction;
    }
    return mix(paint,sum/float(count+1),smoothstep(.56,1.43,radius));
}
void main() {
    vec2 p=screenUV(uv);
    vec4 center=texture(sensor,p);
    vec4 plume=developPlume(p);
    vec3 col=(develop(p,center)*(1.-plume.a)+plume.rgb)*ub.view.z;
    vec3 top=max(col-.78,vec3(0.));
    col=min(col,vec3(.78))+.22*(1.-exp(-top/.22));
    fragColor=vec4(col,1.);
}
