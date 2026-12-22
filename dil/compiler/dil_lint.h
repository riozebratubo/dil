// DIL compiler: the linter, `dilc --lint`.
//
// Rules run over a file that has been parsed and checked -- after sema -- so
// a finding is about what a name resolved to, never a guess at it. Each rule
// is off, a warning or an error, by default and by `.dillint`.
#pragma once

#include <string>
#include <vector>

#include "dil_ast.h"

namespace dilc {

struct Info;

enum class LintLevel
{
    Off,
    Warn,
    Error,
};

struct LintRule
{
    const char* id;
    const char* group;     // unused, suspicious, performance, a11y
    LintLevel   level;     // by default
    const char* summary;
};

// Every rule, in the order `dilc --lint --rules` lists them.
const std::vector<LintRule>& lint_rules();

struct LintFinding
{
    Loc         loc;
    std::string rule;
    std::string message;
    LintLevel   level = LintLevel::Warn;
};

// The levels for a file: the defaults, with `.dillint` (the nearest one above
// the file) applied. Unknown rule names in it come back in `problems`.
struct LintConfig
{
    std::vector<std::pair<std::string, LintLevel>> levels;
    std::vector<std::string>                       problems;

    LintLevel level_of(const std::string& rule) const;
};

LintConfig lint_config_for(const std::string& path);

// The findings for one checked file, suppression comments in `source`
// applied, in source order.
std::vector<LintFinding> lint_file(const File& file, const std::vector<Info>& infos,
                                   const std::string& path, const std::string& source,
                                   const LintConfig& cfg);

} // namespace dilc
