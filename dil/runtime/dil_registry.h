// DIL component registry: generated components, by name.
//
// `dilc --registry <out.cpp> a.dil b.dil ...` writes a table of every component
// those files declare, and defines
//
//     namespace <ns> { const dil::Registry& registry(); }
//
// to reach it. A host that cannot name the components' C++ types -- the desktop
// preview, loading whatever a .dil declares -- declares that function itself,
// looks a component up by name, creates it, and drives it through
// dil::Component.
//
// An app that names its component types directly, as src/main.cpp does, never
// includes this and pays nothing for it.
#pragma once

#include <string.h>

#include "dil/runtime/dil.h"

namespace dil {

struct ComponentInfo
{
    const char* name;           // as declared in the .dil, e.g. "MainScreen"
    const char* source;         // the .dil file that declares it
    Component* (*create)();     // allocated with new; delete it through Component
};

struct Registry
{
    const ComponentInfo* items = nullptr;
    int                  count = 0;

    const ComponentInfo* find(const char* name) const
    {
        for (int i = 0; i < count; ++i)
            if (strcmp(items[i].name, name) == 0)
                return &items[i];
        return nullptr;
    }
};

} // namespace dil
