"""Input::nested (the user's call, 2026-10-10): a position written to a Flickable
-- a ScrollView's offset, contentX/contentY -- past an end is put at that end on
the next tick, as dil_flick.h always said; only a finger or a fling overshoots
and springs back. Since ScrollViews became elastic (2026-10-09) a written
position past the end was taken for an overshoot and sprang back over frames.
Clamped in tick(), after a newly written content size is applied, so a zoom that
writes the size and the position together still lands where it meant."""
import os

root = os.path.normpath(os.path.join(os.path.dirname(__file__), '..', '..'))


def patch(rel, pairs):
    p = os.path.join(root, rel)
    s = open(p, encoding='utf-8').read()
    for a, b in pairs:
        if b in s:
            continue
        assert s.count(a) == 1, (rel, a[:90])
        s = s.replace(a, b, 1)
    open(p, 'w', encoding='utf-8', newline='').write(s)
    print('patched', rel)


patch('dil/runtime/dil_flick.h', [(
    "    float  serial_ = 0.0f;\n",
    "    float  serial_ = 0.0f;\n"
    "    // A position was written (set_content_x/y) since the last tick: tick()\n"
    "    // puts it inside the content rather than springing it back.\n"
    "    bool   written_x_ = false;\n"
    "    bool   written_y_ = false;\n")])

patch('dil/runtime/dil_flick.cpp', [
    ("""void Flickable::set_content_x(float px)
{
    h_.pos = px;
    h_.halt();""", """void Flickable::set_content_x(float px)
{
    h_.pos = px;
    h_.halt();
    written_x_ = true;"""),
    ("""void Flickable::set_content_y(float px)
{
    v_.pos = px;
    v_.halt();""", """void Flickable::set_content_y(float px)
{
    v_.pos = px;
    v_.halt();
    written_y_ = true;"""),
    ("""    if (content_height >= 0.0f)
        content_.h = content_height;

    const float was_x = h_.pos, was_y = v_.pos;""", """    if (content_height >= 0.0f)
        content_.h = content_height;

    // A position written past an end is held at that end, now: only a finger
    // or a fling takes the content past a bound and lets it spring back.
    if (written_x_ && !h_.dragging)
        h_.pos = inside(h_.pos, max_x());
    if (written_y_ && !v_.dragging)
        v_.pos = inside(v_.pos, max_y());
    written_x_ = written_y_ = false;

    const float was_x = h_.pos, was_y = v_.pos;"""),
])
