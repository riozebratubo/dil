"""v9 stage 5: the PathView test's cards make themselves current when tapped, as
the device demo's do -- which is what caught a tap's currentIndex being put back
by the view's own release."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

d = Patch('tests/runtime-models-views/pathview-test.dil')
d.rep(r'''            onClicked: root.status = "tapped {model.title} at {index}, {PathView.view.count} cards"''', r'''            onClicked: {
                root.status = "tapped {model.title} at {index}, {PathView.view.count} cards"
                carousel.currentIndex = index
            }''')
d.save()

t = Patch('tests/runtime-models-views/pathview-test.cpp')
t.rep(r'''    same(tree(child(s, 0)), "tapped f at 5, 6 cards", "a tap on a copy runs its handler");
    same(tree(child(s, 2)), "4/6", "and moves nothing");
''', r'''    same(tree(child(s, 0)), "tapped f at 5, 6 cards", "a tap on a copy runs its handler");
    same(tree(child(s, 2)), "5/6", "which makes it current");
    frames(s, 30);
    same(tree(child(s, 2)), "5/6", "and the view's own release does not put it back");
    near(centre_x(v->item_at_index(5)), 300.0f, "row 5 came to the middle");
    tap(s, kids(buttons)[2]);
    frames(s, 30);
    same(tree(child(s, 2)), "4/6", "row 4 again");
''')
t.save()
print('ok')
