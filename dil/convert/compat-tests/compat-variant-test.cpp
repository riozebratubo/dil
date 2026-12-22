// qt2dil's conversions against Qt 6.12's (dil/convert/qt2dil_compat.h, the
// header every converted project includes), review 2026-11-04:
//   - Variant: a double read as an integer is rounded half away from zero, as
//     QMetaType's qIntegerConversionFromFPHelper does, and NaN is 0 with *ok
//     false (it truncated: QVariant(2.7).toInt() was 2 where Qt says 3);
//   - arg(): a negative field width pads on the right, a '0' fill keeps a
//     number's sign in front (QLocaleData::ZeroPadded), a string is padded
//     too, and an unsigned or a long past INT_MAX is not read as an int.
//
//   .\dil\convert\compat-tests\compat-variant-test.ps1
#include "dil_compat.h"

#include <cmath>
#include <cstdio>

namespace {

int g_failed = 0;

void expect(bool ok, const char* what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_failed;
}

} // namespace

int main()
{
    using dil_compat::Variant;
    expect(Variant(2.7).toInt() == 3, "Variant(2.7).toInt() == 3");
    expect(Variant(2.5).toInt() == 3, "Variant(2.5).toInt() == 3 (half away from zero)");
    expect(Variant(-2.5).toInt() == -3, "Variant(-2.5).toInt() == -3");
    expect(Variant(-2.4).toLongLong() == -2, "Variant(-2.4).toLongLong() == -2");
    expect(Variant(1e30).toLongLong() == INT64_MAX, "a huge double saturates");
    bool ok = true;
    expect(Variant(std::nan("")).toInt(&ok) == 0 && !ok, "NaN is 0 with ok false");
    ok = false;
    expect(Variant(3.0).toInt(&ok) == 3 && ok, "3.0 is 3 with ok true");
    expect(Variant(2.7).value<int>() == 3, "value<int>() rounds too");
    expect(Variant("2.7").toInt() == 0, "a string that is no integer is 0, as QString::toInt");

    using dil_compat::arg;
    expect(arg("[%1]", 42, 5) == "[   42]", "arg(42, 5) pads on the left");
    expect(arg("[%1]", 42, -5) == "[42   ]", "arg(42, -5) pads on the right");
    expect(arg("[%1]", -5, 4, 10, '0') == "[-005]", "arg(-5, 4, 10, '0') is -005");
    expect(arg("[%1]", std::string("ab"), 4) == "[  ab]", "a string is padded too");
    expect(arg("[%1]", std::string("ab"), -4, '*') == "[ab**]", "...on the right with its fill");
    expect(arg("%1", 3000000000u) == "3000000000", "an unsigned past INT_MAX stays unsigned");
    expect(arg("%1", 255, 0, 16) == "ff", "base 16");
    expect(arg("%1", 2.5, 6, 'f', 1, '0') == "0002.5", "a double zero-filled");

    // QString::number at its edges (review 2026-11-06): a number as long as
    // it comes out (into 64 bytes 1e70 in 'f' was cut short), a format letter
    // Qt does not have is 'g', and a base outside 2..36 is 10, as Qt takes it
    // (base 0 divided by zero; base 1 never finished).
    using dil_compat::number;
    expect(number(1e70, 'f', 2).size() == 74 && number(1e70, 'f', 2).substr(71) == ".00",
           "number(1e70, 'f', 2) is all 74 characters");
    expect(number(1.0 / 3.0, 'e', 80).size() == 86, "number(1/3, 'e', 80) is all 86 characters");
    expect(number(1.5, 'x') == "1.5", "an unknown format is 'g'");
    expect(number(255, 0) == "255", "base 0 is base 10");
    expect(number(255, 37) == "255", "base 37 is base 10");
    expect(number(255, 16) == "ff" && number(-255, 2) == "-11111111", "bases 16 and 2 as before");

    // QString::indexOf and replace(pos, n, after) at their edges (review 2026-11-04).
    using dil_compat::index_of;
    using dil_compat::replace_in_place;
    expect(index_of(std::string("abcabc"), std::string("abc"), -3) == 3, "indexOf: a negative from counts from the end");
    expect(index_of(std::string("abcabc"), 'a', -1) == -1 && index_of(std::string("abca"), 'a', -1) == 3,
           "indexOf(char, -1) looks at the last character only");
    expect(index_of(std::string("abc"), 'a', -10) == 0, "indexOf: a from before the start is the start");
    std::string r = "hello";
    expect(replace_in_place(r, 9, 2, "x") == "hello", "replace: a position past the end changes nothing");
    expect(replace_in_place(r, 3, 10, "p!") == "help!", "replace: a length past the end stops at the end");
    // Review 2026-11-06b: QString::insert past the end pads with spaces, and a
    // negative position changes nothing -- std::string::insert threw (an abort).
    std::string ins = "ab";
    expect(dil_compat::insert(ins, 4, std::string("c")) == "ab  c", "insert: a position past the end pads with spaces");
    expect(dil_compat::insert(ins, -1, std::string("x")) == "ab  c", "insert: a negative position changes nothing");
    expect(dil_compat::insert(ins, 1, std::string("-")) == "a-b  c", "insert: inside, as before");
    std::string lit = "xy";
    expect(dil_compat::insert(lit, 5, "z") == "xy   z", "insert: a literal past the end pads too");
    expect(dil_compat::insert(lit, 0, '>') == ">xy   z", "insert: a char at the front");
    std::string it_s = "bc";
    dil_compat::insert(it_s, it_s.begin(), 'a');   // a std::string's own insert at an iterator still reaches it
    expect(it_s == "abc", "insert: at an iterator, the member's");

    // Review 2026-11-04 (sixth pass): equal lists and maps were unequal, and a
    // number past int's range read as a good one (LONG_MAX, or cut down).
    expect(Variant(dil_compat::VariantList{ Variant(1), Variant("a") }) ==
               Variant(dil_compat::VariantList{ Variant(1), Variant("a") }),
           "two equal QVariantLists compare equal");
    expect(Variant(dil_compat::VariantList{ Variant(1) }) != Variant(dil_compat::VariantList{ Variant(2) }),
           "...and two different ones do not");
    dil_compat::VariantMap m1, m2;
    m1["k"] = Variant(2.5);
    m2["k"] = Variant(2.5);
    expect(Variant(m1) == Variant(m2), "two equal QVariantMaps compare equal");
    ok = true;
    expect(dil_compat::to_int(std::string("99999999999"), &ok) == 0 && !ok, "toInt past INT_MAX is 0, ok false");
    ok = true;
    expect(dil_compat::to_int(std::string("-2147483649"), &ok) == 0 && !ok, "toInt below INT_MIN is 0, ok false");
    ok = false;
    expect(dil_compat::to_int(std::string(" -2147483648 "), &ok) == INT32_MIN && ok, "toInt(INT_MIN) is good");
    ok = true;
    expect(dil_compat::to_uint(std::string("-1"), &ok) == 0u && !ok, "toUInt(-1) is 0, ok false");
    expect(dil_compat::to_uint(std::string("ffffffff"), &ok, 16) == 0xffffffffu && ok, "toUInt(ffffffff, 16)");
    ok = true;
    expect(dil_compat::to_longlong(std::string("99999999999999999999"), &ok) == 0 && !ok,
           "toLongLong past its range is 0, ok false");
    // toULongLong (review 2026-11-07): it went to toLongLong, so the top half of the range failed.
    ok = false;
    expect(dil_compat::to_ulonglong(std::string("18446744073709551615"), &ok) == 18446744073709551615ull && ok,
           "toULongLong(UINT64_MAX) is good");
    ok = true;
    expect(dil_compat::to_ulonglong(std::string("-1"), &ok) == 0ull && !ok, "toULongLong(-1) is 0, ok false");
    ok = true;
    expect(dil_compat::to_ulonglong(std::string("18446744073709551616"), &ok) == 0ull && !ok,
           "toULongLong past its range is 0, ok false");
    ok = false;
    expect(dil_compat::to_ulonglong(std::string(" ff "), &ok, 16) == 255ull && ok, "toULongLong(ff, 16), trimmed");
    // Review 2026-11-09. Paths are UTF-8, and a std::filesystem::path made from a std::string read them in the ANSI
    // code page on Windows; Dir's mkpath() and mkdir() were relative to the working directory.
    {
        namespace fs = std::filesystem;
        const std::string base = dil_compat::text_of(fs::temp_directory_path()) + "/compat-\xC3\xA9\xE4\xB8\xAD";
        dil_compat::Dir(base).removeRecursively();
        expect(dil_compat::Dir().mkpath(base) && fs::is_directory(dil_compat::path_of(base)), "mkpath takes a non-ANSI path");
        dil_compat::Dir d(base);
        expect(d.exists() && d.path() == base, "Dir gives its UTF-8 path back");
        expect(d.mkpath("sub/deep") && fs::is_directory(dil_compat::path_of(base + "/sub/deep")),
               "mkpath(relative) is under the directory");
        expect(d.mkdir("other") && fs::is_directory(dil_compat::path_of(base + "/other")), "mkdir(relative) is under it");
        const std::string name = d.filePath("sub/\xC3\xA9.tar.gz");
        expect(name == base + "/sub/\xC3\xA9.tar.gz", "filePath is UTF-8");
        {
            dil_compat::File f(name);
            expect(f.open(dil_compat::IODevice::WriteOnly), "a file opens under a non-ANSI folder");
            expect(f.write(std::string("hi")) == 2, "and takes what is written");
        }
        expect(dil_compat::File::exists(name), "File::exists finds it");
        dil_compat::File f(name);
        expect(f.size() == 2, "File::size finds it");
        expect(f.open(dil_compat::IODevice::ReadOnly) && f.readAll() == "hi", "it reads back");
        f.close();
        const dil_compat::FileInfo fi(name);
        expect(fi.exists() && fi.isFile(), "FileInfo finds it");
        expect(fi.fileName() == "\xC3\xA9.tar.gz", "FileInfo::fileName is UTF-8");
        expect(fi.completeBaseName() == "\xC3\xA9.tar", "FileInfo::completeBaseName is UTF-8");
        expect(fi.suffix() == "gz", "FileInfo::suffix");
        expect(dil_compat::File::copy(name, name + ".bak") && dil_compat::File::exists(name + ".bak"), "File::copy");
        expect(dil_compat::File::rename(name + ".bak", name + ".moved") && dil_compat::File::exists(name + ".moved"), "File::rename");
        expect(dil_compat::File::remove(name + ".moved") && !dil_compat::File::exists(name + ".moved"), "File::remove");
        expect(d.removeRecursively() && !d.exists(), "removeRecursively");
    }
    expect(dil_compat::Dir::cleanPath("a/b/") == "a/b", "cleanPath drops a trailing slash");
    expect(dil_compat::Dir::cleanPath("a//b/../c") == "a/c", "cleanPath");
    expect(dil_compat::Dir::cleanPath("/") == "/", "cleanPath keeps a root");

    // Whole of Unicode, not byte by byte.
    expect(dil_compat::to_upper(std::string("a\xC3\xA7\xC3\xA3o")) == "A\xC3\x87\xC3\x83O", "toUpper past ASCII");
    expect(dil_compat::to_lower(std::string("A\xC3\x87\xC3\x83O")) == "a\xC3\xA7\xC3\xA3o", "toLower past ASCII");

    // QString::mid before the start (QContainerImplHelper::mid).
    expect(dil_compat::mid("abcd", -1) == "abcd", "mid(-1) is the whole");
    expect(dil_compat::mid("abcd", -1, 3) == "ab", "mid(-1, 3) is what is left of the span");
    expect(dil_compat::mid("abcd", -2, 2) == "", "mid(-2, 2) reaches nothing");
    expect(dil_compat::mid("abcd", 5) == "", "mid past the end");

    expect(arg("%L1 and %2", 5) == "5 and %2", "%L1 is an escape");
    expect(arg("%1", 18446744073709551615ull) == "18446744073709551615", "arg(quint64)");
    expect(dil_compat::number(std::size_t(7)) == "7", "number(size_t)");

    expect(Variant(0.1).toString() == "0.1", "Variant(0.1).toString()");
    expect(Variant(0.1 + 0.2).toString() == "0.30000000000000004", "Variant's double reads back as itself");
    expect(Variant(" 7 ").toInt() == 7, "Variant(\" 7 \").toInt() trims, as QString's");
    ok = true;
    expect(Variant("99999999999999999999").toLongLong(&ok) == 0 && !ok, "Variant's string past the range is 0, ok false");
    ok = false;
    expect(Variant(" 2.5 ").toDouble(&ok) == 2.5 && ok, "Variant(\" 2.5 \").toDouble() trims");
    std::printf("%s\n", g_failed ? "FAILED" : "all passed");
    return g_failed;
}
