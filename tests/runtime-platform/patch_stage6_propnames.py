# Stage 6, part 2c: the vocabulary a property suggestion is drawn from.
#
# find_spec() answers "does this element have this property?" but cannot be
# asked which it has. Rather than write a second, drifting list, this gathers
# every name in every PropSpec table and then asks find_spec() which of them the
# element in hand accepts -- so a suggestion can never name a property the
# element has not got. The list of tables is generated from the source below, so
# it starts out complete.
#
# Run from the repository root:  python tests/runtime-platform/patch_stage6_propnames.py
import sys, os, re

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import edit_util

SRC = 'dil/compiler/dil_sema.cpp'


def main():
    s, crlf = edit_util.read(SRC)

    anchor = 'const PropSpec* find_spec(const std::string& kind, const std::string& name)\n'
    at = s.index(anchor)

    # Every table declared before find_spec(), which is all of them.
    tables = re.findall(r'^const PropSpec (k\w+)\[\]', s[:at], re.M)
    assert len(tables) > 50, tables

    # ...and where find_spec() ends, which is where the new function goes.
    end = s.index('\n}\n', at) + len('\n}\n')

    body = ['\n'
            '// Every property name DIL knows, from every table above. Which of them an\n'
            '// element actually takes is asked of find_spec(), so this is only the\n'
            '// vocabulary a "did you mean" is drawn from and can never offer a property\n'
            '// the element has not got. A table added above and forgotten here costs a\n'
            '// suggestion, never a wrong one.\n'
            'const std::vector<std::string>& all_prop_names()\n'
            '{\n'
            '    static const std::vector<std::string> names = [] {\n'
            '        std::vector<std::string> v;\n'
            '        auto add = [&v](const auto& table) {\n'
            '            for (const PropSpec& p : table)\n'
            '                v.push_back(p.name);\n'
            '        };\n']
    for t in tables:
        body.append('        add(%s);\n' % t)
    body.append('        std::sort(v.begin(), v.end());\n'
                '        v.erase(std::unique(v.begin(), v.end()), v.end());\n'
                '        return v;\n'
                '    }();\n'
                '    return names;\n'
                '}\n'
                '\n'
                '// The properties an element of this kind takes.\n'
                'std::vector<std::string> prop_names_of(const std::string& kind)\n'
                '{\n'
                '    std::vector<std::string> out;\n'
                '    for (const std::string& n : all_prop_names())\n'
                '        if (find_spec(kind, n))\n'
                '            out.push_back(n);\n'
                '    return out;\n'
                '}\n')

    s = s[:end] + ''.join(body) + s[end:]
    edit_util.write(SRC, s, crlf)
    print('tables:', len(tables))


if __name__ == '__main__':
    main()
