// The geometry and the source for the paint use the same winding thalweg.
// Positions use the terrain texture, distances use the height of the terrain.
float riverY(float x) {
    float phase = (param(8) - 42.) * 1.731;
    if (landscape()==2) return .51-.34*(x-.5)+.065*sin(x*8.+phase);
    if (landscape()==4) return .49+.105*sin(x*8.+phase);
    return .53 - .85 * (x - .5) - .042 * sin(18.85 * (x - .485))
           + .045 * sin(phase) * sin(9. * (x - .48) + phase);
}
float riverSlope(float x) {
    float phase = (param(8) - 42.) * 1.731;
    if (landscape()==2) return (-.34+.52*cos(x*8.+phase))*(9./16.);
    if (landscape()==4) return .84*cos(x*8.+phase)*(9./16.);
    return (.045 * 9. * sin(phase) * cos(9. * (x - .48) + phase)
            - .85 - .042 * 18.85 * cos(18.85 * (x - .485))) * (9./16.);
}
// Tributaries converge on a shifting junction as the river runs left.
float deltaY(float x) {
    float phase=(param(8)-42.)*1.731;
    float junction=.478+.075*sin(phase);
    return riverY(junction)+.54*(x-junction)+.062*sin(16.*(x-junction));
}
float deltaSlope(float x) {
    float junction=.478+.075*sin((param(8)-42.)*1.731);
    return (.54+.992*cos(16.*(x-junction)))*(9./16.);
}
vec2 riverIsland(vec2 uv) {
    vec2 d = (uv - vec2(.505,.593)) * vec2(16./9.,1.);
    return mat2(.8762,.4819,-.4819,.8762) * d / vec2(.122,.038);
}
