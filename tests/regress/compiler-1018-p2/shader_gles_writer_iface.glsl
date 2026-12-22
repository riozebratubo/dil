// pass 2, fix 1 (writer) probe: a shader with uniforms and a sampler of its
// own. effect_interface() strips the declarations; the writer
// must keep the bare names -- effect_gl_text() re-adds them as #defines onto
// uU[...] / uTex<slot> in the registered GL text.
uniform highp float time;
uniform highp vec3 tint;
uniform sampler2D map;
highp float speed = time * 2.0;
void main()
{
    lowp vec4 t = texture(source, dil_TexCoord0);
    lowp vec4 m = texture(map, dil_TexCoord0 + vec2(speed, 0.0));
    fColor = vec4(mix(t.rgb, tint, m.a), t.a);
}
