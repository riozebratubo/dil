import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

edit('dil/compiler/dil_sema.cpp',
'''        std::vector<uint8_t> rgba;
        int         w = 0, h = 0;
        std::string why;
        if (!dil::decode_png(png.data(), png.size(), rgba, w, h, why))
        {
            d_.error(v.loc, "'" + file + "' cannot be read: " + why);
            return;
        }
''',
'''        // PNG is decoded here so that dilc can choose between the pixels and
        // the file; a JPEG or a GIF is always carried as it is -- a photo's
        // pixels are many times its file, and an animation is not one picture
        // at all -- so only its size is read out.
        std::vector<uint8_t> rgba;
        int         w = 0, h = 0;
        std::string why;
        bool        encoded_only = false;

        if (dil::is_jpeg(png.data(), png.size()))
        {
            std::vector<uint8_t> tmp;
            if (!dil::decode_jpeg(png.data(), png.size(), tmp, w, h, why))
            {
                d_.error(v.loc, "'" + file + "' cannot be read: " + why);
                return;
            }
            encoded_only = true;
        }
        else if (dil::is_gif(png.data(), png.size()))
        {
            std::vector<dil::GifFrame> frames;
            if (!dil::decode_gif(png.data(), png.size(), frames, w, h, why, 1))
            {
                d_.error(v.loc, "'" + file + "' cannot be read: " + why);
                return;
            }
            encoded_only = true;
        }
        else if (!dil::decode_png(png.data(), png.size(), rgba, w, h, why))
        {
            d_.error(v.loc, "'" + file + "' cannot be read: " + why);
            return;
        }
''')

edit('dil/compiler/dil_sema.cpp',
'''        const bool pixels = force == 'b' ? true
                          : force == 'l' ? false
                          : rgba.size() <= kAlwaysPixels ||
                            rgba.size() <= png.size() * (size_t)kFactor;''',
'''        if (encoded_only && force == 'b')
        {
            d_.error(v.loc, "'" + file + "' is a JPEG or a GIF, which DIL carries as it is; "
                            "decode: \\"build\\" is for a PNG");
            return;
        }
        const bool pixels = encoded_only ? false
                          : force == 'b' ? true
                          : force == 'l' ? false
                          : rgba.size() <= kAlwaysPixels ||
                            rgba.size() <= png.size() * (size_t)kFactor;''')

edit('dil/compiler/dil_sema.cpp',
'#include "dil/runtime/dil_png.h"',
'#include "dil/runtime/dil_gif.h"\n'
'#include "dil/runtime/dil_jpeg.h"\n'
'#include "dil/runtime/dil_png.h"')

edit('dil/compiler/CMakeLists.txt',
'''    ../runtime/dil_png.cpp''',
'''    ../runtime/dil_png.cpp
    ../runtime/dil_jpeg.cpp
    ../runtime/dil_gif.cpp''')

print('dilc images done')
