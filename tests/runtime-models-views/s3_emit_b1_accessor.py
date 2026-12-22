"""v9 stage 3, B1: no container accessor for the root, or under a name the
component base already uses."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''            if (el->id.empty() || el->owning_repeat || el->instance_of || el->pseudo || el->repeat ||
                el->kind == "Loader" || !holds_children(el->kind))
                continue;
            bool taken = false;''', r'''            if (el->id.empty() || el->owning_repeat || el->instance_of || el->pseudo || el->repeat ||
                el->kind == "Loader" || !holds_children(el->kind) || !el->parent)
                continue;
            bool taken = el->id == "root" || el->id == "build" || el->id == "create" ||
                         el->id == "destroy" || el->id == "type_name" || el->id == "type_info";''')
e.save()
print('ok')
