// A variable named `length`, then a call of length(): hidden or not?
in vec2 vUV;
out vec4 fColor;
void main()
{
    float length = 2.0;
    float l = length(vUV);
    fColor = vec4(l, length, 0.0, 1.0);
}
