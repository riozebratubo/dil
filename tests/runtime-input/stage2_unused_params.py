# A signal's parameters are in scope whether or not a handler uses them, and
# MSVC's /W4 calls the ones it does not "unreferenced". The frame context beside
# them has always been silenced the same way.
#
#   python tests/runtime-input/stage2_unused_params.py
from patchlib import patch

patch('dil/compiler/dil_emit.cpp', [
    ('    // The trampoline\'s parameters. A tap carries nothing; a signal carries what\n'
     '    // it was declared with.\n',
     '    // Whatever a handler did not use: a signal\'s parameters are in scope\n'
     '    // whether it names them or not.\n'
     '    static std::string unused_params(const Handler& h)\n'
     '    {\n'
     '        if (h.kind != HandlerKind::Signal || !h.signal_of)\n'
     '            return std::string();\n'
     '        std::string s;\n'
     '        for (const Param& p : h.signal_of->params)\n'
     '            if (!p.name.empty())\n'
     '                s += "    (void)p_" + p.name + ";\\n";\n'
     '        return s;\n'
     '    }\n'
     '\n'
     '    // The trampoline\'s parameters. A tap carries nothing; a signal carries what\n'
     '    // it was declared with.\n'),

    ('                else\n'
     '                    o << "    const dil::Ctx& c = *self.ctx_;   // handlers only run inside build()\\n"\n'
     '                         "    (void)c;\\n";\n',
     '                else\n'
     '                    o << "    const dil::Ctx& c = *self.ctx_;   // handlers only run inside build()\\n"\n'
     '                         "    (void)c;\\n"\n'
     '                      << unused_params(h);\n'),

    ('                         "    const dil::Ctx& c = *self.ctx_;   // handlers only run inside build()\\n"\n'
     '                         "    (void)c;\\n";\n'
     '                    const Ek in_handler{ "self.", false, "self.o_->", rep };\n',
     '                         "    const dil::Ctx& c = *self.ctx_;   // handlers only run inside build()\\n"\n'
     '                         "    (void)c;\\n"\n'
     '                      << unused_params(h);\n'
     '                    const Ek in_handler{ "self.", false, "self.o_->", rep };\n'),
])
