"""v9 stage 5: cell_at_position's parameters no longer hide Item::x and Item::y."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

c = Patch('dil/runtime/dil_table.cpp')
c.rep('''bool TableView::cell_at_position(float x, float y, int& column, int& row) const
{
    column = row = -1;
    if (rows <= 0 || columns <= 0)
        return false;
    const float cx = x + h_.pos, cy = y + v_.pos;''', '''bool TableView::cell_at_position(float px, float py, int& column, int& row) const
{
    column = row = -1;
    if (rows <= 0 || columns <= 0)
        return false;
    const float cx = px + h_.pos, cy = py + v_.pos;''')
c.save()
print('ok')
