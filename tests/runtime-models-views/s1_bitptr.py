import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('dil/runtime/dil.h')
p.rep(r'''template <class T>
bool remove_at(std::vector<T>& v, int i, int line)''', r'''// std::vector<bool> keeps bits rather than bools, so there is no bool* to hand
// out: a write through an index into a list<bool> goes through this instead.
struct BitPtr
{
    std::vector<bool>* v = nullptr;
    size_t             i = 0;

    explicit operator bool() const { return v != nullptr; }
    std::vector<bool>::reference operator*() const { return (*v)[i]; }
};

inline BitPtr at_ptr(std::vector<bool>& v, int i, int line)
{
    if (i >= 0 && (size_t)i < v.size())
        return BitPtr{ &v, (size_t)i };
    index_out_of_range(line, i, (int)v.size());
    return BitPtr{};
}

template <class T>
bool remove_at(std::vector<T>& v, int i, int line)''')
p.save()
p = Patch('dil/compiler/dil_emit.cpp')
p.rep(r'''                o << ind << "if (auto* " << next << " = dil::at_ptr(*" << ptr << ", "''',
      r'''                // `auto`, not `auto*`: a list<bool>'s element is a dil::BitPtr.
                o << ind << "if (auto " << next << " = dil::at_ptr(*" << ptr << ", "''')
p.save()
