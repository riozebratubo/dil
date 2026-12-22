import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

BS = chr(92)

edit('dil/compiler/dil_emit.cpp',
'std::string text_wrap_enum(const std::string& s)',
'''std::string fill_enum(const std::string& s)
{
    if (s == "PreserveAspectFit")  return "dil::FillMode::PreserveAspectFit";
    if (s == "PreserveAspectCrop") return "dil::FillMode::PreserveAspectCrop";
    if (s == "Tile")               return "dil::FillMode::Tile";
    if (s == "TileVertically")     return "dil::FillMode::TileVertically";
    if (s == "TileHorizontally")   return "dil::FillMode::TileHorizontally";
    if (s == "Pad")                return "dil::FillMode::Pad";
    return "dil::FillMode::Stretch";
}

std::string tile_enum(const std::string& s)
{
    return s == "Repeat" ? "dil::BorderImage::TileMode::Repeat"
                         : "dil::BorderImage::TileMode::Stretch";
}

std::string text_wrap_enum(const std::string& s)''')

edit('dil/compiler/dil_emit.cpp',
'        if (a.spec->sink == Sink::TWrapEnum || a.spec->sink == Sink::ElideEnum ||\n'
'            a.spec->sink == Sink::LineModeEnum)',
'        if (a.spec->sink == Sink::FillEnum || a.spec->sink == Sink::TileEnum)\n'
'        {\n'
'            const std::string v = a.literal.empty() ? a.value->text : a.literal;\n'
'            o << "    " << element_item(e, "") << "." << a.spec->field << " = "\n'
'              << (a.spec->sink == Sink::FillEnum ? fill_enum(v) : tile_enum(v))\n'
'              << ";' + BS + 'n";\n'
'            return;\n'
'        }\n'
'\n'
'        if (a.spec->sink == Sink::TWrapEnum || a.spec->sink == Sink::ElideEnum ||\n'
'            a.spec->sink == Sink::LineModeEnum)')

print('image emit done')
