// Compile test for qt2dil_compat.h (compile only; the header's helpers are header-only).
#include "dil_compat.h"

struct Thing : dil_compat::Object
{
    Q_OBJECT
public:
    dil_compat::Signal<int, std::string> changed;
    dil_compat::Signal<> reset;
    void onChanged(int) {}
    void onChangedBoth(int, const std::string&) const {}
    void go() { changed(1, "x"); }
};

int main()
{
    std::string s = "  Hello World  ";
    s = dil_compat::trimmed(s);
    int n = dil_compat::to_int("42");
    bool ok = false;
    double d = dil_compat::to_double("3.5", &ok);
    std::string t = dil_compat::arg(dil_compat::arg("%1 of %2", 3), std::string("x"));
    std::vector<std::string> parts = dil_compat::split("a,b,,c", ',');
    std::vector<std::string> kept  = dil_compat::split("a,b,,c", ",", false);
    std::vector<int> v;
    dil_compat::append(v, 1);
    dil_compat::append(s, "tail");
    bool c1 = dil_compat::contains(v, 1) && dil_compat::contains(s, "lo") && dil_compat::contains(parts, std::string("a"));
    std::map<std::string, int> m;
    dil_compat::insert(m, std::string("k"), 5);
    int mv = dil_compat::value(m, std::string("k"));
    std::set<int> st;
    dil_compat::insert(st, 3);
    int L = dil_compat::len(s) + dil_compat::len(v) - dil_compat::len(m);
    bool e = dil_compat::is_empty(s);
    dil_compat::replace_in_place(s, "a", "b");
    Thing th;
    dil_compat::connect(th.changed, [](int, const std::string&) {});
    dil_compat::connect(th.changed, [](int) {});
    dil_compat::connect(th.changed, [] {});
    dil_compat::connect(th.changed, &th, &Thing::onChanged);
    dil_compat::connect(th.changed, &th, &Thing::onChangedBoth);
    dil_compat::connect(th.reset, [] {});
    dil_compat::connect_queued(th.changed, [](int, std::string) {});
    dil_compat::connect_queued(th.changed, &th, [](int, std::string) {});
    dil_compat::Timer::singleShot(10, &th, &Thing::go);
    dil_compat::Timer::singleShot(10, &th, [] {});
    dil_compat::connect(th.reset, &th, [] {});
    th.go();
    dil_compat::Timer timer;
    timer.setInterval(100);
    dil_compat::connect(timer.timeout, [] {});
    int q = qBound(0, n, 10) + qMax(1, 2) + qMin(1, 2) + qRound(2.5);
    qDebug() << "n =" << n << s;
    (void)d; (void)t; (void)kept; (void)c1; (void)mv; (void)L; (void)e; (void)q;
    return 0;
}

// the file / path shims
bool shims()
{
    dil_compat::File f("x.txt");
    bool ok = f.exists() || dil_compat::File::exists("y") || dil_compat::File::copy("a", "b");
    dil_compat::Dir d(dil_compat::StandardPaths::writableLocation(dil_compat::StandardPaths::AppDataLocation));
    if (!d.exists())
        d.mkpath(d.path());
    dil_compat::FileInfo fi(d.filePath("x"));
    ok = ok && fi.fileName() == "x" && dil_compat::SysInfo::productType() == "android";
    if (f.open(dil_compat::IODevice::WriteOnly))
        f.write(std::string("hi"));
    return ok;
}
