// v5 stage 5's runtime checks, #included by layout-test.cpp: mirroring and
// right-to-left layout. lay_out() hands the root nothing to inherit, as the
// generated layout() does.

void stage5()
{
    using dil::AnchorLine;
    const dil::Ctx c;

    // An anchor on a mirrored item swaps sides, margin and all; one whose
    // parent mirrors without handing it down stays as written; x is never
    // mirrored.
    {
        dil::ItemContainer parent;
        dil::Rectangle     pinned, placed;
        dil::Anchors       a;
        fixed(pinned, 20, 10);
        fixed(placed, 10, 10);
        placed.x      = 5;
        a.left        = line(parent, AnchorLine::Left);
        a.left_margin = 10;
        pinned.anchors = &a;
        parent.add(&pinned);
        parent.add(&placed);

        parent.mirror = 1;
        lay_out(parent, c, dil::Rect{ 0, 0, 100, 50 });
        check_rect(pinned, 10, 0, 20, 10, "mirrored without childrenInherit: the child is not");

        parent.mirror_children = true;
        lay_out(parent, c, dil::Rect{ 0, 0, 100, 50 });
        check_rect(pinned, 70, 0, 20, 10, "inherited: left 10 becomes right 10");
        check_rect(placed, 5, 0, 10, 10, "x stays where it was written");
    }

    // A centre offset changes sign, and a line on a sibling swaps too.
    {
        dil::ItemContainer parent;
        dil::Rectangle     centred, leader, follower;
        dil::Anchors       ac, af;
        fixed(centred, 20, 10);
        fixed(leader, 20, 10);
        fixed(follower, 10, 10);
        leader.x = 60;
        ac.hcenter        = line(parent, AnchorLine::HCenter);
        ac.hcenter_offset = 10;
        af.left           = line(leader, AnchorLine::Right);
        af.left_margin    = 5;
        centred.anchors  = &ac;
        follower.anchors = &af;
        parent.add(&centred);
        parent.add(&leader);
        parent.add(&follower);

        lay_out(parent, c, dil::Rect{ 0, 0, 100, 50 });
        check_rect(centred, 50, 0, 20, 10, "centre plus 10, unmirrored");
        check_rect(follower, 85, 0, 10, 10, "5 right of the leader, unmirrored");

        parent.mirror          = 1;
        parent.mirror_children = true;
        lay_out(parent, c, dil::Rect{ 0, 0, 100, 50 });
        check_rect(centred, 30, 0, 20, 10, "mirrored: centre minus 10");
        check_rect(follower, 45, 0, 10, 10, "mirrored: 5 left of the leader");
    }

    // A mirrored row runs from its right edge; layoutDirection right to left
    // and mirrored cancel out.
    {
        dil::HorizontalLayout row;
        dil::Rectangle        a, b;
        fixed(a, 20, 10);
        fixed(b, 30, 10);
        row.add(&a);
        row.add(&b);
        row.mirror = 1;
        lay_out(row, c, dil::Rect{ 0, 0, 100, 10 });
        check_rect(a, 80, 0, 20, 10, "mirrored row: first at the right");
        check_rect(b, 50, 0, 30, 10, "second to its left");

        row.right_to_left = true;
        lay_out(row, c, dil::Rect{ 0, 0, 100, 10 });
        check_rect(a, 0, 0, 20, 10, "right to left, mirrored: left to right again");
    }

    // A mirrored column turns its children's alignment across it over.
    {
        dil::VerticalLayout col;
        dil::Rectangle      a;
        fixed(a, 20, 10);
        a.align = dil::Align::Start;
        col.add(&a);
        col.mirror = 1;
        lay_out(col, c, dil::Rect{ 0, 0, 100, 10 });
        check_rect(a, 80, 0, 20, 10, "start is at the right");
    }

    // GridLayout right to left: the first column is the rightmost.
    {
        dil::GridLayout grid;
        dil::Rectangle  a, b;
        grid.columns = 2;
        fixed(a, 30, 10);
        fixed(b, 40, 10);
        grid.add(&a);
        grid.add(&b);
        grid.right_to_left = true;
        lay_out(grid, c, dil::Rect{ 0, 0, 70, 10 });
        check_rect(a, 40, 0, 30, 10, "first column at the right");
        check_rect(b, 0, 0, 40, 10, "second at the left");
    }

    // Positioners: a mirrored Row, a mirrored Column's alignment, a mirrored Grid.
    {
        dil::Row       row;
        dil::Rectangle a, b;
        fixed(a, 10, 10);
        fixed(b, 20, 10);
        row.add(&a);
        row.add(&b);
        row.mirror = 1;
        lay_out(row, c, dil::Rect{ 0, 0, 30, 10 });
        check_rect(a, 20, 0, 10, 10, "mirrored Row: first at the right");

        dil::Column    col;
        dil::Rectangle d;
        fixed(d, 10, 10);
        col.add(&d);
        col.mirror = 1;
        lay_out(col, c, dil::Rect{ 0, 0, 40, 10 });
        check_rect(d, 30, 0, 10, 10, "mirrored Column: start at the right");

        dil::Grid      grid;
        dil::Rectangle g0, g1;
        grid.columns = 2;
        fixed(g0, 10, 10);
        fixed(g1, 20, 10);
        grid.add(&g0);
        grid.add(&g1);
        grid.mirror = 1;
        lay_out(grid, c, dil::Rect{ 0, 0, 30, 10 });
        check_rect(g0, 20, 0, 10, 10, "mirrored Grid: first column at the right");
        check_rect(g1, 0, 0, 20, 10, "and the second at the left");
    }

    // the reference's inheritance: an item that turns mirroring off is not mirrored itself,
    // but still hands down what was handed to it.
    {
        dil::VerticalLayout   top;
        dil::HorizontalLayout mid, inner;
        dil::Rectangle        e, c1, d1;
        top.mirror          = 1;
        top.mirror_children = true;
        mid.mirror          = 0;
        mid.h_mode = dil::SizeMode::Affine;
        mid.h_off  = 10;
        fixed(inner, 60, 10);
        fixed(e, 20, 10);
        fixed(c1, 20, 10);
        fixed(d1, 30, 10);
        inner.add(&c1);
        inner.add(&d1);
        mid.add(&inner);
        mid.add(&e);
        top.add(&mid);
        lay_out(top, c, dil::Rect{ 0, 0, 100, 10 });
        check_rect(inner, 0, 0, 60, 10, "the unmirrored row places left to right");
        check_rect(e, 60, 0, 20, 10, "its second child after the first");
        check_rect(c1, 40, 0, 20, 10, "the row inside it still inherits the mirroring");
        check_rect(d1, 10, 0, 30, 10, "and runs from its right edge");
    }
}
