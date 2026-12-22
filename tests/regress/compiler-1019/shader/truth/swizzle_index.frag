// Subscripting a swizzle and a constructor result.
in vec2 vUV;
out vec4 fColor;
void main()
{
    int i = int(vUV.x);
    vec4 t = vec4(vUV, 0.0, 1.0);
    float f = t.yx[i];
    float g = vec2(1.0, 2.0)[i];
    fColor = vec4(f, g, 0.0, 1.0);
}
