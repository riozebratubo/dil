// qt2dil - Qt translations: .ts -> .po, and the catalog C++ dilc compiles from it (Q8).
#pragma once

#include <string>
#include <vector>

#include "qt2dil.h"
#include "qt2dil_project.h"

namespace qt2dil {

struct TsResult
{
    std::vector<std::string> po_files;       // i18n/<lang>.po, relative to the output directory
    std::vector<std::string> catalog_cpp;    // i18n/<lang>.catalog.cpp
    std::vector<std::string> languages;      // "pt_BR"
};

// Reads every .ts of the project, writes one .po per language into <out>/i18n/ and, with dilc beside this
// executable, its catalog source (`dilc --compile-catalog`). Plural forms (numerus) become msgid_plural entries.
TsResult convert_ts(const Project& p, const Options& opt, Report& rep);

// One .ts as .po text (the whole conversion's core, exposed for tests): returns the language code.
struct TsMessage
{
    std::string context, source, comment, location;
    std::vector<std::string> forms;     // the translation; several for a numerus message
    bool numerus = false, unfinished = false, obsolete = false;
};
bool parse_ts(const std::string& xml, std::string& language, std::vector<TsMessage>& out);
std::string write_po(const std::string& language, const std::vector<TsMessage>& messages, std::vector<std::string>& notes);

} // namespace qt2dil
