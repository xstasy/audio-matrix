#version 440

layout(location=0) in vec2 vUv;
layout(location=0) out vec4 fragColor;
layout(std140,binding=0) uniform Block {
    mat4 matrix;
    vec4 viewport; // opacity, time, physical width and height
    vec4 audio;    // level, bass, mid, high
    vec4 base;     // RGB, beat
    vec4 sceneInfo; // effect index, zoom, brightness, hue
    vec4 controls[4];
    vec4 clockTime; // hours, minutes, seconds, fractional second
    vec4 peaks;
    vec4 waveform[128];
} ub;
layout(binding=1) uniform sampler2D letters;
layout(binding=2) uniform sampler2D spectrumData; // left, right, artistic response
const float PI=3.141592653589793;
const float TAU=6.283185307179586;
float t,level,bass,mid,high,beat;
vec2 resolution;
vec3 tint;
float param(int i) { return ub.controls[i/4][i%4]; }
float bandCount() { return float(textureSize(spectrumData,0).x); }
float signalUV(float x) { return (.5+clamp(x,0.,1.)*(bandCount()-1.))/bandCount(); }
vec3 bandsAt(float x) { return textureLod(spectrumData,vec2(signalUV(x),.5),0.).rgb; }
float react(float x) { return bandsAt(x).b; }
float spec(float x) {
    vec2 lr=bandsAt(x).rg;
    return max(lr.x,lr.y);
}
float wave(float x) {
    float f=clamp(x,0.,1.)*511.;
    int k=int(f);
    int n=min(k+1,511);
    return mix(ub.waveform[k/4][k%4],ub.waveform[n/4][n%4],fract(f));
}
vec4 readSignal(float x) {
    vec2 lr=bandsAt(x).rg;
    return vec4(max(lr.x,lr.y),wave(x),lr);
}
vec3 palette(float x) {
    return .52+.48*cos(TAU*(ub.sceneInfo.w+x+vec3(0.,-.333333,.333333)));
}
float lettering(vec2 uv) {
    vec2 clip=abs(uv-.5);
    return texture(letters,clamp(uv,0.,1.)).a*step(max(clip.x,clip.y),.5);
}
float history(vec2 uv) {
    return texture(letters,clamp(uv,0.,1.)).a;
}
