# v6 stage 3, compiler: the Flickable element.
#
#   python tests/runtime-input/stage3_flickable.py   (after stage3_bars.py)
#
# contentX and contentY are read and assigned the way a ScrollView's offset is:
# a polled scroll slot, and a handler-only write. contentWidth and contentHeight
# are written as plain values -- not layout, so `contentHeight: column.height`
# is no cycle -- and read back as the content's effective size. What a Flickable
# reports as it moves is polled, as a pointer handler's readings are. Children
# are placed as an Item places them, and move with the content.
from patchlib import patch, patch_multi

TABLES = r'''// Flickable: content bigger than what shows. contentWidth and contentHeight say
// how big it is; not written, it is the children's extent. Neither is layout for
// what surrounds the Flickable -- it takes the room it is given -- and the
// runtime re-places its content when either changes, so `contentHeight:
// column.height + 20` is not a cycle. The deceleration and the velocity are dp,
// scaled by the runtime.
const PropSpec kFlickable[] = {
    { "contentWidth",         TypeKind::Real,   true,  false, Sink::Field,        "content_width"          },
    { "contentHeight",        TypeKind::Real,   true,  false, Sink::Field,        "content_height"         },
    { "boundsBehavior",       TypeKind::String, false, false, Sink::BoundsEnum,   "bounds_behavior"        },
    { "flickableDirection",   TypeKind::String, false, false, Sink::FlickDirEnum, "flickable_direction"    },
    { "flickDeceleration",    TypeKind::Real,   false, false, Sink::Field,        "flick_deceleration"     },
    { "maximumFlickVelocity", TypeKind::Real,   false, false, Sink::Field,        "maximum_flick_velocity" },
    { "interactive",          TypeKind::Bool,   false, false, Sink::Field,        "interactive"            },
};

// What a Flickable, and a ScrollView, report as the content moves.
const PropSpec kFlickState[] = {
    { "atXBeginning",           TypeKind::Bool, false, false, Sink::Poll, "at_x_beginning()"       },
    { "atXEnd",                 TypeKind::Bool, false, false, Sink::Poll, "at_x_end()"             },
    { "atYBeginning",           TypeKind::Bool, false, false, Sink::Poll, "at_y_beginning()"       },
    { "atYEnd",                 TypeKind::Bool, false, false, Sink::Poll, "at_y_end()"             },
    { "moving",                 TypeKind::Bool, false, false, Sink::Poll, "moving()"               },
    { "movingHorizontally",     TypeKind::Bool, false, false, Sink::Poll, "moving_h()"             },
    { "movingVertically",       TypeKind::Bool, false, false, Sink::Poll, "moving_v()"             },
    { "flicking",               TypeKind::Bool, false, false, Sink::Poll, "flicking()"             },
    { "flickingHorizontally",   TypeKind::Bool, false, false, Sink::Poll, "flicking_h()"           },
    { "flickingVertically",     TypeKind::Bool, false, false, Sink::Poll, "flicking_v()"           },
    { "dragging",               TypeKind::Bool, false, false, Sink::Poll, "dragging()"             },
    { "draggingHorizontally",   TypeKind::Bool, false, false, Sink::Poll, "dragging_h()"           },
    { "draggingVertically",     TypeKind::Bool, false, false, Sink::Poll, "dragging_v()"           },
    { "horizontalVelocity",     TypeKind::Real, true,  false, Sink::Poll, "horizontal_velocity()"  },
    { "verticalVelocity",       TypeKind::Real, true,  false, Sink::Poll, "vertical_velocity()"    },
    { "visibleArea.xPosition",  TypeKind::Real, false, false, Sink::Poll, "visible_x_position()"   },
    { "visibleArea.widthRatio", TypeKind::Real, false, false, Sink::Poll, "visible_width_ratio()"  },
    { "visibleArea.yPosition",  TypeKind::Real, false, false, Sink::Poll, "visible_y_position()"   },
    { "visibleArea.heightRatio", TypeKind::Real, false, false, Sink::Poll, "visible_height_ratio()" },
};

'''

WORDS = r'''// `boundsBehavior`: Flickable.StopAtBounds and the rest, or the same words as
// strings.
std::string bounds_word(const Expr& v)
{
    auto known = [](const std::string& t) {
        return t == "stopAtBounds" || t == "dragOverBounds" || t == "overshootBounds" ||
               t == "dragAndOvershootBounds";
    };
    if (v.kind == ExprKind::StringLit)
        return known(v.text) ? v.text : std::string();
    if (v.kind != ExprKind::Member || v.a.empty() || v.a[0]->kind != ExprKind::Ident)
        return std::string();
    if (v.a[0]->text != "Flickable")
        return std::string();
    std::string n = v.text;
    if (n.empty())
        return std::string();
    n[0] = (char)tolower((unsigned char)n[0]);
    return known(n) ? n : std::string();
}

// `flickableDirection`: Flickable.AutoFlickDirection, HorizontalFlick,
// VerticalFlick or HorizontalAndVerticalFlick, or "auto", "horizontal",
// "vertical" and "horizontalAndVertical".
std::string flick_dir_word(const Expr& v)
{
    if (v.kind == ExprKind::StringLit)
        return (v.text == "auto" || v.text == "horizontal" || v.text == "vertical" ||
                v.text == "horizontalAndVertical") ? v.text : std::string();
    if (v.kind != ExprKind::Member || v.a.empty() || v.a[0]->kind != ExprKind::Ident)
        return std::string();
    if (v.a[0]->text != "Flickable")
        return std::string();
    if (v.text == "AutoFlickDirection")         return "auto";
    if (v.text == "HorizontalFlick")            return "horizontal";
    if (v.text == "VerticalFlick")              return "vertical";
    if (v.text == "HorizontalAndVerticalFlick") return "horizontalAndVertical";
    return std::string();
}

'''

# ---- the sinks -----------------------------------------------------------------------
patch('dil/compiler/dil_sema.h', [
    ("    BarPolicyEnum, // a scroll bar's policy: ScrollBar.AsNeeded ... -> dil::ScrollBar::Policy\n",
     "    BarPolicyEnum, // a scroll bar's policy: ScrollBar.AsNeeded ... -> dil::ScrollBar::Policy\n"
     "    BoundsEnum,    // boundsBehavior: Flickable.StopAtBounds ... -> dil::Flickable::Bounds\n"
     "    FlickDirEnum,  // flickableDirection: Flickable.VerticalFlick ... -> dil::Flickable::Direction\n"),
])

# ---- sema ----------------------------------------------------------------------------
patch('dil/compiler/dil_sema.cpp', [
    ("template <size_t N>\nconst PropSpec* look(const PropSpec (&table)[N], const std::string& name)",
     TABLES + "template <size_t N>\nconst PropSpec* look(const PropSpec (&table)[N], const std::string& name)"),

    ("// A scroll bar's `policy`: ScrollBar.AsNeeded, AlwaysOff or AlwaysOn, or the\n",
     WORDS + "// A scroll bar's `policy`: ScrollBar.AsNeeded, AlwaysOff or AlwaysOn, or the\n"),

    # lookup
    ("    if (kind == \"DropArea\")\n"
     "    {\n"
     "        if (const PropSpec* p = look(kDropArea, name)) return p;\n"
     "        return look(kFree, name);\n"
     "    }\n",
     "    if (kind == \"DropArea\")\n"
     "    {\n"
     "        if (const PropSpec* p = look(kDropArea, name)) return p;\n"
     "        return look(kFree, name);\n"
     "    }\n"
     "    // Children placed as an Item places them, and a background as a container has.\n"
     "    if (kind == \"Flickable\")\n"
     "    {\n"
     "        if (const PropSpec* p = look(kFlickable, name)) return p;\n"
     "        if (const PropSpec* p = look(kFlickState, name)) return p;\n"
     "        if (const PropSpec* p = look(kFree, name)) return p;\n"
     "        return look(kPanel, name);\n"
     "    }\n"),

    ("    if (kind == \"ScrollView\")\n"
     "    {\n"
     "        if (const PropSpec* p = look(kScrollView, name)) return p;\n",
     "    if (kind == \"ScrollView\")\n"
     "    {\n"
     "        if (const PropSpec* p = look(kScrollView, name)) return p;\n"
     "        // A ScrollView is a Flickable: it reports what one reports.\n"
     "        if (const PropSpec* p = look(kFlickState, name)) return p;\n"
     "        if (name == \"interactive\") return look(kFlickable, name);\n"),

    ("    return kind == \"MouseArea\" || kind == \"DropArea\" ||\n",
     "    return kind == \"MouseArea\" || kind == \"DropArea\" || kind == \"Flickable\" ||\n"),

    ("    return kind == \"Item\" || kind == \"Rectangle\" || kind == \"MouseArea\" ||\n"
     "           kind == \"DropArea\";\n",
     "    return kind == \"Item\" || kind == \"Rectangle\" || kind == \"MouseArea\" ||\n"
     "           kind == \"DropArea\" || kind == \"Flickable\";\n"),

    ("    if (kind == \"ScrollIndicator\")  return \"dil::ScrollIndicator\";\n",
     "    if (kind == \"ScrollIndicator\")  return \"dil::ScrollIndicator\";\n"
     "    if (kind == \"Flickable\")        return \"dil::Flickable\";\n"),

    # names that are not in a table
    ("    if (kind_of(el) == \"ScrollView\" && (n == \"offset\" || n == \"contentWidth\" || n == \"contentHeight\"))\n"
     "        return true;\n",
     "    if (kind_of(el) == \"ScrollView\" && (n == \"offset\" || n == \"contentWidth\" || n == \"contentHeight\"))\n"
     "        return true;\n"
     "    if (kind_of(el) == \"Flickable\" && (n == \"contentX\" || n == \"contentY\"))\n"
     "        return true;\n"),

    ("    void unknown_property(Loc loc, const Element& e, const std::string& name)\n"
     "    {\n",
     "    void unknown_property(Loc loc, const Element& e, const std::string& name)\n"
     "    {\n"
     "        if ((name == \"contentX\" || name == \"contentY\") && kind_of(e) == \"Flickable\")\n"
     "        {\n"
     "            d_.error(loc, \"'\" + name + \"' is where the content is, which a finger changes; \"\n"
     "                          \"set it from a handler, as in Component.onCompleted: { \" +\n"
     "                          (e.id.empty() ? std::string(\"flick\") : e.id) + \".\" + name + \" = 100 }\");\n"
     "            return;\n"
     "        }\n"),

    # one scroll slot for each
    ("            if (kind_of(*e) != \"ScrollView\")\n"
     "                continue;\n"
     "            Slot s;\n",
     "            if (kind_of(*e) != \"ScrollView\" && kind_of(*e) != \"Flickable\")\n"
     "                continue;\n"
     "            Slot s;\n"),

    # reads
    ("        if (kind_of(el) == \"ScrollView\" &&\n"
     "            (name == \"offset\" || name == \"contentWidth\" || name == \"contentHeight\"))\n"
     "        {\n"
     "            e.ref      = Ref::Scroll;\n",
     "        // Where a Flickable's content is, polled after every frame, and how big it\n"
     "        // is, which is also where its children reach.\n"
     "        if (kind_of(el) == \"Flickable\" &&\n"
     "            (name == \"contentX\" || name == \"contentY\" || name == \"contentWidth\" ||\n"
     "             name == \"contentHeight\"))\n"
     "        {\n"
     "            e.ref      = Ref::Scroll;\n"
     "            e.ref_elem = &el;\n"
     "            e.ref_what = name == \"contentX\" ? 'x' : name == \"contentY\" ? 'y'\n"
     "                       : name == \"contentWidth\" ? 'w' : 'h';\n"
     "            if (s)\n"
     "            {\n"
     "                s->deps.push_back(0);\n"
     "                s->deps.push_back(scroll_slot_.at(&el));\n"
     "                if (e.ref_what == 'w' || e.ref_what == 'h')\n"
     "                    s->geo_reads.push_back({ &el, e.ref_what == 'w' ? 'W' : 'H' });\n"
     "            }\n"
     "            e.type = Type::Real;\n"
     "            return true;\n"
     "        }\n"
     "\n"
     "        if (kind_of(el) == \"ScrollView\" &&\n"
     "            (name == \"offset\" || name == \"contentWidth\" || name == \"contentHeight\"))\n"
     "        {\n"
     "            e.ref      = Ref::Scroll;\n"),

    # writes
    ("    static bool writable(const Element& el, const std::string& n)\n"
     "    {\n",
     "    static bool writable(const Element& el, const std::string& n)\n"
     "    {\n"
     "        if (!el.instance_of && kind_of(el) == \"Flickable\" && (n == \"contentX\" || n == \"contentY\"))\n"
     "            return true;\n"),

    ("        if (kind_of(*el) == \"ScrollView\" && name == \"offset\")\n"
     "        {\n",
     "        if (kind_of(*el) == \"Flickable\" && (name == \"contentX\" || name == \"contentY\"))\n"
     "        {\n"
     "            s.tgt  = Target::Scroll;\n"
     "            s.name = name;\n"
     "            wrote(env, \"scrolls '\" + element_name(*el) + \"'\");\n"
     "            Env len    = env;\n"
     "            len.length = true;\n"
     "            const Type got = check(*s.value, len, Type::Real);\n"
     "            require_assignable(got, Type::Real, s.value->loc, \"'\" + name + \"'\");\n"
     "            reject_percent(*s.value);\n"
     "            return;\n"
     "        }\n"
     "\n"
     "        if (kind_of(*el) == \"ScrollView\" && name == \"offset\")\n"
     "        {\n"),

    # the literal words
    ("        if (spec.sink == Sink::BarPolicyEnum)\n",
     "        if (spec.sink == Sink::BoundsEnum)\n"
     "        {\n"
     "            a.literal = bounds_word(v);\n"
     "            if (a.literal.empty())\n"
     "                d_.error(v.loc, \"'boundsBehavior' takes Flickable.StopAtBounds, \"\n"
     "                                \"Flickable.DragOverBounds, Flickable.OvershootBounds or \"\n"
     "                                \"Flickable.DragAndOvershootBounds, or the same words as strings, \"\n"
     "                                \"written literally\");\n"
     "            return;\n"
     "        }\n"
     "        if (spec.sink == Sink::FlickDirEnum)\n"
     "        {\n"
     "            a.literal = flick_dir_word(v);\n"
     "            if (a.literal.empty())\n"
     "                d_.error(v.loc, \"'flickableDirection' takes Flickable.AutoFlickDirection, \"\n"
     "                                \"Flickable.HorizontalFlick, Flickable.VerticalFlick or \"\n"
     "                                \"Flickable.HorizontalAndVerticalFlick, or \\\"auto\\\", \"\n"
     "                                \"\\\"horizontal\\\", \\\"vertical\\\" or \\\"horizontalAndVertical\\\", \"\n"
     "                                \"written literally\");\n"
     "            return;\n"
     "        }\n"
     "        if (spec.sink == Sink::BarPolicyEnum)\n"),

    ("            spec->sink == Sink::ButtonsEnum || spec->sink == Sink::VertEnum ||\n"
     "            spec->sink == Sink::BarPolicyEnum)\n"
     "        {\n"
     "            literal_value(e, a, *spec);\n",
     "            spec->sink == Sink::ButtonsEnum || spec->sink == Sink::VertEnum ||\n"
     "            spec->sink == Sink::BarPolicyEnum || spec->sink == Sink::BoundsEnum ||\n"
     "            spec->sink == Sink::FlickDirEnum)\n"
     "        {\n"
     "            literal_value(e, a, *spec);\n"),

    ("            spec->sink == Sink::ButtonsEnum || spec->sink == Sink::VertEnum ||\n"
     "            spec->sink == Sink::BarPolicyEnum)\n"
     "        {\n"
     "            d_.error(e.loc, \"'\" + name + \"' cannot be read; it only takes a literal\");\n",
     "            spec->sink == Sink::ButtonsEnum || spec->sink == Sink::VertEnum ||\n"
     "            spec->sink == Sink::BarPolicyEnum || spec->sink == Sink::BoundsEnum ||\n"
     "            spec->sink == Sink::FlickDirEnum)\n"
     "        {\n"
     "            d_.error(e.loc, \"'\" + name + \"' cannot be read; it only takes a literal\");\n"),

    ("               spec->sink != Sink::VertEnum && spec->sink != Sink::BarPolicyEnum;\n",
     "               spec->sink != Sink::VertEnum && spec->sink != Sink::BarPolicyEnum &&\n"
     "               spec->sink != Sink::BoundsEnum && spec->sink != Sink::FlickDirEnum;\n"),

    # the layout model: a Flickable's own size is not its content's...
    ("            else if (is_free(kind_of(e)))\n"
     "            {\n"
     "                // The extent of the children: each one's measured size, pushed\n",
     "            else if (is_free(kind_of(e)) && kind_of(e) != \"Flickable\")\n"
     "            {\n"
     "                // The extent of the children: each one's measured size, pushed\n"),

    # ...and where its children are moves with the content
    ("                // Its own x and y from the parent's corner at its own size, or\n"
     "                // the lines it follows, per axis.\n"
     "                place_axis(g, e, *p, true);\n"
     "                place_axis(g, e, *p, false);\n",
     "                // Its own x and y from the parent's corner at its own size, or\n"
     "                // the lines it follows, per axis.\n"
     "                place_axis(g, e, *p, true);\n"
     "                place_axis(g, e, *p, false);\n"
     "\n"
     "                // Inside a Flickable, where a child is moves with the content.\n"
     "                if (parent_kind(*p) == \"Flickable\")\n"
     "                {\n"
     "                    g.slot(N(RX), scroll_slot_.at(p));\n"
     "                    g.slot(N(RY), scroll_slot_.at(p));\n"
     "                }\n"),

    ("        case 'W':\n"
     "            if (!kids(e).empty())\n"
     "                out.push_back(g.node(*kids(e)[0], MW));\n"
     "            break;\n"
     "        case 'H':\n"
     "            if (!kids(e).empty())\n"
     "                out.push_back(g.node(*kids(e)[0], MH));\n"
     "            break;\n",
     "        case 'W':\n"
     "        case 'H':\n"
     "        {\n"
     "            const bool wide = r.what == 'W';\n"
     "            if (kind_of(e) == \"Flickable\")\n"
     "            {\n"
     "                // The children's extent, or the size written.\n"
     "                for (const Element* ch : kids(e))\n"
     "                {\n"
     "                    out.push_back(g.node(*ch, wide ? MW : MH));\n"
     "                    const int at = slot_of(*ch, wide ? \"x\" : \"y\");\n"
     "                    if (at >= 0)\n"
     "                        out.push_back(g.leaf(at));\n"
     "                }\n"
     "                const int given = slot_of(e, wide ? \"contentWidth\" : \"contentHeight\");\n"
     "                if (given >= 0)\n"
     "                    out.push_back(g.leaf(given));\n"
     "                break;\n"
     "            }\n"
     "            if (!kids(e).empty())\n"
     "                out.push_back(g.node(*kids(e)[0], wide ? MW : MH));\n"
     "            break;\n"
     "        }\n"),
])

# ---- emission ------------------------------------------------------------------------
patch('dil/compiler/dil_emit.cpp', [
    ("// Whether anything is polled after tick(): a scroll position, or an\n",
     "// What generated code compares, frame to frame, to see that something scrolled:\n"
     "// a ScrollView's offset, or a Flickable's serial, which moves on either axis.\n"
     "const char* scroll_probe(const Element& e)\n"
     "{\n"
     "    return e.kind == \"Flickable\" ? \".scroll_serial()\" : \".offset()\";\n"
     "}\n"
     "\n"
     "// Whether anything is polled after tick(): a scroll position, or an\n"),

    ("            if (e.ref_what == 'o')\n"
     "                return \"(\" + v + \".offset() / c.scale)\";\n",
     "            if (e.ref_what == 'o')\n"
     "                return \"(\" + v + \".offset() / c.scale)\";\n"
     "            if (e.ref_what == 'x' || e.ref_what == 'y')\n"
     "                return \"(\" + v + (e.ref_what == 'x' ? \".content_x()\" : \".content_y()\") +\n"
     "                       \" / c.scale)\";\n"),

    ("        case Target::Scroll:\n"
     "            o << in << k.of(s.elem) << s.elem->var << \".set_offset(\"\n"
     "              << length_ex(*s.value, plain) << \");\\n\";\n",
     "        case Target::Scroll:\n"
     "            o << in << k.of(s.elem) << s.elem->var\n"
     "              << (s.name == \"contentX\" ? \".set_content_x(\"\n"
     "                  : s.name == \"contentY\" ? \".set_content_y(\" : \".set_offset(\")\n"
     "              << length_ex(*s.value, plain) << \");\\n\";\n"),

    ("        if (a.spec->sink == Sink::BarPolicyEnum)\n"
     "        {\n",
     "        if (a.spec->sink == Sink::BoundsEnum || a.spec->sink == Sink::FlickDirEnum)\n"
     "        {\n"
     "            std::string w = a.literal;\n"
     "            if (!w.empty())\n"
     "                w[0] = (char)toupper((unsigned char)w[0]);\n"
     "            o << \"    \" << element_item(e, \"\") << \".\" << a.spec->field << \" = dil::Flickable::\"\n"
     "              << (a.spec->sink == Sink::BoundsEnum ? \"Bounds::\" : \"Direction::\") << w << \";\\n\";\n"
     "            return;\n"
     "        }\n"
     "\n"
     "        if (a.spec->sink == Sink::BarPolicyEnum)\n"
     "        {\n"),
])

patch_multi('dil/compiler/dil_emit.cpp', [
    ('".offset() != seen_"', 'scroll_probe(*s.elem) << " != seen_"', 2),
    ('".offset();\\n"', 'scroll_probe(*s.elem) << ";\\n"', 2),
])

# ---- the runtime re-places content whose written size changed --------------------------
patch('dil/runtime/dil_flick.h', [
    ("    Motion h_, v_;\n"
     "    Size   content_{};\n"
     "    Rect   viewport_{};\n",
     "    Motion h_, v_;\n"
     "    Size   content_{};\n"
     "    Rect   viewport_{};\n"
     "\n"
     "    // contentWidth and contentHeight as they were when the content was last\n"
     "    // placed: a binding that changes either re-places it, without a layout pass.\n"
     "    float  placed_cw_ = -1.0f;\n"
     "    float  placed_ch_ = -1.0f;\n"),
])

patch('dil/runtime/dil_flick.cpp', [
    ("    content_.w = content_width >= 0.0f ? content_width : extent.w;\n"
     "    content_.h = content_height >= 0.0f ? content_height : extent.h;\n",
     "    content_.w = content_width >= 0.0f ? content_width : extent.w;\n"
     "    content_.h = content_height >= 0.0f ? content_height : extent.h;\n"
     "    placed_cw_ = content_width;\n"
     "    placed_ch_ = content_height;\n"),

    ("    if (h_.pos != h_.placed || v_.pos != v_.placed)\n"
     "    {\n"
     "        replace(c);\n",
     "    if (h_.pos != h_.placed || v_.pos != v_.placed ||\n"
     "        content_width != placed_cw_ || content_height != placed_ch_)\n"
     "    {\n"
     "        replace(c);\n"),

    ("void ScrollView::place_content(const Ctx& c)\n"
     "{\n"
     "    h_.placed = h_.pos;\n"
     "    v_.placed = v_.pos;\n",
     "void ScrollView::place_content(const Ctx& c)\n"
     "{\n"
     "    h_.placed  = h_.pos;\n"
     "    v_.placed  = v_.pos;\n"
     "    placed_cw_ = content_width;\n"
     "    placed_ch_ = content_height;\n"),
])
