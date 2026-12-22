# v6 stage 2: `Drag.hotSpot.x: 30` -- a group inside an attached type, which is
# one dot more than the parser took.
#
#   python tests/runtime-input/stage2_parser.py
from patchlib import patch

patch('dil/compiler/dil_parser.cpp', [
    ("            // A grouped or attached property in dot form: `border.color: ...`,\n"
     "            // `font.pixelSize: 14`, `Layout.columnSpan: 2`.\n"
     "            if (is_punct(\".\", 1) && peek(2).kind == Tok::Ident && is_punct(\":\", 3))\n"
     "            {\n"
     "                Assignment a;\n"
     "                a.loc = t.loc;\n"
     "                a.name = next().text;   // the group or the attaching type\n"
     "                next();                 // '.'\n"
     "                a.name += \".\" + next().text;\n"
     "                next();                 // ':'\n"
     "                a.value = expr();\n"
     "                accept_punct(\";\");\n"
     "                el.props.push_back(std::move(a));\n"
     "                continue;\n"
     "            }\n",
     "            // A grouped or attached property in dot form: `border.color: ...`,\n"
     "            // `font.pixelSize: 14`, `Layout.columnSpan: 2`, and a group inside an\n"
     "            // attached type, as `Drag.hotSpot.x: 30` is.\n"
     "            if (is_punct(\".\", 1) && peek(2).kind == Tok::Ident &&\n"
     "                (is_punct(\":\", 3) ||\n"
     "                 (is_punct(\".\", 3) && peek(4).kind == Tok::Ident && is_punct(\":\", 5))))\n"
     "            {\n"
     "                Assignment a;\n"
     "                a.loc = t.loc;\n"
     "                a.name = next().text;   // the group or the attaching type\n"
     "                next();                 // '.'\n"
     "                a.name += \".\" + next().text;\n"
     "                if (is_punct(\".\", 0))\n"
     "                {\n"
     "                    next();             // '.'\n"
     "                    a.name += \".\" + next().text;\n"
     "                }\n"
     "                next();                 // ':'\n"
     "                a.value = expr();\n"
     "                accept_punct(\";\");\n"
     "                el.props.push_back(std::move(a));\n"
     "                continue;\n"
     "            }\n"),
])
