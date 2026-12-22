# A layout can be given a background.
#
# Rectangle and the three containers now share a Panel base holding colour,
# radius and border; a container paints it behind its children. A container
# with no colour set paints nothing, so nothing that exists changes.
import io

# ---- dil.h -----------------------------------------------------------------
p = 'dil/runtime/dil.h'
s = io.open(p, encoding='utf-8').read()

old = '''class Rectangle : public Item
{
public:
    Color color{};
    Color border_color{};
    float radius = 0.0f;
    float border = 0.0f;

    void paint(const Ctx& c) override;

protected:
    // A rectangle has no content of its own: it fills, or it is told a size.
    Size measure_content(const Ctx&, Constraints) override { return { 0.0f, 0.0f }; }
};'''
assert old in s, 'Rectangle anchor'

new = '''// A filled, rounded box with an optional border: what a Rectangle is, and what
// a container paints behind its children when it is given a colour.
//
// One class so there is one answer to how such a box is drawn, and so the
// compiler can offer `color`, `radius` and `border` on a layout using the same
// table it already had for Rectangle. A default-constructed Color is fully
// transparent, so a layout that was given none draws nothing at all.
class Panel : public Item
{
public:
    Color color{};
    Color border_color{};
    float radius = 0.0f;
    float border = 0.0f;

protected:
    void paint_panel(const Ctx& c) const;
};

class Rectangle : public Panel
{
public:
    void paint(const Ctx& c) override;

protected:
    // A rectangle has no content of its own: it fills, or it is told a size.
    Size measure_content(const Ctx&, Constraints) override { return { 0.0f, 0.0f }; }
};'''
s = s.replace(old, new, 1)

for cls in ('BoxLayout', 'GridLayout', 'ScrollView'):
    old = 'class %s : public Item\n{' % cls
    assert old in s, cls + ' anchor'
    s = s.replace(old, 'class %s : public Panel\n{' % cls, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('dil.h ok')

# ---- dil.cpp ---------------------------------------------------------------
p = 'dil/runtime/dil.cpp'
s = io.open(p, encoding='utf-8').read()

old = '''void Rectangle::paint(const Ctx& c)
{
    if (!visible || frame.w <= 0.0f || frame.h <= 0.0f)
        return;

    if (color.opaque())
        c.dl->AddRectFilled(frame.tl(), frame.br(), color.im(), radius);

    if (border > 0.0f && border_color.opaque())
        c.dl->AddRect(frame.tl(), frame.br(), border_color.im(), radius, 0, border);
}'''
assert old in s, 'Rectangle::paint anchor'
new = '''void Panel::paint_panel(const Ctx& c) const
{
    if (frame.w <= 0.0f || frame.h <= 0.0f)
        return;

    if (color.opaque())
        c.dl->AddRectFilled(frame.tl(), frame.br(), color.im(), radius);

    if (border > 0.0f && border_color.opaque())
        c.dl->AddRect(frame.tl(), frame.br(), border_color.im(), radius, 0, border);
}

void Rectangle::paint(const Ctx& c)
{
    if (!visible)
        return;
    paint_panel(c);
}'''
s = s.replace(old, new, 1)

# Every container paints its background first, then clips and draws its children.
for cls in ('BoxLayout', 'GridLayout'):
    old = '''void %s::paint(const Ctx& c)
{
    if (!visible)
        return;

    if (clip)''' % cls
    assert old in s, cls + '::paint anchor'
    new = '''void %s::paint(const Ctx& c)
{
    if (!visible)
        return;

    // Behind the children, and outside the clip: the background is the box the
    // clip is made of, so clipping it to itself would shave its own border.
    paint_panel(c);

    if (clip)''' % cls
    s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('dil.cpp ok')
