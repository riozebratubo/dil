import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('dil/compiler/dil_sema.cpp')
p.rep(r'''        const Type& rt = rep->row_type;
        if (rt.kind == TypeKind::Struct && rt.st)''', r'''        const Type& rt = rep->row_type;
        if (rt.kind == TypeKind::Unknown)
        {
            e.type = Type::Unknown;   // the model was already reported
            return true;
        }
        if (rt.kind == TypeKind::Struct && rt.st)''')
p.save()
