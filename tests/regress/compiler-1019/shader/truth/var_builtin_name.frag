// Variables named after built-in functions, no call of those functions.
in vec2 vUV;
out vec4 fColor;
void main()
{
    vec2 step = vUV * 0.5;
    float length = 2.0;
    float mix = 0.5;
    fColor = vec4(step, length, mix);
}
