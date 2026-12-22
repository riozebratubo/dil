"""v9 stage 3, B1: a list of handles is not something reflection carries."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''    case TypeKind::Enum:
    case TypeKind::Struct:
    case TypeKind::List:   return true;
    default:               return false;''', r'''    case TypeKind::Enum:
    case TypeKind::Struct: return true;
    case TypeKind::List:   return t.elem && reflected(*t.elem);   // not a list of handles
    default:               return false;''')
e.rep(r'''    static void collect(const Type& t, std::vector<Type>& out)
    {
        if (t.kind != TypeKind::Enum && t.kind != TypeKind::Struct && t.kind != TypeKind::List)
            return;''', r'''    static void collect(const Type& t, std::vector<Type>& out)
    {
        if (t.kind != TypeKind::Enum && t.kind != TypeKind::Struct && t.kind != TypeKind::List)
            return;
        if (!reflected(t))
            return;''')
e.save()
print('ok')
