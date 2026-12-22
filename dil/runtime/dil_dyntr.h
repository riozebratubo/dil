// Dynamic (app-owned) string tables: a runtime translator for text the app
// supplies itself as C++ tables rather than through dilc's `dTr`/.po
// catalogs (dil_i18n.h). Deliberately a separate module and a separate
// namespace: the two do not share state or a language code, and an app can
// use either, both (one for its own strings, one for a vendored control
// library's), or neither.
//
// Ported out of an app's `Translator`,
// which had no an app logic in it at all -- only the app's own
// language list and tables, now supplied by the app that instantiates
// `Translator` rather than hard-coded in the class.
//
// Why not dil::i18n: that module's catalogs come from `.po` files compiled
// by dilc, its lookup key is the source string plus dilc-inferred context/
// disambiguation, and an unknown language clears to the source text. An
// app-owned table instead keys purely on the source string, is filled in
// C++ by hand (or by a script over the app's own translation sheet, as
// An app's and another app's are), and treats an unrecognized language code
// as a no-op -- a stray value from a settings row or a system locale must
// never blank a UI that was already showing a known language.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace dil {
namespace dyntr {

// English key -> translated string. A table left empty is a legitimate
// registration (the app's own source language): t()/ts() already fall back
// to the key when a table has no entry for it, so an empty table behaves
// exactly like a full one that happens to translate everything to itself.
using Table = std::unordered_map<std::string, std::string>;

// One app's set of languages and the active one. Not a singleton -- an app
// wraps it in its own (as an app's Translator::instance() does) if it
// wants process-wide access; a test can instead build one on the stack.
class Translator
{
public:
    // Follows the system's language by default, as dil::i18n
    // does: the best of its registered languages for the person's list (the
    // host's, dil::i18n::system_languages()), picked again when languages are
    // registered and when the list changes. setActiveLanguage() is the app (or
    // the person, through the app's own setting) choosing, and ends that.
    Translator();
    ~Translator();
    Translator(const Translator&)            = delete;
    Translator& operator=(const Translator&) = delete;

    void setFollowSystem(bool on);
    bool followsSystem() const { return follow_; }

    // Adds `table`, returning its index for reuse with the `registerLanguage`
    // overload that takes an index (a bare code and a region-qualified one --
    // "fr" and "fr_FR" -- selecting the same table without copying it twice).
    int addTable(Table table);

    // Registers `code` (lower-cased; the lookup in setActiveLanguage() is
    // case-insensitive) against a table already added, or adds `table` as a
    // new one and registers `code` against it in one call. Registering the
    // same code again replaces its mapping.
    void registerLanguage(const std::string& code, int tableIndex);
    void registerLanguage(const std::string& code, Table table);
    // Registers every code in `codes` against one freshly-added table. Its
    // own name, not an overload of registerLanguage() -- a single-element
    // `{"pt_br"}` brace-init and a `const std::string&` are too close a call
    // for MSVC to resolve between the two (C2666), even though only one is
    // ever actually a viable conversion.
    void registerLanguages(std::initializer_list<std::string> codes, Table table);

    // Switches the active language (case-insensitive). An unregistered code
    // is silently ignored, and so is re-selecting the language already
    // active -- both leave `revision()` and the language-changed hook alone.
    // Either way the app has chosen: the system's language is no longer followed.
    void setActiveLanguage(const std::string& code);

    // The system's language changed (or a language was registered): follow it,
    // if following. Called by the listener every Translator shares.
    void followSystemNow();
    // The active code as it was set, lower-cased; empty before any call.
    const std::string& activeLanguage() const { return currentLanguage_; }

    // Looks `source` up in the active table, falling back to `source` itself
    // (which doubles as the English source text) when there is no active
    // table or no entry for it.
    std::string t(const std::string& source) const;
    // t() then one pass of %1/%2/%3 substitution -- not staged substitutions,
    // so a parameter that itself contains "%2" is never re-scanned. A marker
    // with no matching argument (only p1 given, "%2" in the string) resolves
    // to the empty default.
    std::string ts(const std::string& source, const std::string& p1,
                    const std::string& p2 = "", const std::string& p3 = "") const;

    // Bumped by every setActiveLanguage() call that actually changes the
    // language -- the dynamic-table analogue of dil::i18n::version(), for a
    // DIL `Tr` global's `revision` property to publish so `reads(revision)`
    // bindings recompute (an app's and another app's ui/globals.dil).
    uint32_t revision() const { return revision_; }

    // Runs after an actual language change, once `activeLanguage()` and
    // `revision()` already reflect it -- what the app's bridge uses to bump
    // the DIL global's `revision` property.
    void setLanguageChangedHook(std::function<void()> hook) { languageChanged_ = std::move(hook); }

private:
    const std::string& lookup(const std::string& key) const;
    void               activate(const std::string& lang, int table);
    bool               follow_ = true;

    std::vector<Table>                    tables_;
    std::unordered_map<std::string, int>  languages_;   // lower-cased code -> index into tables_
    std::string                           currentLanguage_;
    int                                   currentTable_ = -1;
    uint32_t                              revision_ = 0;
    std::function<void()>                 languageChanged_;
};

} // namespace dyntr
} // namespace dil
