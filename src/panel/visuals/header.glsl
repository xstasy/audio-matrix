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
    vec4 signalData[256]; // frequency, mono waveform, left, right
    vec4 clockTime; // hours, minutes, seconds, fractional second
    vec4 peaks;
    vec4 stereo[128];
} ub;
layout(binding=1) uniform sampler2D letters;
const float PI=3.141592653589793;
const float TAU=6.283185307179586;
float t,level,bass,mid,high,beat;
vec2 resolution;
vec3 tint;
float param(int i) { return ub.controls[i/4][i%4]; }
vec4 readSignal(float x) {
    float f=clamp(x,0.,1.)*255.;
    int k=int(f);
    return mix(ub.signalData[k],ub.signalData[min(k+1,255)],fract(f));
}
float spec(float x) { return readSignal(x).x; }
float wave(float x) { return readSignal(x).y; }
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
