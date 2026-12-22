// dilc: room to recurse.
//
// The parser, sema and the emitter walk the tree by recursion, and a tree is
// as deep as what was written: a sum of 200 terms is 200 levels of it. On the
// 1 MB stack a Windows process starts with, about 170 was all sema had room
// for -- and what came after was no error but the process gone, exit code
// 0xC00000FD and not a word. So the compiler runs on a thread whose stack is
// big enough for anything the parser lets through (dil_parser.h's limits),
// and the parser says so in words when something is deeper than that.
#pragma once

#include <cstddef>
#include <functional>

namespace dilc {

// Runs `fn` to its end on a thread with `bytes` of stack. On this thread,
// when no such thread can be made.
void run_with_stack(size_t bytes, const std::function<void()>& fn);

} // namespace dilc
