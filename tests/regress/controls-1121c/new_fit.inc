inline void ToolBarState::fit(const Ctx& c, BoxLayout& row, Rect content, int phase)
{
    using toolbar_detail::width_of;
    std::vector<BoxLayout::Aside>& aside = row.aside;
    const float                    gap   = row.spacing;
    const auto hide = [&](const Item* it) {
        if (it)
            aside.push_back({ it, false });
    };
    const auto flt = [&](const Item* it) {
        if (it)
            aside.push_back({ it, true });
    };

    // The end items (pinned, then ☰), as the row puts them.
    std::vector<Item*> ends = cls_.ends;
    if (cls_.menu)
        ends.push_back(cls_.menu);

    if (phase == 0)
    {
        content_ = content;
        rtl_     = row.right_to_left != row.mirrored();
        // The children changed since order() last saw them without it being
        // asked again: a refill with nothing added after it (which took the
        // bar's own items out), a child taken out on its own.
        if (row.children != last_)
            order(row.children);
        size_own_(c);

        aside.clear();
        std::unordered_set<const Item*> in_order;
        for (const auto& v : placed_)
            for (const Item* it : v)
                in_order.insert(it);
        for (Item* it : cls_.markers)
            hide(it);
        for (const Own& o : divs_)
            if (!in_order.count(o.item.get()))
                hide(o.item.get());
        for (const auto& [key, v] : cls_.pieces)
            for (Item* it : v)
                if (!in_order.count(it))
                    hide(it);

        // Each piece's room (with the spacing after it), the ends', ⋯'s. A
        // piece that stretches counts at its least: the row shrinks it before
        // anything need go into ⋯.
        const size_t       n = placed_.size();
        std::vector<float> w(n, 0.0f);
        std::vector<char>  cuttable(n, 0), div(n, 0);
        for (size_t i = 0; i < n; ++i)
        {
            div[i]   = toolbar::is_div(keys_[i]) ? 1 : 0;
            bool can = !div[i];
            for (Item* it : placed_[i])
            {
                if (!it->laid_out())
                    continue;
                const bool st = toolbar_detail::stretches(it);
                w[i] += (st ? toolbar_detail::min_width_of(it) : width_of(c, it, content.h)) + gap;
                const ToolPieceAttached* p = toolbar_piece(it);
                if (st || (p && !p->overflow))
                    can = false;
            }
            cuttable[i] = can ? 1 : 0;
        }
        float ends_w = 0.0f;
        for (Item* it : ends)
            if (it->laid_out())
                ends_w += width_of(c, it, content.h) + gap;
        for (Item* it : cls_.loose)
            if (it->laid_out())
                ends_w += width_of(c, it, content.h) + gap;
        const float more_w = cls_.more && cls_.more->laid_out() ? width_of(c, cls_.more, content.h) + gap : 0.0f;
        const float room   = content.w + gap;

        std::vector<char> shown(n, 0), cut(n, 0), on(n, 0), after(n, 0);
        for (size_t i = 0; i < n; ++i)
            shown[i] = w[i] > 0.0f ? 1 : 0;

        // A divider only between two pieces shown, never two together (not
        // while arranged: there every one is a piece to move or delete). One
        // pass back for whether a piece follows, one forward: O(n).
        const auto rule = [&] {
            bool later = false;
            for (size_t i = n; i-- > 0;)
            {
                after[i] = later ? 1 : 0;
                if (shown[i] && !cut[i] && !div[i])
                    later = true;
            }
            float sum  = 0.0f;
            int   last = -1;
            for (size_t i = 0; i < n; ++i)
            {
                on[i] = shown[i] && !cut[i];
                if (!on[i])
                    continue;
                if (div[i] && !editing_ && (last < 0 || div[(size_t)last] || !after[i]))
                {
                    on[i] = 0;
                    continue;
                }
                last = (int)i;
                sum += w[i];
            }
            return sum;
        };

        float sum  = rule();
        bool  more = false;
        if (!editing_ && overflow_ && sum + ends_w > room)
        {
            more = true;
            for (size_t i = n; i-- > 0 && sum + ends_w + more_w > room;)
                if (on[i] && cuttable[i])
                {
                    cut[i] = 1;
                    sum    = rule();
                }
        }

        // ⋯'s rows: each item cut, by its action -- once each (a group whose
        // items give none would list its key once per item).
        std::vector<std::string> cut_list;
        for (size_t i = 0; i < n; ++i)
        {
            if (on[i])
                continue;
            for (Item* it : placed_[i])
                hide(it);
            if (!cut[i])
                continue;
            for (Item* it : placed_[i])
            {
                if (!it->laid_out())
                    continue;
                const ToolPieceAttached* p = toolbar_piece(it);
                const std::string&       a = p && !p->action.empty() ? p->action : keys_[i];
                if (!toolbar_detail::has(cut_list, a))
                    cut_list.push_back(a);
            }
        }
        const bool more_shown = more && !cut_list.empty();
        if (!more_shown)
            hide(cls_.more);
        if (cut_list != cut_)
        {
            cut_.swap(cut_list);
            tell_();
        }

        // Still too long (arranged, overflow off, or nothing left to cut):
        // the end items pinned at the end over the pieces, a backdrop behind
        // them, and what is past them cut at the bar's edge -- not drawn over
        // whatever is beside the bar.
        const bool overfull = sum + ends_w + (more_shown ? more_w : 0.0f) > room;
        bool       block    = more_shown && cls_.more->laid_out();
        for (Item* it : ends)
            block = block || it->laid_out();
        if (overfull && block)
        {
            if (more_shown)
                flt(cls_.more);
            for (Item* it : ends)
                flt(it);
            flt(backdrop_.item.get());
        }
        else
            hide(backdrop_.item.get());
        row.clip = overfull;

        // Arranged: every outline over its piece.
        for (size_t i = 0; i < outlines_.size(); ++i)
            if (editing_ && i < n && on[i])
                flt(outlines_[i].item.get());
            else
                hide(outlines_[i].item.get());
        return;
    }

    // Phase 1: the end items (⋯ when shown, the pinned ones, ☰) at the end
    // of the row -- the right-hand one, the left right to left -- whether the
    // row laid them out after the pieces or they were floated over them;
    // what was floated, placed.
    std::vector<Item*> block;
    if (cls_.more && cls_.more->laid_out() && row.shows(cls_.more))
        block.push_back(cls_.more);
    for (Item* it : ends)
        if (it->laid_out() && row.shows(it))
            block.push_back(it);
    // The edge of the end items nearest the pieces.
    float edge = rtl_ ? content.x : content.x + content.w;
    if (!rtl_)
    {
        float x = content.x + content.w;
        for (size_t j = block.size(); j-- > 0;)
        {
            Item* const it = block[j];
            const float wd = width_of(c, it, content.h);
            // Laid out by the row: only moved right, never over the pieces.
            const float at = row.aside_of(it) ? x - wd : std::max(it->frame.x, x - wd);
            it->arrange_to(c, toolbar_detail::across(c, it, at, wd, content));
            x = at - gap;
        }
        if (!block.empty())
            edge = x + gap;
    }
    else
    {
        // Mirrored: ☰ leftmost, ⋯ nearest the pieces.
        float x = content.x;
        for (size_t j = block.size(); j-- > 0;)
        {
            Item* const it = block[j];
            const float wd = width_of(c, it, content.h);
            const float at = row.aside_of(it) ? x : std::min(it->frame.x, x);
            it->arrange_to(c, toolbar_detail::across(c, it, at, wd, content));
            x = at + wd + gap;
        }
        if (!block.empty())
            edge = x - gap;
    }
    const BoxLayout::Aside* ba = backdrop_.item ? row.aside_of(backdrop_.item.get()) : nullptr;
    if (ba && ba->drawn)
    {
        const Rect& f = row.frame;
        toolbar_detail::place(c, backdrop_.item.get(),
                              rtl_ ? Rect{ f.x, f.y, std::max(0.0f, edge + gap - f.x), f.h }
                                   : Rect{ edge - gap, f.y, std::max(0.0f, f.x + f.w - (edge - gap)), f.h });
    }
    if (!editing_)
    {
        if (edit_right_ != -1.0f)
        {
            edit_right_ = -1.0f;
            tell_();
        }
        return;
    }
    for (size_t i = 0; i < outlines_.size(); ++i)
    {
        Item* const             o = outlines_[i].item.get();
        const BoxLayout::Aside* a = row.aside_of(o);
        Rect                    r{};
        if (a && a->drawn && box_of_((int)i, r))
            toolbar_detail::place(c, o, r);
    }
    if (edge != edit_right_)
    {
        edit_right_ = edge;
        tell_();
    }
}

inline const ToolPieceAttached* ToolBarState::find_(const std::string& k) const
{
    if (lookup_due_)
    {
        // By action (an item that gives one) and by key (the first item of
        // the piece, one that gives no action of its own first).
        by_action_.clear();
        by_key_.clear();
        for (const auto& [key, v] : cls_.pieces)
            for (const Item* it : v)
            {
                const ToolPieceAttached* p = toolbar_piece(it);
                if (!p)
                    continue;
                if (!p->action.empty())
                    by_action_.emplace(p->action, p);
                const auto f = by_key_.find(p->key);
                if (f == by_key_.end())
                    by_key_.emplace(p->key, p);
                else if (!f->second->action.empty() && p->action.empty())
                    f->second = p;
            }
        lookup_due_ = false;
    }
    if (const auto a = by_action_.find(k); a != by_action_.end())
        return a->second;
    // An item with no action of its own is asked for by its key.
    if (const auto b = by_key_.find(k); b != by_key_.end())
        return b->second;
    return nullptr;
}

inline std::string ToolBarState::text_of(const std::string& k) const
{
    using toolbar_detail::words_of;
    const ToolPieceAttached* p = find_(k);
    // An action of an item's own (a ⋯ row, a model's button): that item's words.
    const bool own_action = p && p->action == k;
    if (!own_action)
    {
        // A piece by its key: its group text, a group's items' words joined.
        if (const auto g = cls_.pieces.find(k); g != cls_.pieces.end())
        {
            std::vector<std::string> parts;
            for (const Item* it : g->second)
            {
                const ToolPieceAttached* q = toolbar_piece(it);
                if (q && !q->group_text.empty())
                    return q->group_text;
                std::string t = words_of(q);
                if (!t.empty() && !toolbar_detail::has(parts, t))
                    parts.push_back(std::move(t));
            }
            if (g->second.size() > 1 && !parts.empty())
            {
                std::string out;
                for (size_t i = 0; i < parts.size(); ++i)
                    out += (i ? ", " : "") + parts[i];
                return out;
            }
        }
    }
    const std::string t = words_of(p);
    return t.empty() ? k : t;
}
