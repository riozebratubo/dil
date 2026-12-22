"""v9 stage 5, slice E: a tree<T> property is polled as a model<T> one is -- which
tree, and its revision -- so TreeModelBase counts its notices too, and the poll
names the base each kind of property has."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

h = Patch('dil/runtime/dil_tree.h')
h.rep(r'''    void listen(TreeListener* l);
    void unlisten(TreeListener* l);
''', r'''    void listen(TreeListener* l);
    void unlisten(TreeListener* l);

    // Bumped by every notice, as a flat model's is.
    uint32_t revision() const { return revision_; }
''')
h.rep(r'''private:
    std::vector<TreeListener*> listeners_;
};''', r'''private:
    std::vector<TreeListener*> listeners_;
    uint32_t                   revision_ = 0;
};''')
h.save()

c = Patch('dil/runtime/dil_tree.cpp')
for name in ('inserted(const TreePath& parent, int first, int last)', 'removed(const TreePath& parent, int first, int last)'):
    c.rep('void TreeModelBase::' + name + '''
{
    if (last < first)
        return;''', 'void TreeModelBase::' + name + '''
{
    if (last < first)
        return;
    ++revision_;''')
c.rep(r'''void TreeModelBase::changed(const TreePath& node, uint64_t fields)
{
    if (fields == 0)
        return;''', r'''void TreeModelBase::changed(const TreePath& node, uint64_t fields)
{
    if (fields == 0)
        return;
    ++revision_;''')
c.rep(r'''void TreeModelBase::reset()
{''', r'''void TreeModelBase::reset()
{
    ++revision_;''')
c.save()

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''        for (const PropDecl& p : c.props)
            if (p.rev_slot >= 0)
                o << "    const dil::ModelBase* seen_model_" << p.name << "_ = nullptr;\n"''', r'''        for (const PropDecl& p : c.props)
            if (p.rev_slot >= 0)
                o << "    const dil::" << (p.type.kind == TypeKind::Tree ? "TreeModelBase" : "ModelBase")
                  << "* seen_model_" << p.name << "_ = nullptr;\n"''')
e.rep(r'''            o << "    {\n"
                 "        const dil::ModelBase* m_ = " << p.name << "_;\n"''', r'''            o << "    {\n"
                 "        const dil::" << (p.type.kind == TypeKind::Tree ? "TreeModelBase" : "ModelBase")
              << "* m_ = " << p.name << "_;\n"''')
e.save()
print('ok')
