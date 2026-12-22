# v5 stage 4: fills_along() calls stretches(), which is defined further down.
import sys
sys.path.insert(0, 'tests/runtime-layout')
from patchlib import patch
patch('dil/compiler/dil_sema.cpp', [(
"std::string literal_of(const Element& e, const char* name, const char* fallback);\n\n// Whether a layout child may take a share",
"std::string literal_of(const Element& e, const char* name, const char* fallback);\nbool        stretches(const Element& e);\n\n// Whether a layout child may take a share")])
