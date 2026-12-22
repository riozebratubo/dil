; The bodies of `native { }` and `onClicked: native { }` are C++; `fragment { }`
; is a ShaderEffect's GLSL.

((native_block (raw_content) @injection.content)
  (#set! injection.language "cpp"))

((fragment_block (raw_content) @injection.content)
  (#set! injection.language "glsl"))
