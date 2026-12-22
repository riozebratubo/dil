"""Found on the phone with samples/links: the link that
started the app is delivered in the first frame, before the StackView is
built, and a created page had no box to go in. A route served before its
stacks exist is now held and asked again at the next frame's start."""
import os

root = os.path.normpath(os.path.join(os.path.dirname(__file__), '..', '..'))
p = os.path.join(root, 'dil/compiler/dil_nav_lower.cpp')
s = open(p, encoding='utf-8').read()

a = r'''            o << "        self.fn_dilnav_setup(c);\n"
                 "        std::string line_;\n";'''
b = r'''            o << "        self.fn_dilnav_setup(c);\n";
            // A route served before its stacks are built -- the link that
            // started the app, delivered in the first frame -- is held and
            // asked again at the next frame's start.
            o << "        {\n"
                 "            void* const all_[] = { ";
            for (size_t k = 0; k < n_s; ++k)
                o << (k ? ", " : "") << "&" << stacks[k];
            o << " };\n"
                 "            bool built_ = true;\n"
                 "            for (void* s_ : all_)\n"
                 "                built_ = built_ && dil::stack_for(s_).box != nullptr;\n"
                 "            if (!built_)\n"
                 "            {\n"
                 "                struct Held_ { ";
            for (size_t i = 0; i < r.params.size(); ++i)
                o << nav_cxx_value(r.params[i].type) << " a" << i << "; ";
            o << "int mode; };\n"
                 "                dil::defer_to_frame(+[](void* v_) {\n"
                 "                    Held_* h_ = static_cast<Held_*>(v_);\n"
                 "                    " << G << "::dilnav_" << r.name << "(";
            for (size_t i = 0; i < r.params.size(); ++i)
                o << "h_->a" << i << ", ";
            o << "h_->mode);\n"
                 "                    delete h_;\n"
                 "                }, new Held_{ ";
            for (size_t i = 0; i < r.params.size(); ++i)
                o << "a" << i << ", ";
            o << "mode });\n"
                 "                return;\n"
                 "            }\n"
                 "        }\n"
                 "        std::string line_;\n";'''
if b not in s:
    assert s.count(a) == 1
    s = s.replace(a, b, 1)
open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
