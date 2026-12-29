layout(std430,binding=1) readonly buffer Paint { Particle grains[]; };
layout(binding=2) uniform sampler2D lighting;
layout(binding=3) uniform sampler2D terrain;
layout(location=0) out vec2 local;
layout(location=1) out vec4 payload;
layout(location=2) out vec4 dye;
layout(location=3) out vec4 flake;
layout(location=4) out vec3 bokeh;
void main() {
    Particle g=grains[gl_InstanceIndex];
    const vec2 corner[6]=vec2[](vec2(-1,-1),vec2(1,-1),vec2(-1,1),
                                vec2(-1,1),vec2(1,-1),vec2(1,1));
    local=corner[gl_VertexIndex];
    vec2 v=g.motion.xy*vec2(16./9.,1.);
    float speed=length(v);
    vec2 axis=speed>.0001 ? v/speed : vec2(1.,0.);
    uint hash=uint(gl_InstanceIndex)*747796405u+2891336453u;
    uint word=((hash>>((hash>>28u)+4u))^hash)*277803737u;
    float noise=float((word>>22u)^word)*(1./4294967296.);
    // Deposit a soft streak at a fixed world scale. Light catches a much
    // smaller, sharply focused face, even when the streak is moving fast.
    float scale=(.78+.56*noise)*param(15);
    if (landscape()==4) scale*=.63+1.12*noise*noise;
    vec2 radius=scale*ub.material.z*vec2(.00124+min(speed*.016,.0045),.00124);
    float yaw=radians(param(10));
    float angle=dot(axis,vec2(cos(yaw),sin(yaw)));
    float facing=.5+.5*sin(g.motion.w*(2.6+noise*3.8)+noise*34.+angle*2.3);
    float flash=pow(facing,27.);
    float glint=.043+.085*angle*angle+.31*pow(facing,7.)+.79*flash;
    // Test the height of each grain before projecting it onto the river.
    // At the same pixel the lower current can still be entirely in shade.
    float barrier=textureLod(lighting,terrainUV(g.pos.xy),0.).r;
    float lit=mix(1.,smoothstep(-.012,.008,g.pos.z-barrier),param(9));
    // The lens pass blurs the ordinary flakes with their liquid sheet.
    // Only the brightest suspended reflections need a separate aperture
    // footprint. Keep the expensive four-output quads small at full blur.
    float energy=glint*g.pos.w*(.35+.65*lit);
    float highlight=smoothstep(.913,1.,noise)*smoothstep(.21,.68,energy);
    float visibleSpan=.70/(ub.view.y*min(1.,ub.view.x*(9./16.)));
    float blur=abs(defocusAt(g.pos.z))*visibleSpan*ub.material.z;
    float face=max(.85,scale*(1.22+.52*noise));
    float spread=highlight>0. ? min(blur,12.) : 0.;
    float disc=sqrt(face*face+spread*spread);
    vec2 quad=max(radius,vec2(disc));
    vec2 point=local*quad;
    vec2 offset=point.x*axis+point.y*vec2(-axis.y,axis.x);
    vec2 p=g.pos.xy+offset/ub.material.yz;
    local*=quad/radius;
    gl_Position=vec4(screenUV(p)*2.-1.,0.,1.);

    // A thin chip flashes along the current. Its shape and shear remain
    // attached to this particle as it tumbles, even at a frozen timestamp.
    float skew=fract(noise*37.57)-.5;
    vec2 chip=point/vec2(min(quad.x,face*(1.38+1.24*min(1.,speed*5.))),
                         min(quad.y,max(.89,face*.62)));
    chip.y+=skew*chip.x;
    float sharp=face*face/(face*face+.49*blur*blur);
    flake=vec4(chip,sharp,energy*(.32+.51*sharp));
    float fraction=face*face/(disc*disc);
    bokeh=vec3(point/disc,energy*highlight*4.6*fraction*(1.-fraction));
    payload=vec4(1.,g.pos.z,glint,lit)*g.pos.w;
    float bed=textureLod(terrain,terrainUV(g.pos.xy),0.).r;
    dye=vec4(g.paint.rgb,smoothstep(.055,.205,g.pos.z-bed));
}
