// v5 stage 4's runtime checks, #included by layout-test.cpp: Layout.* in the
// box layouts and GridLayout, DIL's own sharing left as it was, and StackLayout.

void stage4()
{
    const dil::Ctx c;

    // No Layout.*: room shared by stretch exactly as before, and a stretching
    // child held at its maximum leaves the rest unused, as DIL always did.
    {
        dil::HorizontalLayout row;
        dil::Rectangle        a, b;
        fixed(a, 20, 10);
        fixed(b, 20, 10);
        a.stretch = 1;
        b.stretch = 1;
        a.max_w   = 50;
        row.add(&a);
        row.add(&b);
        lay_out(row, c, dil::Rect{ 0, 0, 200, 10 });
        check_rect(a, 0, 0, 50, 10, "stretch capped by maxWidth, as before");
        check_rect(b, 50, 0, 100, 10, "the other keeps its share, as before");
    }

    // Layout.fillWidth, preferredWidth, maximumWidth and margins, as the reference shares
    // them: 400 wide, 8 apart; a fixed 60, a filler preferring 40, a filler
    // capped at 80, and a fixed 50 with margins of 4. The capped one stops at
    // 80 and the rest of its share goes to the other filler.
    {
        dil::HorizontalLayout row;
        dil::Rectangle        fix, grows, capped, marg;
        dil::LayoutAttached   lf, lg, lc, lm;
        row.spacing = 8;
        row.h_mode  = dil::SizeMode::Affine;
        row.h_off   = 32;
        lf.pref_w = 60;
        lg.fill_w = 1;
        lg.pref_w = 40;
        lc.fill_w = 1;
        capped.max_w = 80;
        lm.pref_w  = 50;
        lm.margins = 4;
        fix.layout    = &lf;
        grows.layout  = &lg;
        capped.layout = &lc;
        marg.layout   = &lm;
        for (dil::Item* it : { (dil::Item*)&fix, (dil::Item*)&grows, (dil::Item*)&capped, (dil::Item*)&marg })
            row.add(it);
        lay_out(row, c, dil::Rect{ 0, 0, 400, 32 });
        check_rect(fix, 0, 0, 60, 32, "fixed at its preferred width");
        check_rect(grows, 68, 0, 178, 32, "the filler takes what the capped one could not");
        check_rect(capped, 254, 0, 80, 32, "a filler stops at its maximum");
        check_rect(marg, 346, 4, 50, 24, "inside its margins, on both axes");
    }

    // fillWidth false keeps the preferred width whatever stretch says.
    {
        dil::HorizontalLayout row;
        dil::Rectangle        a, b;
        dil::LayoutAttached   la, lb;
        la.pref_w = 30;
        la.fill_w = 0;
        a.stretch = 1;
        lb.fill_w = 1;
        a.layout  = &la;
        b.layout  = &lb;
        row.add(&a);
        row.add(&b);
        lay_out(row, c, dil::Rect{ 0, 0, 200, 10 });
        check_rect(a, 0, 0, 30, 10, "fill false beats stretch");
        check_rect(b, 30, 0, 170, 10, "the filler takes the rest");
    }

    // Too little room: fillers give some back, in proportion to how far each is
    // above its minimum; a child with no Layout.* keeps its size.
    {
        dil::HorizontalLayout row;
        dil::Rectangle        a, b, d;
        dil::LayoutAttached   la, lb;
        la.pref_w = 80;
        la.fill_w = 1;
        a.min_w   = 40;
        lb.pref_w = 60;
        lb.fill_w = 1;
        fixed(d, 20, 10);
        a.layout = &la;
        b.layout = &lb;
        row.add(&a);
        row.add(&b);
        row.add(&d);
        lay_out(row, c, dil::Rect{ 0, 0, 100, 10 });
        check_rect(a, 0, 0, 56, 10, "shrunk 60% of the way to its minimum of 40");
        check_rect(b, 56, 0, 24, 10, "shrunk 60% of the way to 0");
        check_rect(d, 80, 0, 20, 10, "no Layout.*, no shrinking");
    }

    // Across: fillHeight false keeps the preferred height, placed by alignment.
    {
        dil::HorizontalLayout row;
        dil::Rectangle        a;
        dil::LayoutAttached   la;
        fixed(a, 10, 30);
        la.fill_h = 0;
        la.pref_h = 10;
        a.align   = dil::Align::Center;
        a.layout  = &la;
        row.add(&a);
        lay_out(row, c, dil::Rect{ 0, 0, 100, 40 });
        check_rect(a, 0, 15, 10, 10, "preferred height, centred across the row");
    }

    // Margins along a column count as room taken.
    {
        dil::VerticalLayout col;
        dil::Rectangle      a, b;
        dil::LayoutAttached la;
        col.spacing = 2;
        fixed(a, 10, 10);
        fixed(b, 10, 10);
        la.top_margin    = 3;
        la.bottom_margin = 5;
        a.layout = &la;
        col.add(&a);
        col.add(&b);
        col.w_mode = dil::SizeMode::Content;
        check_size(col.measure(c, unbounded()), 10, 30, "a column's height counts the margins");
        lay_out(col, c, dil::Rect{ 0, 0, 10, 30 });
        check_rect(a, 0, 3, 10, 10, "after its top margin");
        check_rect(b, 0, 20, 10, 10, "after the bottom margin and the spacing");
    }

    // GridLayout: a child given its cell, the rest flowing around it; fill false
    // and a vertical alignment inside the cell.
    {
        dil::GridLayout     grid;
        dil::Rectangle      a, b, d;
        dil::LayoutAttached lb;
        grid.columns = 2;
        fixed(a, 30, 20);
        fixed(b, 20, 10);
        fixed(d, 25, 15);
        lb.row     = 1;
        lb.column  = 1;
        lb.fill_w  = 0;
        lb.fill_h  = 0;
        lb.v_align = dil::Align::End;
        b.layout = &lb;
        grid.add(&a);
        grid.add(&b);
        grid.add(&d);
        lay_out(grid, c, dil::Rect{ 0, 0, 55, 30 });
        check_rect(a, 0, 0, 30, 20, "first child flows into the first cell");
        check_rect(d, 30, 0, 25, 20, "the third takes the next free cell");
        check_rect(b, 30, 20, 20, 10, "the second is in the cell it asked for, at its own width");
    }

    // A vertical alignment flag, with fillHeight not written: the child keeps
    // its own height and is centred in a taller row, as a reference label is.
    {
        dil::GridLayout     grid;
        dil::Rectangle      label, field;
        dil::LayoutAttached ll;
        grid.columns = 2;
        fixed(label, 30, 10);
        fixed(field, 50, 30);
        ll.v_align   = dil::Align::Center;
        label.layout = &ll;
        grid.add(&label);
        grid.add(&field);
        lay_out(grid, c, dil::Rect{ 0, 0, 80, 30 });
        check_rect(label, 0, 10, 30, 10, "centred on a row the field makes taller");
        check_rect(field, 30, 0, 50, 30, "the field fills its cell");
    }

    // StackLayout: as big as its largest child, only the current page laid
    // out -- another when it is shown -- and only the current
    // one painted and tapped.
    {
        dil::StackLayout st;
        Mark             p0, p1;
        p0.id = 1;
        p1.id = 2;
        fixed(p0, 30, 10);
        fixed(p1, 20, 40);
        st.add(&p0);
        st.add(&p1);
        st.w_mode        = dil::SizeMode::Content;
        st.clip          = false;   // no draw list here to clip with
        st.current_index = 1;
        check_size(st.measure(c, unbounded()), 30, 40, "as big as the largest child");
        lay_out(st, c, dil::Rect{ 0, 0, 30, 40 });
        check_rect(p1, 0, 0, 30, 40, "the current page gets the whole rect");
        check_rect(p0, 0, 0, 0, 0, "a hidden page is not laid out");
        st.current_index = 0;
        lay_out(st, c, dil::Rect{ 0, 0, 30, 40 });
        check_rect(p0, 0, 0, 30, 40, "shown, it is");
        st.current_index = 1;

        g_log.clear();
        st.render(c);
        check(g_log == std::vector<int>({ 2 }), "only the current page paints");

        dil::TapHandler t0, t1;
        t0.on_tapped = &on_tap;
        t0.tap_ctx   = &p0.id;
        t0.attach(p0);
        t1.on_tapped = &on_tap;
        t1.tap_ctx   = &p1.id;
        t1.attach(p1);
        g_log.clear();
        tap_at(st, c, 5, 5);
        check(g_log == std::vector<int>({ 2 }), "only the current page takes a tap");

        st.current_index = 5;
        g_log.clear();
        st.render(c);
        check(g_log.empty(), "an index past the pages shows nothing");
    }
}
