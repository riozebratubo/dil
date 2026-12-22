// Reading a fragment output back after writing it.
in vec2 vUV;
out vec4 fColor;
void main()
{
    fColor = vec4(vUV, 0.0, 0.5);
    fColor.rgb *= fColor.a;
}
