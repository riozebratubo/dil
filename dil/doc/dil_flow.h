// DIL - dil::doc's model of a document: the blocks of text and the tables it
// flows in, in order, made from the parsed nodes and their styles. It holds no
// geometry; the layout works from this.
//
// Positions are what a reader saves to come back to, so they are fixed here.
// They count UTF-16 units. A block takes its text and one more for the break
// that ends it. A line break is U+2028 in the text and a picture U+FFFC. A
// table is preceded and followed by a block, its cells follow one another, row
// by row as written, and a short row is made up with empty cells.
#pragma once

#include "dil/doc/dil_style.h"

#include <map>

namespace dil {
namespace doc {
namespace flow {

constexpr char32_t kLineBreak = 0x2028;
constexpr char32_t kPicture = 0xFFFC;

// The text from `at` (a character of Block::text) to the next run.
struct Run
{
    int at = 0;
    int node = -1;          // the element whose style it has
    int link = -1;          // the <a href> it is in
};

struct Block
{
    int            pos = 0;
    int            len = 1;         // UTF-16 units, the block's own break included
    int            node = -1;       // the element it belongs to: its margins, background, breaks
    std::u32string text;
    std::vector<Run> runs;
    std::vector<int> pictures;      // the <img> of each kPicture, in order
    bool           rule = false;    // an <hr>: a line across, no text
    bool           marked = false;  // carries a list marker
    css::ListType  marker = css::ListType::Disc;
    int            number = 0;      // what a numbered marker says
};

// One of the two is not -1.
struct Item
{
    int block = -1;
    int table = -1;
};

struct Cell
{
    int node = -1;          // -1: made up, for a short row
    int row = 0, column = 0;
    int rows = 1, columns = 1;
    std::vector<Item> items;
};

struct Table
{
    int node = -1;
    int rows = 0, columns = 0;
    std::vector<Cell> cells;        // in position order
};

struct Flow
{
    std::vector<Block> blocks;      // in position order
    std::vector<Table> tables;
    std::vector<Item>  body;
    std::map<std::string, int> anchors;    // id, or an <a>'s name, to position
    std::string title;
    int length = 0;
};

Flow build(const html::Dom& dom, const std::vector<css::Style>& styles);

} // namespace flow
} // namespace doc
} // namespace dil
