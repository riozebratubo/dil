#include "dil/runtime/dil_dyntr.h"
#include "dil/runtime/dil_i18n.h"

#include <algorithm>

namespace dil {
namespace dyntr {
namespace {

std::string to_lower(const std::string& s)
{
    std::string out = s;
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    return out;
}

// Every live Translator, for the one listener they share.
std::vector<Translator*>& live()
{
    static std::vector<Translator*> v;
    return v;
}

void on_system_languages()
{
    // Over a copy, each found again first: followSystemNow() runs the app's
    // languageChanged handler, which may make or destroy a Translator -- and
    // with it change the list a range-for over it would be in the middle of.
    const std::vector<Translator*> now = live();
    for (Translator* t : now)
        if (std::find(live().begin(), live().end(), t) != live().end())
            t->followSystemNow();
}

} // namespace

Translator::Translator()
{
    live().push_back(this);
    i18n::add_system_language_listener(on_system_languages);
}

Translator::~Translator()
{
    auto& v = live();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
}

void Translator::setFollowSystem(bool on)
{
    follow_ = on;
    if (on)
        followSystemNow();
}

void Translator::followSystemNow()
{
    if (!follow_ || languages_.empty())
        return;
    std::vector<std::string> avail;
    for (const auto& kv : languages_)
        avail.push_back(kv.first);
    // The source text's language counts as available: English for an English
    // speaker even when only other tables are registered.
    const std::string source = to_lower(i18n::source_language());
    if (!source.empty() && !languages_.count(source))
        avail.push_back(source);
    std::sort(avail.begin(), avail.end());   // a stable answer, whatever the map's order
    const std::string pick = i18n::best_language(i18n::system_languages(), avail);
    if (pick.empty())
        return;
    const auto it = languages_.find(pick);
    activate(pick, it == languages_.end() ? -1 : it->second);
}

void Translator::activate(const std::string& lang, int table)
{
    if (lang == currentLanguage_ && table == currentTable_)
        return;
    currentLanguage_ = lang;
    currentTable_    = table;
    ++revision_;
    if (languageChanged_)
        languageChanged_();
}

int Translator::addTable(Table table)
{
    tables_.push_back(std::move(table));
    return int(tables_.size()) - 1;
}

void Translator::registerLanguage(const std::string& code, int tableIndex)
{
    languages_[to_lower(code)] = tableIndex;
    followSystemNow();
}

void Translator::registerLanguage(const std::string& code, Table table)
{
    registerLanguage(code, addTable(std::move(table)));
}

void Translator::registerLanguages(std::initializer_list<std::string> codes, Table table)
{
    const int index = addTable(std::move(table));
    for (const std::string& code : codes)
        registerLanguage(code, index);
}

void Translator::setActiveLanguage(const std::string& code)
{
    const std::string lang = to_lower(code);
    const auto        it   = languages_.find(lang);
    if (it == languages_.end())
        return;   // unknown code => no-op
    follow_ = false;   // the app chose
    activate(lang, it->second);
}

const std::string& Translator::lookup(const std::string& key) const
{
    if (currentTable_ < 0 || currentTable_ >= int(tables_.size()))
        return key;
    const Table& table = tables_[size_t(currentTable_)];
    const auto   it    = table.find(key);
    return it == table.end() ? key : it->second;
}

std::string Translator::t(const std::string& source) const { return lookup(source); }

std::string Translator::ts(const std::string& source, const std::string& p1,
                            const std::string& p2, const std::string& p3) const
{
    const std::string&       resolved  = lookup(source);
    const std::string* const params[3] = { &p1, &p2, &p3 };

    std::string out;
    out.reserve(resolved.size() + p1.size() + p2.size() + p3.size());
    for (size_t i = 0; i < resolved.size(); i++)
    {
        const char ch = resolved[i];
        if (ch == '%' && i + 1 < resolved.size())
        {
            const char digit = resolved[i + 1];
            if (digit >= '1' && digit <= '3')
            {
                out += *params[digit - '1'];
                i++;   // consume the digit too
                continue;
            }
        }
        out += ch;
    }
    return out;
}

} // namespace dyntr
} // namespace dil
