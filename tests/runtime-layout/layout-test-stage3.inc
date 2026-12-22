// v5 stage 3's runtime checks, #included by layout-test.cpp: Row, Column,
// Flow and Grid, with sizes and positions worked out by hand.

void stage3()
{
    const dil::Ctx c;

    // Row: one after another at their own sizes, after padding, with spacing.
    {
        dil::Row       row;
        dil::Rectangle a, b;
        row.spacing      = 5;
        row.padding      = 10;
        row.left_padding = 20;
        fixed(a, 30, 20);
        fixed(b, 40, 50);
        row.add(&a);
        row.add(&b);
        check_size(row.measure(c, unbounded()), 105, 70, "a Row is as big as what it holds");
        lay_out(row, c, dil::Rect{ 0, 0, 105, 70 });
        check_rect(a, 20, 10, 30, 20, "first child after the left padding, at the top");
        check_rect(b, 55, 10, 40, 50, "second after the spacing");
    }

    // Across the line: by alignment, and never stretched.
    {
        dil::Row       row;
        dil::Rectangle a, b, d;
        fixed(a, 10, 40);
        fixed(b, 10, 10);
        fixed(d, 10, 10);
        b.align = dil::Align::Center;
        d.align = dil::Align::End;
        row.add(&a);
        row.add(&b);
        row.add(&d);
        lay_out(row, c, dil::Rect{ 0, 0, 100, 40 });
        check_rect(a, 0, 0, 10, 40, "stretch is the start, at its own height");
        check_rect(b, 10, 15, 10, 10, "centred across the row");
        check_rect(d, 20, 30, 10, 10, "at the end of the row");
    }

    // Right to left: from the right edge back.
    {
        dil::Row       row;
        dil::Rectangle a, b;
        row.spacing       = 4;
        row.right_to_left = true;
        fixed(a, 10, 10);
        fixed(b, 20, 10);
        row.add(&a);
        row.add(&b);
        lay_out(row, c, dil::Rect{ 0, 0, 100, 10 });
        check_rect(a, 90, 0, 10, 10, "the first child at the right edge");
        check_rect(b, 66, 0, 20, 10, "the second to its left");
    }

    // Column, with an alignment across it.
    {
        dil::Column    col;
        dil::Rectangle a, b;
        col.spacing = 3;
        fixed(a, 40, 10);
        fixed(b, 20, 20);
        b.align = dil::Align::End;
        col.add(&a);
        col.add(&b);
        check_size(col.measure(c, unbounded()), 40, 33, "a Column's size");
        lay_out(col, c, dil::Rect{ 0, 0, 40, 33 });
        check_rect(a, 0, 0, 40, 10, "top child");
        check_rect(b, 20, 13, 20, 20, "second at the right, after the spacing");
    }

    // A percentage across a Row is of the Row's height; along it, of nothing.
    {
        dil::Row       row;
        dil::Rectangle a;
        a.w_mode = dil::SizeMode::Affine;
        a.w_off  = 12;
        a.h_mode = dil::SizeMode::Affine;
        a.h_frac = 0.5f;
        row.h_mode = dil::SizeMode::Affine;
        row.h_off  = 50;
        row.add(&a);
        lay_out(row, c, dil::Rect{ 0, 0, 100, 50 });
        check_rect(a, 0, 0, 12, 25, "50% of the Row's height");
    }

    // Flow: lines that wrap at its width.
    {
        dil::Flow      flow;
        dil::Rectangle k[5];
        flow.spacing = 10;
        for (int i = 0; i < 5; ++i)
        {
            fixed(k[i], 40, i == 1 ? 30.0f : 20.0f);
            flow.add(&k[i]);
        }
        check_size(flow.measure(c, box(100, dil::kUnbounded)), 100, 90, "two lines of two and one");
        lay_out(flow, c, dil::Rect{ 0, 0, 100, 90 });
        check_rect(k[0], 0, 0, 40, 20, "first line, first");
        check_rect(k[1], 50, 0, 40, 30, "first line, second");
        check_rect(k[2], 0, 40, 40, 20, "second line starts below the tallest");
        check_rect(k[3], 50, 40, 40, 20, "second line, second");
        check_rect(k[4], 0, 70, 40, 20, "third line");

        flow.right_to_left = true;
        lay_out(flow, c, dil::Rect{ 0, 0, 100, 90 });
        check_rect(k[0], 60, 0, 40, 20, "right to left, from the right edge");
        check_rect(k[1], 10, 0, 40, 30, "and leftwards");
    }

    // Flow top to bottom wraps at its height.
    {
        dil::Flow      flow;
        dil::Rectangle k[3];
        flow.top_to_bottom = true;
        flow.spacing       = 5;
        flow.w_mode        = dil::SizeMode::Content;
        flow.h_mode        = dil::SizeMode::Affine;
        flow.h_off         = 90;
        for (int i = 0; i < 3; ++i)
        {
            fixed(k[i], 20, 40);
            flow.add(&k[i]);
        }
        check_size(flow.measure(c, unbounded()), 45, 90, "two columns");
        lay_out(flow, c, dil::Rect{ 0, 0, 45, 90 });
        check_rect(k[1], 0, 45, 20, 40, "down the first column");
        check_rect(k[2], 25, 0, 20, 40, "the next column");
    }

    // Grid: four columns unless told, each track as big as its largest.
    {
        dil::Grid      grid;
        dil::Rectangle k[5];
        const float sizes[5][2] = { { 10, 10 }, { 20, 5 }, { 10, 30 }, { 15, 15 }, { 12, 12 } };
        grid.spacing = 2;
        for (int i = 0; i < 5; ++i)
        {
            fixed(k[i], sizes[i][0], sizes[i][1]);
            grid.add(&k[i]);
        }
        check_size(grid.measure(c, unbounded()), 63, 44, "four columns, two rows");
        lay_out(grid, c, dil::Rect{ 0, 0, 63, 44 });
        check_rect(k[1], 14, 0, 20, 5, "second column after the widest of the first");
        check_rect(k[3], 48, 0, 15, 15, "fourth column");
        check_rect(k[4], 0, 32, 12, 12, "wrapped under the tallest of the first row");
    }

    // Columns given, and the item alignments inside a cell.
    {
        dil::Grid      grid;
        dil::Rectangle a, b, d;
        grid.columns      = 2;
        grid.h_item_align = dil::Align::Center;
        grid.v_item_align = dil::Align::End;
        fixed(a, 10, 10);
        fixed(b, 30, 20);
        fixed(d, 20, 5);
        grid.add(&a);
        grid.add(&b);
        grid.add(&d);
        lay_out(grid, c, dil::Rect{ 0, 0, 50, 25 });
        check_rect(a, 5, 10, 10, 10, "centred in a 20 wide cell, at the bottom of a 20 tall row");
        check_rect(b, 20, 0, 30, 20, "fills its own cell");
        check_rect(d, 0, 20, 20, 5, "second row");

        grid.right_to_left = true;
        lay_out(grid, c, dil::Rect{ 0, 0, 50, 25 });
        check_rect(a, 35, 10, 10, 10, "right to left, the first column is at the right");
        check_rect(b, 0, 0, 30, 20, "and the second at the left");
    }

    // Top to bottom, with rows given.
    {
        dil::Grid      grid;
        dil::Rectangle a, b, d;
        grid.rows          = 2;
        grid.top_to_bottom = true;
        grid.spacing       = 1;
        fixed(a, 10, 10);
        fixed(b, 10, 10);
        fixed(d, 10, 10);
        grid.add(&a);
        grid.add(&b);
        grid.add(&d);
        lay_out(grid, c, dil::Rect{ 0, 0, 21, 21 });
        check_rect(b, 0, 11, 10, 10, "down the first column");
        check_rect(d, 11, 0, 10, 10, "then the second");
    }
}
