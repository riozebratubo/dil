// dil::fs (dil/runtime/dil_fs.h): paths as text, asking, folders and files,
// in a folder of its own under the system's temporary one.
#include "fs_probe.dil.h"

#include "dil/runtime/dil_fs.h"
#include "dil/test/dil_test.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace fs = dil::fs;

namespace {

// A fresh, empty folder for one test, gone when the test is.
struct Scratch
{
    std::string dir;
    explicit Scratch(const char* name)
    {
        dir = fs::join(fs::temp_folder(), std::string("dil-fs-test-") + name);
        fs::remove_all(dir);
        fs::make_folders(dir);
    }
    ~Scratch() { fs::remove_all(dir); }
    std::string at(const std::string& name) const { return fs::join(dir, name); }
};

std::vector<std::string> names(std::vector<fs::Entry> entries)
{
    std::vector<std::string> out;
    for (const fs::Entry& e : entries)
        out.push_back(e.name + (e.folder ? "/" : ""));
    std::sort(out.begin(), out.end());
    return out;
}

using Strings = std::vector<std::string>;

} // namespace

DIL_TEST(FsPaths, join)
{
    COMPARE(fs::join("", "a.txt"), std::string("a.txt"));
    COMPARE(fs::join("dir", ""), std::string("dir"));
    COMPARE(fs::join("a/b", "c.txt"), std::string("a/b/c.txt"));
    COMPARE(fs::join("a/b/", "c.txt"), std::string("a/b/c.txt"));
    COMPARE(fs::join("a", "/abs/x"), std::string("/abs/x"));
#if defined(_WIN32)
    COMPARE(fs::join("C:\\a", "b"), std::string("C:\\a\\b"));
    COMPARE(fs::join("C:\\a\\", "b"), std::string("C:\\a\\b"));
    COMPARE(fs::join("a", "b"), std::string("a\\b"));
    COMPARE(fs::join("a", "D:\\x"), std::string("D:\\x"));
#else
    COMPARE(fs::join("a", "b"), std::string("a/b"));
#endif
}

DIL_TEST(FsPaths, parts)
{
    COMPARE(fs::parent("a/b/c.txt"), std::string("a/b"));
    COMPARE(fs::parent("a/b/"), std::string("a"));
    COMPARE(fs::parent("c.txt"), std::string());
    COMPARE(fs::parent("/"), std::string("/"));
    COMPARE(fs::parent("/c"), std::string("/"));
    COMPARE(fs::parent("a//b"), std::string("a"));
    COMPARE(fs::file_name("a/b/c.txt"), std::string("c.txt"));
    COMPARE(fs::file_name("a/b/"), std::string("b"));
    COMPARE(fs::file_name("c"), std::string("c"));
    COMPARE(fs::file_name("/"), std::string());
    COMPARE(fs::extension("a/photo.JPG"), std::string(".JPG"));
    COMPARE(fs::extension("archive.tar.gz"), std::string(".gz"));
    COMPARE(fs::extension("README"), std::string());
    COMPARE(fs::extension(".profile"), std::string());
    COMPARE(fs::extension("a.b/c"), std::string());
    COMPARE(fs::extension(".."), std::string());
    COMPARE(fs::stem("a/photo.JPG"), std::string("photo"));
    COMPARE(fs::stem(".profile"), std::string(".profile"));
    COMPARE(fs::stem("archive.tar.gz"), std::string("archive.tar"));
    VERIFY(fs::is_absolute("/x"));
    VERIFY(!fs::is_absolute("x/y"));
    VERIFY(!fs::is_absolute(""));
#if defined(_WIN32)
    COMPARE(fs::parent("C:\\x\\y"), std::string("C:\\x"));
    COMPARE(fs::parent("C:\\x"), std::string("C:\\"));
    COMPARE(fs::parent("C:\\"), std::string("C:\\"));
    COMPARE(fs::parent("\\\\server\\share\\a"), std::string("\\\\server\\share"));
    COMPARE(fs::parent("\\\\server\\share"), std::string("\\\\server\\share"));
    COMPARE(fs::file_name("C:\\x\\y.txt"), std::string("y.txt"));
    COMPARE(fs::file_name("C:\\"), std::string());
    VERIFY(fs::is_absolute("C:\\x"));
    VERIFY(fs::is_absolute("\\\\server\\share"));
    VERIFY(!fs::is_absolute("C:x"));
#endif
}

DIL_TEST(Fs, a_file_written_read_and_asked_about)
{
    Scratch s("file");
    const std::string p = s.at("note.txt");
    VERIFY(!fs::exists(p));
    COMPARE(fs::size(p), int64_t(-1));
    COMPARE(fs::modified(p), int64_t(0));

    std::string text = "kept";
    std::string why;
    VERIFY(!fs::read_file(p, text, &why));
    VERIFY(text.empty());
    VERIFY(why.find("note.txt") != std::string::npos);     // the path, then the system's words
    VERIFY(why.size() > p.size() + 2);

    VERIFY(fs::write_file(p, "one\r\ntwo\n"));
    VERIFY(fs::exists(p) && fs::is_file(p) && !fs::is_folder(p));
    COMPARE(fs::size(p), int64_t(9));                      // bytes as given: nothing translated
    VERIFY(fs::modified(p) > int64_t(1600000000000));      // a time of this decade, in ms
    VERIFY(fs::read_file(p, text));
    COMPARE(text, std::string("one\r\ntwo\n"));

    VERIFY(fs::append_file(p, "three"));
    VERIFY(fs::read_file(p, text));
    COMPARE(text, std::string("one\r\ntwo\nthree"));
    VERIFY(fs::write_file(p, ""));                         // replaces, to nothing
    COMPARE(fs::size(p), int64_t(0));
    VERIFY(fs::append_file(s.at("made.log"), "x"));        // made when missing
    COMPARE(fs::size(s.at("made.log")), int64_t(1));
}

DIL_TEST(Fs, bytes_of_every_value_and_a_big_file)
{
    Scratch s("bytes");
    std::string all;
    for (int i = 0; i < 256; ++i)
        all += (char)i;
    VERIFY(fs::write_file(s.at("all.bin"), all));
    std::string back;
    VERIFY(fs::read_file(s.at("all.bin"), back));
    VERIFY(back == all);

    std::string big(300000, 'x');                          // past the first piece read
    big[70000] = 'y';
    VERIFY(fs::write_file(s.at("big.bin"), big));
    VERIFY(fs::read_file(s.at("big.bin"), back));
    VERIFY(back == big);
}

DIL_TEST(Fs, a_name_outside_ascii)
{
    Scratch s("names");
    const std::string p = s.at("caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC.txt");   // an accent and two kanji
    VERIFY(fs::write_file(p, "ok"));
    VERIFY(fs::is_file(p));
    COMPARE(names(fs::list(s.dir)), (Strings{ "caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC.txt" }));
    std::string text;
    VERIFY(fs::read_file(p, text));
    COMPARE(text, std::string("ok"));
}

DIL_TEST(Fs, replace_file_leaves_nothing_beside)
{
    Scratch s("replace");
    const std::string p = s.at("settings.json");
    VERIFY(fs::replace_file(p, "{\"a\":1}"));
    VERIFY(fs::replace_file(p, "{\"a\":2}"));
    std::string text;
    VERIFY(fs::read_file(p, text));
    COMPARE(text, std::string("{\"a\":2}"));
    COMPARE(names(fs::list(s.dir)), (Strings{ "settings.json" }));
    // Into a folder that is not there: it fails, and says so.
    std::string why;
    VERIFY(!fs::replace_file(fs::join(s.at("missing"), "x.json"), "x", &why));
    VERIFY(!why.empty());
}

DIL_TEST(Fs, folders_made_listed_and_removed)
{
    Scratch s("folders");
    const std::string deep = fs::join(fs::join(s.at("a"), "b"), "c");
    VERIFY(fs::make_folders(deep));
    VERIFY(fs::make_folders(deep));                        // already there: fine
    VERIFY(fs::is_folder(deep) && !fs::is_file(deep));
    COMPARE(fs::size(deep), int64_t(-1));
    VERIFY(fs::write_file(fs::join(deep, "f.txt"), "12345"));
    VERIFY(fs::write_file(s.at("top.txt"), "1"));

    bool ok = false;
    const std::vector<fs::Entry> top = fs::list(s.dir, &ok);
    VERIFY(ok);
    COMPARE(names(top), (Strings{ "a/", "top.txt" }));
    const std::vector<fs::Entry> in = fs::list(deep);
    COMPARE(in.size(), size_t(1));
    COMPARE(in[0].name, std::string("f.txt"));
    COMPARE(in[0].size, int64_t(5));
    VERIFY(!in[0].folder);
    VERIFY(in[0].modified > int64_t(1600000000000));

    // An empty folder and one that is not there are told apart.
    VERIFY(fs::make_folders(s.at("empty")));
    VERIFY(fs::list(s.at("empty"), &ok).empty());
    VERIFY(ok);
    std::string why;
    VERIFY(fs::list(s.at("nowhere"), &ok, &why).empty());
    VERIFY(!ok);
    VERIFY(!why.empty());

    // A folder with something in it is not remove()'s to delete...
    VERIFY(!fs::remove(s.at("a"), &why));
    VERIFY(fs::is_folder(s.at("a")));
    // ...an empty one and a file are, and so is nothing at all.
    VERIFY(fs::remove(s.at("empty")));
    VERIFY(fs::remove(s.at("top.txt")));
    VERIFY(fs::remove(s.at("top.txt")));
    VERIFY(!fs::exists(s.at("top.txt")));
    // remove_all takes the tree.
    VERIFY(fs::remove_all(s.at("a")));
    VERIFY(!fs::exists(s.at("a")));
    VERIFY(fs::remove_all(s.at("a")));
    // A file where a folder is wanted.
    VERIFY(fs::write_file(s.at("file"), "x"));
    VERIFY(!fs::make_folders(fs::join(s.at("file"), "under"), &why));
}

DIL_TEST(Fs, copy_and_rename)
{
    Scratch s("copy");
    VERIFY(fs::write_file(s.at("a.txt"), "first"));
    VERIFY(fs::write_file(s.at("b.txt"), "second"));
    std::string text, why;

    VERIFY(!fs::copy_file(s.at("a.txt"), s.at("b.txt"), false, &why));   // there already
    VERIFY(!why.empty());
    VERIFY(fs::read_file(s.at("b.txt"), text));
    COMPARE(text, std::string("second"));
    VERIFY(fs::copy_file(s.at("a.txt"), s.at("b.txt")));
    VERIFY(fs::read_file(s.at("b.txt"), text));
    COMPARE(text, std::string("first"));
    VERIFY(fs::copy_file(s.at("a.txt"), s.at("c.txt"), false));
    VERIFY(!fs::copy_file(s.at("none.txt"), s.at("d.txt"), true, &why));
    VERIFY(!fs::exists(s.at("d.txt")));

    VERIFY(fs::write_file(s.at("b.txt"), "second"));
    VERIFY(fs::rename(s.at("a.txt"), s.at("b.txt")));                    // replaces
    VERIFY(!fs::exists(s.at("a.txt")));
    VERIFY(fs::read_file(s.at("b.txt"), text));
    COMPARE(text, std::string("first"));
    VERIFY(fs::make_folders(s.at("sub")));
    VERIFY(fs::rename(s.at("b.txt"), fs::join(s.at("sub"), "moved.txt")));
    VERIFY(fs::is_file(fs::join(s.at("sub"), "moved.txt")));
    VERIFY(!fs::rename(s.at("none.txt"), s.at("x.txt"), &why));
    VERIFY(!why.empty());
}

DIL_TEST(Fs, the_temporary_folder_is_one)
{
    const std::string t = fs::temp_folder();
    VERIFY(!t.empty());
    VERIFY(fs::is_folder(t));
    VERIFY(t.back() != '/' && t.back() != '\\');
}

#if defined(_WIN32)
// Past 260 characters, and with `/` for the separators.
DIL_TEST(Fs, a_long_path_and_forward_slashes)
{
    Scratch s("long");
    std::string dir = s.dir;
    for (int i = 0; i < 8; ++i)
        dir = fs::join(dir, std::string(40, (char)('a' + i)));
    VERIFY(dir.size() > 300);
    VERIFY(fs::make_folders(dir));
    const std::string p = fs::join(dir, "deep.txt");
    VERIFY(fs::write_file(p, "deep"));
    std::string text;
    VERIFY(fs::read_file(p, text));
    COMPARE(text, std::string("deep"));
    COMPARE(names(fs::list(dir)), (Strings{ "deep.txt" }));
    VERIFY(fs::remove_all(s.at(std::string(40, 'a'))));

    std::string slashed = s.dir;
    std::replace(slashed.begin(), slashed.end(), '\\', '/');
    VERIFY(fs::write_file(slashed + "/s.txt", "s"));
    VERIFY(fs::is_file(s.at("s.txt")));
    COMPARE(fs::join(slashed, "x"), slashed + "/x");
}

DIL_TEST(Fs, a_read_only_file_is_removed)
{
    Scratch s("readonly");
    const std::string p = s.at("locked.txt");
    VERIFY(fs::write_file(p, "x"));
    VERIFY(system(("attrib +R \"" + p + "\"").c_str()) == 0);
    VERIFY(fs::remove(p));
    VERIFY(!fs::exists(p));
}
#endif
