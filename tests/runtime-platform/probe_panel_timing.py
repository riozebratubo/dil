# Temporary: times the preview panel's first frames (setters, build) to find
# why MainScreen takes ~15 s to show. Run with --undo to take it out again.
import sys

p = 'dil/preview/dil_preview.cpp'
s = open(p, encoding='utf-8').read()
A = "    panel->set_componentName(panelui::component_name());\n"
B = "    panel->build(pf.ctx);\n"
TA = "    const double probe_t0 = now_seconds();   // PROBE\n"
TB = ("    const double probe_t1 = now_seconds();   // PROBE\n"
      "    panel->build(pf.ctx);\n"
      "    { static int probe_n = 0; if (probe_n++ < 4) fprintf(stderr, \"PROBE panel: setters %.1f ms, build %.1f ms\\n\", (probe_t1 - probe_t0) * 1000.0, (now_seconds() - probe_t1) * 1000.0); }   // PROBE\n")
if '--undo' in sys.argv:
    s = s.replace(TA, '').replace(TB, B)
else:
    assert s.count(A) == 1 and s.count(B) == 1
    s = s.replace(A, TA + A).replace(B, TB)
open(p, 'w', encoding='utf-8').write(s)
print('ok')
