// A local variable with a user function's name, initialised by calling it.
in vec2 vUV;
out vec4 fColor;
float noise(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
void main()
{
    float noise = noise(vUV);
    fColor = vec4(noise);
}
