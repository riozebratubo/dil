// float(vec2) / int(vec3): a scalar constructor from a vector (first component?).
in vec2 vUV;
out vec4 fColor;
void main()
{
    float x = float(vUV);
    int i = int(vec3(1.0));
    fColor = vec4(x + float(i));
}
