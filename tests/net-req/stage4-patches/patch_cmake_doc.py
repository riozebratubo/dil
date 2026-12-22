# dil_add_ui()'s header comment: what REQUESTS is for, now that a .dil can hold
# a `Request`.
import io
import sys

p = 'dil/CMakeLists.txt'
s = io.open(p, encoding='utf-8').read()

old = '''# dil_add_ui(<target> <file.dil>... [NAMESPACE <ns>] [EMIT_TO <dir>]
#            [MAX_LAYOUT_PASSES <n>] [ASSETS <dir>...] [STYLE <style>])
#'''
new = '''# dil_add_ui(<target> <file.dil>... [NAMESPACE <ns>] [EMIT_TO <dir>]
#            [MAX_LAYOUT_PASSES <n>] [ASSETS <dir>...] [STYLE <style>]
#            [REQUESTS <file.req>...] [REQUEST_NAMESPACE <ns>])
#
# REQUESTS names the same .req files the app declares its requests in, so that
# a screen holding a `Request { request: "person" }` can be checked where it is
# written: dilc resolves the id, the field names and the result against them
# and the generated screen calls the class the .req compiled into. Nothing is
# generated twice -- the .req\'s own code comes from dil_add_requests() -- and
# dil_android_app(... REQUESTS ...) fills both in. REQUEST_NAMESPACE is the
# namespace those classes went into, `req` by default, and has to match the one
# dil_add_requests() was given.
#'''
assert old in s, 'the dil_add_ui comment moved'
s = s.replace(old, new, 1)

io.open(p, 'w', encoding='utf-8').write(s)
sys.stdout.write('patched ' + p + '\n')
