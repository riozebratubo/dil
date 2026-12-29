// dil::search: the kinds of match and their order, the rules each Options
// switches, the letters a match is made of, and find()'s cheaper answer.
// Names here are plain ASCII, folded to lower case by the test's own Name --
// folding is the caller's, not the engine's.

#include "dil/search/dil_search.h"

#include "dil/test/dil_test.h"

#include <string>
#include <vector>

using dil::search::Options;

namespace {

bool is_lower(char c) { return c >= 'a' && c <= 'z'; }
bool is_upper(char c) { return c >= 'A' && c <= 'Z'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_alnum(char c) { return is_lower(c) || is_upper(c) || is_digit(c); }
char low(char c) { return is_upper(c) ? (char)(c - 'A' + 'a') : c; }

// A name as written, read folded: what an app's own Name does with its
// system's tables.
struct Name
{
    std::string s;

    int  size() const { return (int)s.size(); }
    char at(int i) const { return low(s[(size_t)i]); }
    bool word_start(int i) const
    {
        if (i == 0)
            return true;
        const char a = s[(size_t)i - 1], b = s[(size_t)i];
        if (!is_alnum(a))
            return is_alnum(b);
        if (is_lower(a) && is_upper(b))
            return true;
        return is_digit(a) != is_digit(b);
    }
    int stem() const
    {
        const size_t dot = s.find_last_of('.');
        return dot == std::string::npos || dot == 0 ? size() : (int)dot;
    }
    uint64_t letters() const
    {
        std::string f;
        for (char c : s)
            f += low(c);
        return dil::search::letter_mask(f.data(), f.size());
    }
};

int score(const Options& o, const char* name, const std::string& needle, bool partial = true, std::vector<int>* hits = nullptr)
{
    return dil::search::score(Name{ name }, needle.data(), (int)needle.size(), partial, o, hits);
}

int find(const Options& o, const char* name, const std::string& needle, bool partial = true, int* at = nullptr,
         std::vector<int>* hits = nullptr)
{
    return dil::search::find(Name{ name }, needle.data(), (int)needle.size(), partial, o, at, hits);
}

const Options kFiles    = Options::files();
const Options kLauncher = Options::launcher();

} // namespace

DIL_TEST(Search, the_kinds_of_match_in_their_order)
{
    for (const Options* o : { &kFiles, &kLauncher })
    {
        const int whole = score(*o, "notes", "notes");
        const int start = score(*o, "notes for you", "notes");
        const int word  = score(*o, "my notes here", "notes");
        const int any   = score(*o, "mynotes here", "notes");
        const int order = score(*o, "nine old tests", "nots");
        VERIFY(whole > start);
        VERIFY(start > word);
        VERIFY(word > any);
        VERIFY(any > order);
        VERIFY(order > 0);
        COMPARE(score(*o, "notes", "xyz"), 0);
        COMPARE(score(*o, "notes", "notesandmore"), 0);
    }
}

DIL_TEST(Search, letters_in_order_only_when_asked)
{
    for (const Options* o : { &kFiles, &kLauncher })
    {
        VERIFY(score(*o, "Visual Studio Code", "vsc", true) > 0);
        COMPARE(score(*o, "Visual Studio Code", "vsc", false), 0);
    }
}

DIL_TEST(Search, a_shorter_name_and_an_earlier_place_win)
{
    for (const Options* o : { &kFiles, &kLauncher })
    {
        VERIFY(score(*o, "code", "co") > score(*o, "code editor deluxe", "co"));
        VERIFY(score(*o, "my code", "code") > score(*o, "my own little code", "code"));
    }
}

DIL_TEST(Search, the_letters_matched_are_given)
{
    std::vector<int> hits;
    VERIFY(score(kFiles, "my notes.txt", "notes", true, &hits) > 0);
    VERIFY(hits == (std::vector<int>{ 3, 4, 5, 6, 7 }));
    // In order: the best placing, at the word starts, not the leftmost.
    VERIFY(score(kFiles, "Visual Studio Code", "vsc", true, &hits) > 0);
    VERIFY(hits == (std::vector<int>{ 0, 7, 14 }));
    // With or without them, the score is the same.
    COMPARE(score(kFiles, "Visual Studio Code", "vsc", true, &hits), score(kFiles, "Visual Studio Code", "vsc"));
    COMPARE(score(kFiles, "notes", "xyz", true, &hits), 0);
    VERIFY(hits.empty());
}

DIL_TEST(Search, an_empty_needle_scores_what_the_options_say)
{
    COMPARE(score(kFiles, "notes", ""), 0);
    COMPARE(score(kLauncher, "notes", ""), 1);
    COMPARE(find(kFiles, "notes", ""), 2);
}

DIL_TEST(Options, wildcards_make_a_pattern_over_the_whole_name)
{
    VERIFY(score(kFiles, "song.mp3", "*.mp3") > 0);
    COMPARE(score(kFiles, "song.wav", "*.mp3"), 0);
    VERIFY(score(kFiles, "img_2026_01.jpg", "img_20??*") > 0);
    COMPARE(score(kFiles, "img_19.jpg", "img_20??*"), 0);
    VERIFY(score(kFiles, "a.mp3", "*.mp3") > score(kFiles, "a much longer name.mp3", "*.mp3"));
    // Off, a star is a letter like any other.
    COMPARE(score(kLauncher, "song.mp3", "*.mp3"), 0);
    VERIFY(score(kLauncher, "5 * 3", "* 3") > 0);
    std::vector<int> hits;
    VERIFY(score(kFiles, "song.mp3", "s*.mp3", true, &hits) > 0);
    VERIFY(hits == (std::vector<int>{ 0, 4, 5, 6, 7 }));
}

DIL_TEST(Options, the_stem_counts_as_the_whole_name)
{
    VERIFY(score(kFiles, "notes.txt", "notes") > score(kFiles, "notes2.txt", "notes"));
    Options plain = kFiles;
    plain.stem    = false;
    VERIFY(score(kFiles, "notes.txt", "notes") > score(plain, "notes.txt", "notes"));
}

DIL_TEST(Options, words_in_any_order)
{
    VERIFY(score(kLauncher, "Visual Studio Code", "stu vis", false) > 0);
    COMPARE(score(kLauncher, "Visual Studio Code", "stu xyz", false), 0);
    // Under the needle held as one piece, over its letters merely in order.
    VERIFY(score(kLauncher, "Visual Studio Code", "stu vis") < score(kLauncher, "a b visual studio code", "visual studio"));
    VERIFY(score(kLauncher, "Visual Studio Code", "stu vis") > score(kLauncher, "Visual Studio Code", "vsc"));
    // A space typed after a word still finds it.
    VERIFY(score(kLauncher, "Visual Studio Code", "sual ", false) > 0);
    // Off: no match unless held as written.
    COMPARE(score(kFiles, "Visual Studio Code", "stu vis", false), 0);
}

DIL_TEST(Options, one_letter_only_at_a_words_start)
{
    VERIFY(score(kLauncher, "Notepad", "n") > 0);
    COMPARE(score(kLauncher, "Notepad", "o"), 0);
    VERIFY(score(kLauncher, "Visual Studio", "s") > 0);
    VERIFY(score(kFiles, "Notepad", "o") > 0);   // off: anywhere
    // A one-letter word of a longer needle the same.
    VERIFY(score(kLauncher, "Visual Studio", "visual s", false) > 0);
    COMPARE(score(kLauncher, "Visual Studio", "studio i", false), 0);
}

DIL_TEST(Options, a_short_needle_begins_at_a_word)
{
    COMPARE(score(kLauncher, "Snipping Tool", "np"), 0);
    VERIFY(score(kLauncher, "Windows PowerShell", "ps") > 0);
    VERIFY(score(kFiles, "Snipping Tool", "np") > 0);   // strict_len 0: anywhere
}

DIL_TEST(Options, a_letter_the_name_lacks_is_no_match)
{
    COMPARE(score(kLauncher, "Visual Studio Code", "vsx"), 0);
    VERIFY(score(kLauncher, "Visual Studio Code", "vso") > 0);
}

DIL_TEST(Options, a_bounded_score_stays_under_one_held_as_written)
{
    // Every letter at a word's start and beside the one before, with one gap
    // so the name does not hold the needle as written.
    std::string half, needle;
    for (int i = 0; i < 150; ++i)
        half += "A1";
    for (char c : half + half)
        needle += low(c);
    const std::string name = half + "zz" + half;
    const int bounded = score(kLauncher, name.c_str(), needle);
    VERIFY(bounded > 0);
    VERIFY(bounded <= kLauncher.order_most);
    VERIFY(bounded < kLauncher.words_base);
    Options loose      = kLauncher;
    loose.order_bounded = false;
    VERIFY(score(loose, name.c_str(), needle) > kLauncher.order_most);
}

DIL_TEST(Options, a_long_name_takes_the_first_way_found)
{
    // Past first_way_past the letters are taken where they are first found.
    std::string name = "a";
    name += std::string(600, '-');
    name += "a-b";
    std::vector<int> first, best;
    Options          all = kFiles;
    all.first_way_past   = 0;
    VERIFY(score(kFiles, name.c_str(), "ab", true, &first) > 0);
    score(all, name.c_str(), "ab", true, &best);   // (so far into a long name its score is low: the way is what is looked at)
    VERIFY(first == (std::vector<int>{ 0, 603 }));
    VERIFY(best == (std::vector<int>{ 601, 603 }));
}

DIL_TEST(Find, held_in_order_or_not_at_all)
{
    int              at = -1;
    std::vector<int> hits;
    COMPARE(find(kFiles, "My Documents", "doc", false, &at, &hits), 2);
    COMPARE(at, 3);
    VERIFY(hits == (std::vector<int>{ 3, 4, 5 }));
    hits.clear();
    COMPARE(find(kFiles, "documents", "dcmn", true, nullptr, &hits), 1);
    VERIFY(hits == (std::vector<int>{ 0, 2, 4, 6 }));
    COMPARE(find(kFiles, "documents", "dcmn", false), 0);
    hits.clear();
    COMPARE(find(kFiles, "documents", "xyz", true, nullptr, &hits), 0);
    VERIFY(hits.empty());
    COMPARE(find(kFiles, "song.mp3", "*.mp3", false), 2);
    COMPARE(find(kFiles, "song.wav", "*.mp3", false), 0);
}

DIL_TEST(Folded, a_name_folded_ahead_of_time)
{
    const std::string       text = "visual studio";
    const std::vector<bool> starts = { 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0 };
    dil::search::Folded<char> n;
    n.text   = text.data();
    n.length = (int)text.size();
    n.starts = &starts;
    n.mask   = dil::search::letter_mask(text.data(), text.size());
    const std::string a = "studio", b = "vs", c = "vq";
    VERIFY(dil::search::score(n, a.data(), (int)a.size(), false, kLauncher) > kLauncher.held);
    VERIFY(dil::search::score(n, b.data(), (int)b.size(), true, kLauncher) > 0);
    COMPARE(dil::search::score(n, c.data(), (int)c.size(), true, kLauncher), 0);
}
