// DIL internationalization: dTr()/dTranslate() catalogs, a
// runtime language switch, and %n plural forms.
//
// A catalog is a table dilc compiles from a gettext .po file (see
// `dilc --compile-catalog`, dil_main.cpp) straight into C++, the same way it
// compiles reflection tables and image assets -- no file I/O, no JSON, one
// static array per language, registered at static-init time. `dTr("Hello")`
// compiles to `dil::i18n::tr("", "", "Hello", -1)` (dil_emit.cpp); every
// binding that calls it gets a slot depending on version() (dil_sema.cpp's
// language_slot()), so switching the language dirties every translated
// string in the tree in one frame, the same as any other reactive read.
//
// A screen with no catalogs linked in still builds and runs: tr() falls back
// to the source text whenever nothing is loaded or nothing matches, exactly
// as dTr does with no .qm loaded.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

namespace dil {
namespace i18n {

// gettext's own small set of plural-count families (its `Plural-Forms:`
// header), picked by dilc while compiling a .po and stored per catalog
// rather than evaluated as an expression at run time. Covers most of the
// world's languages; a family this doesn't have falls back to OneOther,
// which is wrong only in how many distinct plural strings it expects, not in
// whether n is singular -- the same simplification this stage's "no complex
// shaping" decision already accepts elsewhere.
enum class PluralRule : uint8_t
{
    None,         // nplurals=1: always form 0 (Japanese, Chinese, Korean, Vietnamese, Thai, ...)
    OneOther,     // nplurals=2, n==1: form 0, else form 1 (English, German, Dutch, Spanish, ...)
    ZeroOneOther, // nplurals=2, n==0 or n==1: form 0, else form 1 (French, Brazilian Portuguese)
    Slavic,       // nplurals=3: n%10==1 && n%100!=11 -> 0; n%10 in 2..4 && n%100 not in 12..14 -> 1; else 2
    // Catalog::plural_fn decides: one of dil_plural_rules.h's families (Czech,
    // Polish, Romanian, Lithuanian, Latvian, ...), linked only when a catalog
    // names it. plural_index() alone reads it as OneOther.
    Function,
};

// Which of `rule`'s (up to `nplurals`) forms `n` picks, 0-based.
int plural_index(PluralRule rule, int n);

// One translated source string, as dilc compiled it from a .po entry.
// `plural` holds the remaining nplurals-1 forms (empty if msgid has no `%n`
// in it); `msgstr` is always form 0, the singular/only one.
struct CatalogEntry
{
    const char* context;   // dTranslate's context, or dTr's disambiguation; "" for neither
    const char* msgid;     // the source text, exactly as written in the .dil
    const char* msgstr;    // form 0
    const char* const* plural; // forms 1..nplurals-1, or null
    int          plural_count; // 0 if msgid takes no %n
};

struct Catalog
{
    const char* language;   // "ar", "he", "fr", "pt-BR", ... (BCP 47-ish, whatever the .po is named)
    PluralRule  rule;
    const CatalogEntry* entries;   // sorted by (context, msgid); dilc emits it that way
    int          entry_count;
    // rule == Function: the form n picks (n >= 0), from dil_plural_rules.h.
    int (*plural_fn)(int n) = nullptr;
};

// Called once per catalog at static-init time by the generated .po-catalog
// .cpp dilc's `--compile-catalog` writes (one per .po file linked into this
// binary). Registering the same language twice replaces the earlier one.
void register_catalog(const Catalog* catalog);

// Switches the active language ("" clears it, so every tr() falls back to
// its source text) and bumps version(). A no-op, not bumping version(), if
// `code` is already current -- so a screen re-asserting its own default
// language doesn't cost a frame of recompute. The app chose: from here on the
// system's language is not followed (set_follow_system(true) goes back).
void set_language(const char* code);
const char* current_language();

//-----------------------------------------------------------------------------
// The system's language
//-----------------------------------------------------------------------------
//
// An app with translations (a .po catalog) or locale tables (LOCALES) follows
// the system's language by default: at startup the host hands over the
// person's languages, most preferred first, and the best match among what the
// app ships becomes the language; a change while the app runs (Android's
// configuration, Windows' WM_SETTINGCHANGE, macOS's locale notification) does
// the same again, through the reactive dTr like any set_language(). An app
// that calls set_language() itself has chosen, and is not followed after.
//
// The match goes down the person's list in order: the same tag, a shorter one
// ("de-CH" -> "de"), any of the same language ("pt-PT" -> "pt-BR"). The app's
// source language (set_source_language(), "en" unless said) counts as shipped
// -- English text for an English speaker, even with only "de" and "fr" .po
// files -- and selects the untranslated text.

// What the host read from the system, most preferred first (BCP 47, "pt-BR").
const std::vector<std::string>& system_languages();

// For hosts (dil/platform/dil_i18n_host.cpp): the system's languages, at
// startup and after every change. Follows them when following, then tells the
// listeners.
void system_languages_changed(const std::vector<std::string>& tags);

// Picks the best of what the app ships for the system's languages and makes it
// current. True when something matched (nothing changes otherwise). Turns
// following back on.
bool set_language_from_system();

// Following on (the default) or off. On applies the system's language at once.
void set_follow_system(bool on);
bool follows_system();

// The language the app's own text is written in; "en" unless said.
void        set_source_language(const char* tag);
const char* source_language();

// For another translation engine (dil::dyntr, an app's own): called after the
// system's languages change, on the frame thread. At most eight.
void add_system_language_listener(void (*fn)());

// The match itself: the first of `available` that the person's `wanted` list
// reaches, by the rule above; "" when none. Exposed for engines and tests.
std::string best_language(const std::vector<std::string>& wanted, const std::vector<std::string>& available);

// What the app ships: every catalog's language and every locale table's tag.
std::vector<std::string> available_languages();

// For hosts, once, before dil_main(): reads the system's languages, follows
// them, and watches for changes (dil/platform/dil_i18n_host.cpp).
void host_start();

// Whether a language code's script reads right to left (ar, he, fa, ur, ...
// -- the ones ISO 15924 calls Arab, Hebr, Thaa). Mirroring, on by default for
// a right-to-left language, reads this once, the same frame set_language()
// runs.
bool is_rtl(const char* code);

// Bumped by every set_language() that actually changes the language. A
// component compares this to what it last saw (dil_emit.cpp's
// seen_language_) in its own sync(), the same way it compares a global's
// version.
uint32_t version();

// The one lookup every dTr()/dTranslate() call compiles to. `context` is
// dTranslate's own context argument, `disambiguation` is dTr's or
// dTranslate's optional one (dil_emit.cpp passes whichever the call had,
// "" for the other) -- a lookup tries context first, then disambiguation, so
// either alone is enough to disambiguate two identical source strings.
// `n` < 0 means no %n was given: look up `source` as its own key and return
// msgstr verbatim, no plural form selection or substitution. `n` >= 0 picks
// a form via plural_index() (`source` itself, with its own literal `%n`,
// is still the lookup key) and substitutes `n` for every `%n` in the result,
//  the caller never sees an un-substituted form.
std::string tr(const std::string& context, const std::string& disambiguation,
               const std::string& source, int n);

// `Number.toLocaleString()` -- JS's own take a locale and a
// formatting-options object; DIL's has neither, since there is already one
// active language (set_language()) to read instead of a value to carry
// around from call to call. `decimals` is dilc's own compile-time fact (0
// for an int, 2 for a real -- see dil_emit.cpp), not something the .dil
// chooses per call. Only the decimal separator and digit grouping change
// with the language; the digits themselves are always ASCII 0-9 (no Arabic-
// Indic digit forms), the other half of what a "locale-aware" number could
// mean and, like complex-script shaping, out of scope for this stage.
std::string format_number(double value, int decimals);

// The active language's decimal separator, '.' or ',': what format_number()
// writes and what a string's toFloat() and isFloat() read.
char decimal_separator();

// ---- Dil.locale(name) -------------------------------------------------------
//
// A Locale is carried as its name ("de_DE"): Dil.locale(name) is the name
// it stands for -- a language alone takes its usual territory ("de" -> "de_DE"),
// a name not known is "C" -- and "" is the active language. What a
// locale knows comes from its CLDR table when the app links one (dil_app's
// LOCALES), else from the few rules DIL has without one (the decimal comma,
// English names); "C" groups no digits.
std::string dil_locale_name(const std::string& name);

// Number.toLocaleString(locale, format, precision), as toString
// writes it: `format` "f" (fixed), "e"/"E" (exponent), "g"/"G" (whichever is
// shorter, trailing zeros dropped); `precision` digits after the point ("f",
// "e") or significant ("g"); halves rounded up; digits grouped by the
// locale's rule in the fixed forms; the locale's own digits and signs.
std::string format_number_as(double value, const std::string& locale, const std::string& format,
                             int precision);

// A number written as `locale` writes it, read back (Number.fromLocaleString):
// its group separators skipped, its own digits, decimal point and signs taken.
// NaN for text that is no number.
double parse_number_as(const std::string& locale, const std::string& text);

// Locale's properties (Locale.decimalPoint, .groupSeparator, .percent,
// .zeroDigit, .exponential, .amText, .pmText) and its numbers
// (.firstDayOfWeek: 0 Sunday .. 6; .textDirection: Dil.LeftToRight 0,
// Dil.RightToLeft 1).
enum class LocaleField : int
{
    DecimalPoint, GroupSeparator, Percent, ZeroDigit, Exponential, AmText, PmText,
    FirstDayOfWeek, TextDirection,
};
std::string locale_text(const std::string& locale, LocaleField field);
int         locale_int(const std::string& locale, LocaleField field);

} // namespace i18n
} // namespace dil
