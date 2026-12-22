"""dilc: an instance's content refill keeps the component's own children
wherever they are.

dil_clear_content_() cut the container back to its first N children (N
counted the first time). An EditableToolBar's row is put in the user's order
by a hook, so after an order its own ⋯ and ☰ were no longer the first two:
an app Repeater among the bar's pieces refilled the row and kept two of the
app's pieces instead. Now the first N are remembered by address and kept,
in the order they are in; without a hook that is exactly what resize() kept.
Run once from the repo root.
"""
import sys

P = "dil/compiler/dil_emit.cpp"

OLD = r'''                 "    void dil_clear_content_()\n"
                 "    {\n"
                 "        if (dil_own_content_ == (size_t)-1)\n"
                 "            dil_own_content_ = " << c.default_container->var << ".children.size();\n"
                 "        " << c.default_container->var << ".children.resize(dil_own_content_);\n"
                 "        dil::relayout(&" << c.default_container->var << ");\n"
                 "    }\n"
                 "    size_t dil_own_content_ = (size_t)-1;\n";'''

NEW = r'''                 "    // (Kept by address, where they are: an order hook -- an\n"
                 "    // EditableToolBar's -- may have moved them from the front.)\n"
                 "    void dil_clear_content_()\n"
                 "    {\n"
                 "        auto& k_ = " << c.default_container->var << ".children;\n"
                 "        if (!dil_own_counted_)\n"
                 "        {\n"
                 "            dil_own_content_.assign(k_.begin(), k_.end());\n"
                 "            dil_own_counted_ = true;\n"
                 "        }\n"
                 "        size_t n_ = 0;\n"
                 "        for (size_t i_ = 0; i_ < k_.size(); ++i_)\n"
                 "            for (dil::Item* o_ : dil_own_content_)\n"
                 "                if (o_ == k_[i_])\n"
                 "                {\n"
                 "                    k_[n_++] = k_[i_];\n"
                 "                    break;\n"
                 "                }\n"
                 "        k_.resize(n_);\n"
                 "        dil::relayout(&" << c.default_container->var << ");\n"
                 "    }\n"
                 "    std::vector<dil::Item*> dil_own_content_;\n"
                 "    bool dil_own_counted_ = false;\n";'''


def main():
    s = open(P, encoding="utf-8", newline="").read()
    if s.count(OLD) != 1:
        sys.exit("expected one match, found %d" % s.count(OLD))
    s = s.replace(OLD, NEW)
    open(P, "w", encoding="utf-8", newline="").write(s)
    print("patched", P)


if __name__ == "__main__":
    main()
