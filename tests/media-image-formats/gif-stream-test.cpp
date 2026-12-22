// Checks the frame-at-a-time GIF reader (open_gif) against Pillow, and against
// decode_gif, on animations that clear to the background and that put back
// what was underneath -- the disposals a reader holding one canvas has to get
// right without the frames before.
//
//   tests\media-image-formats\gif-stream-test.ps1

#include "dil/runtime/dil_gif.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fstream>
#include <string>
#include <vector>

namespace {

int checks = 0, failures = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (ok)
        return;
    ++failures;
    printf("FAIL %s\n", what.c_str());
}

bool read_file(const std::string& path, std::vector<unsigned char>& out)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize((size_t)(n > 0 ? n : 0));
    const size_t got = n > 0 ? fread(out.data(), 1, (size_t)n, f) : 0;
    fclose(f);
    return got == out.size();
}

void one(const std::string& dir, const std::string& name)
{
    const std::string base = dir + "/" + name;
    std::ifstream txt(base + ".txt");
    int w = 0, h = 0, n = 0;
    txt >> w >> h >> n;

    std::vector<unsigned char> file;
    if (!read_file(base + ".gif", file))
    {
        check(false, name + ": cannot read the file");
        return;
    }
    std::string err;
    std::unique_ptr<dil::FrameReader> r = dil::open_gif(file.data(), file.size(), err);
    check(r != nullptr, name + ": open " + err);
    if (!r)
        return;
    check(r->width() == w && r->height() == h && r->frame_count() == n, name + ": size and frames");

    std::vector<dil::GifFrame> all;
    int dw = 0, dh = 0;
    check(dil::decode_gif(file.data(), file.size(), all, dw, dh, err), name + ": decode_gif " + err);

    std::vector<std::vector<unsigned char>> want((size_t)n);
    for (int i = 0; i < n; ++i)
        read_file(base + "." + std::to_string(i) + ".rgba", want[(size_t)i]);

    // Twice round, so the wrap from the last frame to the first is checked.
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < n; ++i)
        {
            const std::string what = name + " frame " + std::to_string(i) + (pass ? " (again)" : "");
            if (!r->next(err))
            {
                check(false, what + ": " + err);
                return;
            }
            check(r->index() == i, what + ": index");
            const bool same = want[(size_t)i].size() == (size_t)w * h * 4 &&
                              memcmp(r->canvas(), want[(size_t)i].data(), want[(size_t)i].size()) == 0;
            check(same, what + ": as Pillow composes it");
            if (!same && pass == 0 && want[(size_t)i].size() == (size_t)w * h * 4)
                for (size_t k = 0; k < want[(size_t)i].size(); k += 4)
                    if (memcmp(r->canvas() + k, want[(size_t)i].data() + k, 4) != 0)
                    {
                        const unsigned char* g = r->canvas() + k;
                        const unsigned char* e = want[(size_t)i].data() + k;
                        printf("  first difference at (%d, %d): %d %d %d %d, Pillow %d %d %d %d\n",
                               (int)(k / 4 % (size_t)w), (int)(k / 4 / (size_t)w), g[0], g[1], g[2], g[3],
                               e[0], e[1], e[2], e[3]);
                        break;
                    }
            if (i < (int)all.size())
                check(memcmp(r->canvas(), all[(size_t)i].rgba.data(), all[(size_t)i].rgba.size()) == 0,
                      what + ": as decode_gif has it");
        }

    // Seeking backwards replays from the start; forwards composes the frames
    // in between.
    for (int target : { n - 1, 2, 0, 4, 1 })
    {
        if (target >= n)
            continue;
        check(r->seek(target, err), name + ": seek " + err);
        check(memcmp(r->canvas(), want[(size_t)target].data(), want[(size_t)target].size()) == 0,
              name + ": frame " + std::to_string(target) + " after a seek");
    }
    printf("%s %s\n", "done", name.c_str());
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        printf("usage: gif-stream-test <dir made by make-gifs-disposal.py>\n");
        return 2;
    }
    std::ifstream list(std::string(argv[1]) + "/list.txt");
    std::string name;
    while (std::getline(list, name))
        if (!name.empty())
            one(argv[1], name);
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
