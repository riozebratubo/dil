// Does GLSL let the loop body's block redeclare the for-init variable?
in vec2 vUV;
out vec4 fColor;
void main()
{
    float a = 0.0;
    for (int i = 0; i < 2; ++i) { int i = 3; a += float(i); }
    fColor = vec4(a);
}
