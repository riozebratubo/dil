// vec3(vec2, vec2) and vec4(float, vec4): a last argument only partly used.
in vec2 vUV;
out vec4 fColor;
void main()
{
    vec2 a = vUV;
    vec3 v = vec3(a, a);
    vec4 w = vec4(1.0, vec4(a, a));
    fColor = vec4(v, 1.0) * w;
}
