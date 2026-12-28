layout(std430,binding=1) readonly buffer Paint { Particle grains[]; };
layout(binding=2) uniform sampler2D lighting;
layout(binding=3) uniform sampler2D terrain;
layout(location=0) out vec2 local;
layout(location=1) out vec4 payload;
layout(location=2) out vec4 dye;
layout(location=3) out vec4 flake;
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
    vec2 radius=scale*ub.material.z*vec2(.00124+min(speed*.016,.0045),.00124);
    // A flake high above a focused river has its own circle of confusion.
    // Convert the lens radius from frame units to pigment texels. Keep the
    // liquid deposit independent of the lens so focus never alters the flow.
    float visibleSpan=.70/(ub.view.y*min(1.,ub.view.x*(9./16.)));
    float blur=min(.0075,abs(defocusAt(g.pos.z))*visibleSpan)*ub.material.z;
    float face=max(.85,scale*(1.22+.52*noise));
    float disc=sqrt(face*face+blur*blur);
    float defocus=blur*blur/(disc*disc);
    vec2 quad=max(radius,vec2(disc));
    vec2 offset=local.x*quad.x*axis+local.y*quad.y*vec2(-axis.y,axis.x);
    vec2 p=g.pos.xy+offset/ub.material.yz;
    local*=quad/radius;
    gl_Position=vec4(screenUV(p)*2.-1.,0.,1.);
    float yaw=radians(param(10));
    float angle=dot(axis,vec2(cos(yaw),sin(yaw)));
    float sparkle=sin(g.motion.w*(3.+noise*5.)+noise*34.+angle*3.);
    float glint=.046+.078*angle*angle+1.08*pow(.5+.5*sparkle,26.);
    // Test the height of each grain before projecting it onto the river.
    // At the same pixel the lower current can still be entirely in shade.
    float barrier=textureLod(lighting,terrainUV(g.pos.xy),0.).r;
    float lit=mix(1.,smoothstep(-.012,.008,g.pos.z-barrier),param(9));
    vec2 shape=mix(vec2(.84,1.28),vec2(1.),defocus);
    float catchLight=.7+5.8*smoothstep(.92,1.,noise)*defocus;
    flake=vec4(local*radius*shape/disc,defocus,glint*g.pos.w*(.35+.65*lit)*catchLight);
    payload=vec4(1.,g.pos.z,glint,lit)*g.pos.w;
    float bed=textureLod(terrain,terrainUV(g.pos.xy),0.).r;
    dye=vec4(g.paint.rgb,smoothstep(.055,.205,g.pos.z-bed));
}
