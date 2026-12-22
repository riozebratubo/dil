# `color`, `radius` and `border` are offered on the containers as well as on
# Rectangle -- one table, since they are one set of runtime fields.
import io

# ---- sema ------------------------------------------------------------------
p = 'dil/compiler/dil_sema.cpp'
s = io.open(p, encoding='utf-8').read()

old = '''// `border.color` and `borderColor` are two spellings of one field, as the reference has
// both; the grouped form is the one usually written.
const PropSpec kRectangle[] = {'''
assert old in s, 'rect table anchor'
new = '''// What a Rectangle is, and what a container paints behind its children: a
// filled, rounded box. One table, because it is one set of runtime fields --
// dil::Panel, which all four derive from.
//
// `border.color` and `borderColor` are two spellings of one field, as the reference has
// both; the grouped form is the one usually written.
const PropSpec kPanel[] = {'''
s = s.replace(old, new, 1)

old = '''    if (kind == "Rectangle")  return look(kRectangle, name);
    if (kind == "Text")       return look(kText, name);
    if (kind == "GridLayout") return look(kGridLayout, name);
    if (kind == "ScrollView") return look(kScrollView, name);
    if (kind == "Image")      return look(kImage, name);
    if (kind == "Timer")      return look(kTimer, name);
    if (kind == "VerticalLayout" || kind == "HorizontalLayout")
        return look(kBoxLayout, name);
    return nullptr;'''
assert old in s, 'find_spec anchor'
new = '''    if (kind == "Rectangle")  return look(kPanel, name);
    if (kind == "Text")       return look(kText, name);
    if (kind == "Timer")      return look(kTimer, name);
    if (kind == "Image")      return look(kImage, name);

    // A container takes its own properties and, behind them, a Rectangle's.
    if (kind == "GridLayout")
    {
        if (const PropSpec* p = look(kGridLayout, name)) return p;
        return look(kPanel, name);
    }
    if (kind == "ScrollView")
    {
        if (const PropSpec* p = look(kScrollView, name)) return p;
        return look(kPanel, name);
    }
    if (kind == "VerticalLayout" || kind == "HorizontalLayout")
    {
        if (const PropSpec* p = look(kBoxLayout, name)) return p;
        return look(kPanel, name);
    }
    return nullptr;'''
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('sema ok')

# ---- reflection ------------------------------------------------------------
p = 'dil/runtime/dil_reflect.cpp'
s = io.open(p, encoding='utf-8').read()

old = '''//-----------------------------------------------------------------------------
// Rectangle
//-----------------------------------------------------------------------------

Value r_color(const Item* it)  { return Value(static_cast<const Rectangle*>(it)->color); }
Value r_border(const Item* it) { return Value(static_cast<const Rectangle*>(it)->border_color); }
Value r_radius(const Item* it) { return f(static_cast<const Rectangle*>(it)->radius); }
Value r_width(const Item* it)  { return f(static_cast<const Rectangle*>(it)->border); }

const ItemPropInfo kRectangle[] = {
    { "color",       ValueType::Color, false, &r_color },
    { "radius",      ValueType::Real,  true,  &r_radius },
    { "border",      ValueType::Real,  true,  &r_width },
    { "borderColor", ValueType::Color, false, &r_border },
};'''
assert old in s, 'reflect rect anchor'
new = '''//-----------------------------------------------------------------------------
// Panel: a Rectangle, and the background of every container
//-----------------------------------------------------------------------------

Value r_color(const Item* it)  { return Value(static_cast<const Panel*>(it)->color); }
Value r_border(const Item* it) { return Value(static_cast<const Panel*>(it)->border_color); }
Value r_radius(const Item* it) { return f(static_cast<const Panel*>(it)->radius); }
Value r_width(const Item* it)  { return f(static_cast<const Panel*>(it)->border); }

#define DIL_PANEL_PROPS \\
    { "color",       ValueType::Color, false, &r_color }, \\
    { "radius",      ValueType::Real,  true,  &r_radius }, \\
    { "border",      ValueType::Real,  true,  &r_width }, \\
    { "borderColor", ValueType::Color, false, &r_border }

const ItemPropInfo kRectangle[] = { DIL_PANEL_PROPS };'''
s = s.replace(old, new, 1)

for name, tail in (('kBox', '''    { "clip",        ValueType::Bool,   false, &b_clip },
};'''),
                   ('kGrid', '''    { "clip",        ValueType::Bool, false, &g_gclip },
};'''),
                   ('kScroll', '''    { "contentHeight", ValueType::Real,   true,  &s_ch },
};''')):
    assert tail in s, name + ' tail'
    s = s.replace(tail, tail[:-2] + '    DIL_PANEL_PROPS,\n};', 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('reflect ok')
