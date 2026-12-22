# Test fonts

Fonts the text-layout and input tests load by path. They are test data only: no app or
sample ships them.

| File | Font | Licence |
|---|---|---|
| `opensans.ttf` | Open Sans 1.10 (TrueType, with kerning) | Apache License 2.0, `LICENSE-Apache-2.0.txt`. "Digitized data copyright © 2010-2011, Google Corporation." |
| `freesolid6.otf` | Font Awesome 6.6.0 Free Solid (CFF) | SIL Open Font License 1.1, `OFL.txt`. Copyright (c) Font Awesome (Fonticons, Inc.). |

The two cover both outline formats: `font_subset_dtest.cpp` cuts each, and `kern_dtest.cpp`
reads Open Sans's kerning.
