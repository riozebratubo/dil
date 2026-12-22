// dil::zip::Writer round trips, read back by dil::zip::Archive:
//   - members of every kind: text that deflates, noise that Auto stores, an
//     empty member, a forced Store and a forced Deflate, a UTF-8 name, a
//     directory, a file added from disk, and a backslash name made a slash;
//   - every member's bytes, size, method and CRC-32 as written;
//   - the same archive with ZIP64 records forced on everything;
//   - 70000 members, past the classic 65535, which needs the ZIP64 end;
//   - exactly 65535 members under a classic end record (no ZIP64 locator), as
//     Python's zipfile writes it;
//   - errors: add before open, an empty name, a file that is not there.
// Writes zw-plain.zip, zw-zip64.zip and zw-many.zip for second-opinion.py
// (Python's zipfile). Run by zipwrite-test.ps1.

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "dil/zip/dil_zip.h"
#include "dil/zip/dil_zip_writer.h"

static int g_checks = 0, g_failed = 0;

static void check(bool ok, const std::string& what)
{
    ++g_checks;
    if (!ok)
    {
        ++g_failed;
        std::printf("FAIL %s\n", what.c_str());
    }
}

using Bytes = std::vector<uint8_t>;

static Bytes text_bytes(size_t n)
{
    Bytes b;
    const char* words[] = { "roast ", "profile ", "crack ", "yellowing ", "cool\n" };
    for (size_t i = 0; b.size() < n; ++i)
        for (const char* c = words[i % 5]; *c && b.size() < n; ++c)
            b.push_back((uint8_t)*c);
    return b;
}

static Bytes noise(size_t n, unsigned seed)
{
    Bytes    b(n);
    unsigned r = seed;
    for (size_t i = 0; i < n; ++i)
    {
        r    = r * 1103515245u + 12345u;
        b[i] = (uint8_t)(r >> 16);
    }
    return b;
}

struct Want
{
    std::string name;
    Bytes       data;
    int         method;   // what it must be stored with, -1: either
};

static void write_members(dil::zip::Writer& zip, std::vector<Want>& want, const char* from_disk)
{
    using M = dil::zip::Writer::Method;
    want.clear();
    want.push_back({ "rows.db", text_bytes(200000), 8 });
    want.push_back({ "noise.bin", noise(50000, 7), 0 });
    want.push_back({ "empty.txt", {}, 0 });
    want.push_back({ "stored.txt", text_bytes(5000), 0 });
    want.push_back({ "forced.bin", noise(3000, 9), 8 });
    want.push_back({ "logs_pictures/12/caf\xc3\xa9 \xe2\x98\x95.jpg", noise(700, 3), -1 });
    want.push_back({ "from/disk.txt", text_bytes(9000), 8 });
    want.push_back({ "back/slash.txt", text_bytes(100), -1 });

    check(zip.add(want[0].name, want[0].data), "add text");
    check(zip.add(want[1].name, want[1].data), "add noise (Auto)");
    check(zip.add(want[2].name, want[2].data), "add empty");
    check(zip.add(want[3].name, want[3].data, M::Store), "add stored");
    check(zip.add(want[4].name, want[4].data, M::Deflate), "add forced deflate");
    check(zip.add(want[5].name, want[5].data), "add utf-8 name");
    check(zip.add_dir("profiles_pictures"), "add dir");
    {
        FILE* f = std::fopen(from_disk, "wb");
        std::fwrite(want[6].data.data(), 1, want[6].data.size(), f);
        std::fclose(f);
    }
    check(zip.add_file(want[6].name, from_disk), "add a file from disk");
    check(zip.add("back\\slash.txt", want[7].data), "add a backslash name");
}

static void read_back(const char* path, const std::vector<Want>& want, const std::string& tag)
{
    dil::zip::Archive a;
    check(a.open(path), tag + ": the reader opens it (" + a.error() + ")");
    check(a.count() == want.size() + 1, tag + ": every member is listed");
    for (const Want& w : want)
    {
        const int i = a.find(w.name);
        check(i >= 0, tag + ": finds " + w.name);
        if (i < 0)
            continue;
        const dil::zip::Entry& e = a.entries()[(size_t)i];
        Bytes got;
        check(a.read((size_t)i, got), tag + ": reads " + w.name + " (" + a.error() + ")");
        check(got == w.data, tag + ": the bytes of " + w.name);
        check(e.size == w.data.size(), tag + ": the size of " + w.name);
        check(e.crc32 == (w.data.empty() ? 0u : dil::zip::crc32(w.data.data(), w.data.size())),
              tag + ": the CRC of " + w.name);
        if (w.method >= 0)
            check(e.method == w.method, tag + ": the method of " + w.name);
    }
    const int d = a.find("profiles_pictures/");
    check(d >= 0 && a.entries()[(size_t)d].is_dir, tag + ": the directory");
    const int big = a.find("rows.db");
    if (big >= 0)
        check(a.entries()[(size_t)big].compressed_size < 20000, tag + ": text deflates well");
}

int main()
{
    std::vector<Want> want;

    // CRC-32 itself: the standard check value, and a buffer taken in pieces
    // of every length (across the eight-byte steps) giving what it gives whole.
    {
        check(dil::zip::crc32((const uint8_t*)"123456789", 9) == 0xCBF43926u, "crc32 check value");
        std::vector<uint8_t> b(301);
        for (size_t i = 0; i < b.size(); ++i)
            b[i] = (uint8_t)(i * 131u + 7u);
        const uint32_t whole = dil::zip::crc32(b.data(), b.size());
        bool split_ok = true;
        for (size_t cut = 0; cut <= b.size(); ++cut)
            split_ok = split_ok && dil::zip::crc32(b.data() + cut, b.size() - cut, dil::zip::crc32(b.data(), cut)) == whole;
        check(split_ok, "crc32 over two pieces, cut anywhere, is the CRC of the whole");
    }

    // Errors first.
    {
        dil::zip::Writer z;
        check(!z.add("a", std::string("x")), "add before open fails");
        check(!z.error().empty(), "and says why");
        check(z.open("zw-errors.zip"), "open");
        check(!z.add("", std::string("x")), "an empty name fails");
        dil::zip::Writer z2;
        check(z2.open("zw-errors2.zip"), "open another");
        check(!z2.add_file("x", "no-such-file.bin"), "a missing file fails");
        z2.close();
    }

    {
        dil::zip::Writer zip;
        check(zip.open("zw-plain.zip"), "open plain");
        write_members(zip, want, "zw-disk.txt");
        check(zip.close(), "close plain (" + zip.error() + ")");
        read_back("zw-plain.zip", want, "plain");
    }
    {
        dil::zip::Writer zip;
        check(zip.open("zw-zip64.zip", true), "open zip64");
        write_members(zip, want, "zw-disk.txt");
        check(zip.close(), "close zip64 (" + zip.error() + ")");
        read_back("zw-zip64.zip", want, "zip64");
    }
    {
        dil::zip::Writer zip;
        check(zip.open("zw-many.zip"), "open many");
        bool ok = true;
        for (int i = 0; i < 70000; ++i)
            ok = zip.add("m/" + std::to_string(i), std::to_string(i * 7)) && ok;
        check(ok, "70000 members added");
        check(zip.close(), "close many (" + zip.error() + ")");
        dil::zip::Archive a;
        check(a.open("zw-many.zip"), "the reader opens 70000 members (" + a.error() + ")");
        check(a.count() == 70000, "and lists them all");
        Bytes got;
        check(a.read("m/69999", got) && std::string(got.begin(), got.end()) == std::to_string(69999 * 7),
              "and reads the last");
    }

    // A ZIP64 archive behind a 100-byte stub (a self-extractor): the locator's
    // offset is from the archive's start, so the record is found beside it instead.
    {
        Bytes z(100, 0x4d);
        if (FILE* f = std::fopen("zw-zip64.zip", "rb"))
        {
            uint8_t buf[4096];
            size_t  n;
            while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
                z.insert(z.end(), buf, buf + n);
            std::fclose(f);
        }
        dil::zip::Archive a;
        check(a.open_memory(z.data(), z.size()), "a ZIP64 archive behind a stub opens (" + a.error() + ")");
        Bytes got;
        check(a.read("stored.txt", got) && got == want[3].data, "and reads a member from it");
    }

    // Exactly 65535 members under the classic end record alone: its count field reads
    // 0xFFFF, which is also the ZIP64 sentinel, but Python's zipfile writes this
    // (it switches at more than 65535), so a missing ZIP64 locator must not refuse it.
    {
        Bytes z, cd;
        auto  u16 = [](Bytes& b, uint32_t v) {
            b.push_back((uint8_t)v);
            b.push_back((uint8_t)(v >> 8));
        };
        auto u32 = [&](Bytes& b, uint32_t v) {
            u16(b, v & 0xFFFFu);
            u16(b, v >> 16);
        };
        for (int i = 0; i < 65535; ++i)
        {
            const std::string name = "m" + std::to_string(i);
            const uint32_t    off  = (uint32_t)z.size();
            u32(z, 0x04034b50u);
            u16(z, 20); u16(z, 0); u16(z, 0); u16(z, 0); u16(z, 0x21);
            u32(z, 0); u32(z, 0); u32(z, 0);
            u16(z, (uint32_t)name.size()); u16(z, 0);
            z.insert(z.end(), name.begin(), name.end());
            u32(cd, 0x02014b50u);
            u16(cd, 20); u16(cd, 20); u16(cd, 0); u16(cd, 0); u16(cd, 0); u16(cd, 0x21);
            u32(cd, 0); u32(cd, 0); u32(cd, 0);
            u16(cd, (uint32_t)name.size()); u16(cd, 0); u16(cd, 0); u16(cd, 0); u16(cd, 0);
            u32(cd, 0); u32(cd, off);
            cd.insert(cd.end(), name.begin(), name.end());
        }
        const uint32_t cd_off = (uint32_t)z.size();
        z.insert(z.end(), cd.begin(), cd.end());
        Bytes classic = z;
        u32(classic, 0x06054b50u);
        u16(classic, 0); u16(classic, 0); u16(classic, 0xFFFF); u16(classic, 0xFFFF);
        u32(classic, (uint32_t)cd.size()); u32(classic, cd_off); u16(classic, 0);
        dil::zip::Archive a;
        check(a.open_memory(classic.data(), classic.size()), "65535 members, no ZIP64 record, opens (" + a.error() + ")");
        check(a.count() == 65535, "and lists them all");
        check(a.find("m65534") >= 0, "and finds the last");

        // The same end record with the offset at the sentinel and no ZIP64 record to say
        // more is damaged, and still refused.
        Bytes bad = z;
        u32(bad, 0x06054b50u);
        u16(bad, 0); u16(bad, 0); u16(bad, 0xFFFF); u16(bad, 0xFFFF);
        u32(bad, (uint32_t)cd.size()); u32(bad, 0xFFFFFFFFu); u16(bad, 0);
        dil::zip::Archive b;
        check(!b.open_memory(bad.data(), bad.size()), "an offset of 0xFFFFFFFF with no ZIP64 record is refused");
    }

    // Review 2026-11-21c: a file past 16 MB is streamed 4 MB at a time, its
    // header patched after -- deflated as one stream of parts (text), stored
    // when its first part does not shrink (noise), and with ZIP64 forced.
    {
        Bytes text, noise;
        for (size_t i = 0; text.size() < (size_t)(21u << 20) + 12345; ++i)
        {
            const std::string line = "row " + std::to_string(i) + " sample " + std::to_string(i * 31 % 977) + "\n";
            text.insert(text.end(), line.begin(), line.end());
        }
        uint32_t x = 12345;
        noise.resize((size_t)(17u << 20) + 7);
        for (uint8_t& b : noise)
        {
            x = x * 1664525u + 1013904223u;
            b = (uint8_t)(x >> 24);
        }
        auto put_file = [](const char* path, const Bytes& b) {
            if (FILE* f = std::fopen(path, "wb"))
            {
                std::fwrite(b.data(), 1, b.size(), f);
                std::fclose(f);
            }
        };
        put_file("zw-big-text.txt", text);
        put_file("zw-big-noise.bin", noise);
        for (int z64 = 0; z64 < 2; ++z64)
        {
            const char*      path = z64 ? "zw-stream64.zip" : "zw-stream.zip";
            dil::zip::Writer zip;
            check(zip.open(path, z64 != 0), std::string(path) + ": open");
            check(zip.add("small.txt", std::string("before")), std::string(path) + ": a member before");
            check(zip.add_file("big/text.txt", "zw-big-text.txt"), std::string(path) + ": a big text file");
            check(zip.add_file("big/noise.bin", "zw-big-noise.bin"), std::string(path) + ": a big noise file");
            check(zip.add_file("big/forced.txt", "zw-big-text.txt", dil::zip::Writer::Method::Deflate),
                  std::string(path) + ": a big file, deflate forced");
            check(zip.add("after.txt", std::string("after")), std::string(path) + ": a member after");
            check(zip.close(), std::string(path) + ": close (" + zip.error() + ")");

            dil::zip::Archive a;
            check(a.open(path), std::string(path) + ": the reader opens it (" + a.error() + ")");
            Bytes got;
            check(a.read("big/text.txt", got) && got == text, std::string(path) + ": big text reads back");
            check(a.read("big/forced.txt", got) && got == text, std::string(path) + ": forced deflate reads back");
            check(a.read("big/noise.bin", got) && got == noise, std::string(path) + ": big noise reads back");
            check(a.read("after.txt", got) && std::string(got.begin(), got.end()) == "after",
                  std::string(path) + ": the member after the big ones");
            const int t = a.find("big/text.txt"), n = a.find("big/noise.bin");
            check(t >= 0 && a.entries()[(size_t)t].method == 8 &&
                      a.entries()[(size_t)t].compressed_size < text.size() / 3,
                  std::string(path) + ": big text is deflated");
            check(n >= 0 && a.entries()[(size_t)n].method == 0, std::string(path) + ": big noise is stored");
        }
    }

    std::printf("%d of %d checks passed\n", g_checks - g_failed, g_checks);
    return g_failed ? 1 : 0;
}
