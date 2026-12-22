// The address book behind the models page. See contacts.h.
//
// Compiled into the app by CMakeLists.txt and into the preview by
// ui/main_screen.preview.cpp, which includes this file: the preview does not
// build src/, but it should show the same book.

#include "contacts.h"

#include "main_screen.dil.h"   // ui::Contact, which the .dil declares

#include <stdio.h>

#include <algorithm>
#include <vector>

#ifdef __ANDROID__
#include <android/log.h>
#include <malloc.h>
#endif

namespace app {
namespace {

class Book final : public dil::Model<ui::Contact>
{
public:
    int count() const override { return (int)rows.size(); }
    const ui::Contact& row(int i) const override { return rows[(size_t)i]; }

    std::vector<ui::Contact> rows;
    int                      made = 0;   // numbers the contacts `add` makes
};

ui::Contact person(const char* name, const char* phone, bool star)
{
    ui::Contact c;
    c.name  = name;
    c.phone = phone;
    c.star  = star;
    return c;
}

void seed(Book& b)
{
    b.rows = {
        person("Ada Lovelace", "+44 20 7946 0101", true),
        person("Alan Turing", "+44 20 7946 0102", false),
        person("Grace Hopper", "+1 202 555 0103", false),
        person("Edsger Dijkstra", "+31 20 555 0104", true),
        person("Barbara Liskov", "+1 617 555 0105", false),
    };
}

Book& book()
{
    // Constructed on first use: a screen built during static initialisation
    // must not find it half-made.
    static Book b;
    static bool seeded = false;
    if (!seeded)
    {
        seeded = true;
        seed(b);
    }
    return b;
}

} // namespace

dil::Model<ui::Contact>* contacts()
{
    return &book();
}

void contacts_add()
{
    Book& b = book();
    char  name[32];
    char  phone[32];
    ++b.made;
    snprintf(name, sizeof(name), "New contact %d", b.made);
    snprintf(phone, sizeof(phone), "+1 555 01%02d", b.made % 100);
    b.rows.insert(b.rows.begin(), person(name, phone, false));
    b.inserted(0, 0);
}

void contacts_remove()
{
    Book& b = book();
    if (b.rows.size() < 2)
        return;
    b.rows.erase(b.rows.begin() + 1);
    b.removed(1, 1);
}

void contacts_rename()
{
    Book& b = book();
    if (b.rows.size() < 3)
        return;
    ui::Contact& c = b.rows[2];
    c.name = (c.name.find(" (renamed)") == std::string::npos) ? c.name + " (renamed)"
                                                               : c.name.substr(0, c.name.size() - 10);
    b.changed(2, 2, ui::Contact::F_name);
}

void contacts_rotate()
{
    Book& b = book();
    if (b.rows.size() < 2)
        return;
    const int last = (int)b.rows.size() - 1;
    ui::Contact c  = b.rows.back();
    b.rows.pop_back();
    b.rows.insert(b.rows.begin(), c);
    b.moved(last, last, 0);
}

void contacts_star(int row)
{
    Book& b = book();
    if (row < 0 || row >= b.count())
        return;
    b.rows[(size_t)row].star = !b.rows[(size_t)row].star;
    b.changed(row, row, ui::Contact::F_star);
}

void contacts_reset()
{
    Book& b = book();
    b.made = 0;
    seed(b);
    b.reset();
}

namespace {

class Atlas final : public dil::Model<ui::City>
{
public:
    Atlas()
    {
        const int n = 2000;
        rows.resize(n);
        for (int i = 0; i < n; ++i)
        {
            const int country = i * 26 / n;
            char      name[32];
            char      land[32];
            snprintf(name, sizeof(name), "City %04d", i + 1);
            snprintf(land, sizeof(land), "Country %c", 'A' + country);
            rows[(size_t)i].name    = name;
            rows[(size_t)i].country = land;
            rows[(size_t)i].people  = 1000 + (i * 7919) % 90000;
        }
    }
    int count() const override { return (int)rows.size(); }
    const ui::City& row(int i) const override { return rows[(size_t)i]; }

    std::vector<ui::City> rows;
};

} // namespace

dil::Model<ui::City>* cities()
{
    static Atlas a;
    return &a;
}

namespace {

class Crowd final : public dil::Model<ui::Contact>
{
public:
    Crowd()
    {
        static const char* const kFirst[] = {
            "Ada", "Alan", "Beatrix", "Boris", "Clara", "Cyrus", "Dora", "Dmitri", "Edith", "Emil",
            "Flora", "Felix", "Greta", "Gustav", "Hilda", "Hugo", "Ines", "Igor", "Joan", "Jonas",
            "Kira", "Kurt", "Lena", "Lucas", "Mara", "Milo", "Nora", "Nils", "Olga", "Otto",
            "Paula", "Pavel", "Quinn", "Quentin", "Rosa", "Rafael", "Sofia", "Stefan", "Tara", "Tomas",
            "Uma", "Ulrich", "Vera", "Victor", "Wanda", "Walter", "Xenia", "Xavier", "Yara", "Yusuf",
            "Zoe", "Zeno",
        };
        static const char* const kLast[] = {
            "Abbott", "Barros", "Castell", "Dunmore", "Eriksen", "Fontaine", "Garrido", "Holm", "Iversen",
            "Jansen", "Kowalski", "Lindqvist", "Moreau", "Novak", "Okafor", "Petrov", "Quiroga", "Rossi",
            "Sato", "Tanaka", "Ueda", "Vargas", "Weber", "Xu", "Yilmaz", "Zapata",
        };
        const int nf = (int)(sizeof(kFirst) / sizeof(kFirst[0]));
        const int nl = (int)(sizeof(kLast) / sizeof(kLast[0]));
        uint32_t seed = 20260917u;
        auto rnd = [&](int n) {
            seed = seed * 1664525u + 1013904223u;
            return (int)((seed >> 8) % (uint32_t)n);
        };
        rows.resize(10000);
        for (size_t i = 0; i < rows.size(); ++i)
        {
            char name[64];
            char phone[32];
            snprintf(name, sizeof(name), "%s %c. %s", kFirst[rnd(nf)], 'A' + rnd(26), kLast[rnd(nl)]);
            snprintf(phone, sizeof(phone), "+1 555 %03d %04d", rnd(1000), rnd(10000));
            rows[i].name  = name;
            rows[i].phone = phone;
            rows[i].star  = rnd(9) == 0;
        }
        std::sort(rows.begin(), rows.end(),
                  [](const ui::Contact& a, const ui::Contact& b) { return a.name < b.name; });
    }
    int count() const override { return (int)rows.size(); }
    const ui::Contact& row(int i) const override { return rows[(size_t)i]; }

    std::vector<ui::Contact> rows;
    int inserts = 0, removes = 0, step = 0;
};

Crowd& crowd()
{
    static Crowd c;
    return c;
}

} // namespace

dil::Model<ui::Contact>* scale_contacts()
{
    return &crowd();
}

void scale_insert(int row)
{
    Crowd& c = crowd();
    if (c.rows.empty())
        return;
    row = row < 0 ? 0 : (row >= c.count() ? c.count() - 1 : row);
    ui::Contact n = c.rows[(size_t)row];
    n.name += " +";   // sorts right after the row it copies
    n.star = !n.star;
    c.rows.insert(c.rows.begin() + row + 1, n);
    c.inserted(row + 1, row + 1);
    ++c.inserts;
}

void scale_remove(int row)
{
    Crowd& c = crowd();
    if (c.rows.size() <= 1)
        return;
    row = row < 0 ? 0 : (row >= c.count() ? c.count() - 1 : row);
    c.rows.erase(c.rows.begin() + row);
    c.removed(row, row);
    ++c.removes;
}

void scale_step(int row)
{
    // Insert, remove, insert three, remove three: the count stays near 10,000.
    const int phase = crowd().step++ % 4;
    const int times = phase < 2 ? 1 : 3;
    for (int i = 0; i < times; ++i)
    {
        if (phase % 2 == 0)
            scale_insert(row);
        else
            scale_remove(row);
    }
}

void scale_counted(int live, int pooled, int dying, int labels, int rows, int top_px, bool stress)
{
#ifdef __ANDROID__
    const struct mallinfo mi = mallinfo();
    __android_log_print(ANDROID_LOG_INFO, "dilscale",
                        "live %d pooled %d dying %d labels %d rows %d top %d stress %d heap %zu inserts %d removes %d",
                        live, pooled, dying, labels, rows, top_px, stress ? 1 : 0, (size_t)mi.uordblks,
                        crowd().inserts, crowd().removes);
#else
    (void)live;
    (void)pooled;
    (void)dying;
    (void)labels;
    (void)rows;
    (void)top_px;
    (void)stress;
#endif
}

void stage5_counted(int current, int offset100, int cards, int cells, int pooled, int top_row,
                    const char* key, bool up, const char* first)
{
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "dilstage5",
                        "current %d offset %d cards %d cells %d pooled %d top %d key %s up %d first %s",
                        current, offset100, cards, cells, pooled, top_row, key, up ? 1 : 0, first);
#else
    (void)current;
    (void)offset100;
    (void)cards;
    (void)cells;
    (void)pooled;
    (void)top_row;
    (void)key;
    (void)up;
    (void)first;
#endif
}

void views_counted(int live, int pooled, int labels, int top_dp, const char* section)
{
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "dilviews", "live %d pooled %d labels %d top %d section %s",
                        live, pooled, labels, top_dp, section);
#else
    (void)live;
    (void)pooled;
    (void)labels;
    (void)top_dp;
    (void)section;
#endif
}

void notes_counted(int shown, long made, long dropped, long allocated)
{
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "dilnotes", "shown %d live %ld made %ld dropped %ld allocated %ld",
                        shown, made - dropped, made, dropped, allocated);
#else
    (void)shown;
    (void)made;
    (void)dropped;
    (void)allocated;
#endif
}

} // namespace app
