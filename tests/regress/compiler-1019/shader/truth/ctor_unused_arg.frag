// vec3(vec4, 1.0): the 1.0 is not used at all -- expected to be an error.
in vec2 vUV;
out vec4 fColor;
void main()
{
    vec4 a = vec4(vUV, 0.0, 1.0);
    vec3 v = vec3(a, 1.0);
    fColor = vec4(v, 1.0);
}
