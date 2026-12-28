layout(location=0) in vec2 local;
layout(location=1) in vec4 payload;
layout(location=2) in vec4 dye;
layout(location=3) in vec4 flake;
layout(location=0) out vec4 fragment;
layout(location=1) out vec4 low;
layout(location=2) out vec4 high;
layout(location=3) out vec4 flecks;
void main() {
    float r2=dot(local,local);
    fragment=payload*max(0.,exp(-4.*r2)-.018);
    vec4 deposit=vec4(dye.rgb*fragment.r,fragment.g);
    high=deposit*dye.w;
    low=deposit-high;
    float d=dot(flake.xy,flake.xy);
    float focus=exp(-3.8*d)*(1.-flake.z);
    // As each face spreads out, conserve its light across the aperture.
    float halo=(1.-smoothstep(.78,1.,d))*flake.z*(1.-flake.z)*(.49+.28*d);
    // Small highlights ride individual flakes, including within dense films.
    fragment.b*=.21+1.8*focus;
    flecks=vec4(dye.rgb*halo,focus)*flake.w;
}
