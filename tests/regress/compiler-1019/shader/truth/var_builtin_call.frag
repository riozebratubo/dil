// A variable named `step`, and a call of a DIFFERENT built-in afterwards.
in vec2 vUV;
out vec4 fColor;
void main()
{
    vec2 step = vUV;
    float s = smoothstep(0.0, 1.0, step.x);
    float l = length(step);
    fColor = vec4(s, l, 0.0, 1.0);
}
