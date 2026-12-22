"""v9 stage 6, answer 26: memory per delegate in the preview's inspector.

A view block's copies made by the view are measured as they are made: what the
process heap grew by across the copy's construction and its first compute --
the strings and vectors its elements allocate included, the copy's own object
not -- averaged per block. A block's count now also says how many copies are set
aside for reuse. The dump and the inspector show live, set aside, heap a copy,
and the bytes all of it comes to."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

# ---- the pool keeps what was measured ----------------------------------------
p = Patch('dil/runtime/dil_pool.h')
p.rep(r'''    size_t spare() const { return free_.size(); }
    size_t made() const { return made_; }
    size_t dropped() const { return dropped_; }
    size_t allocated() const { return allocated_; }

private:
    std::vector<void*> free_;
    size_t             made_      = 0;
    size_t             dropped_   = 0;
    size_t             allocated_ = 0;
};''', r'''    size_t spare() const { return free_.size(); }
    size_t made() const { return made_; }
    size_t dropped() const { return dropped_; }
    size_t allocated() const { return allocated_; }

    // What making a copy asked of the heap beyond the copy itself, as the
    // preview measures it around a view's copies: `bytes` is how far the heap
    // grew, and `new_memory` whether the copy's own object was part of that.
    // -1 until something is measured. Nothing measures on a device.
    void note_heap(long long bytes, bool new_memory)
    {
        if (new_memory)
            bytes -= (long long)sizeof(T);
        heap_sum_ += bytes > 0 ? bytes : 0;
        ++heap_n_;
    }
    long heap_per_copy() const { return heap_n_ ? (long)(heap_sum_ / heap_n_) : -1; }

private:
    std::vector<void*> free_;
    size_t             made_      = 0;
    size_t             dropped_   = 0;
    size_t             allocated_ = 0;
    long long          heap_sum_  = 0;
    long long          heap_n_    = 0;
};''')
p.save()

# ---- what the inspector reads ------------------------------------------------
r = Patch('dil/runtime/dil_reflect.h')
r.rep(r'''struct BlockCount
{
    int live      = 0;
    int spare     = 0;
    int made      = 0;
    int dropped   = 0;
    int allocated = 0;   // times its pool asked the heap for memory
    int bytes     = 0;   // what one copy weighs
};''', r'''struct BlockCount
{
    int live      = 0;
    int spare     = 0;
    int made      = 0;
    int dropped   = 0;
    int allocated = 0;   // times its pool asked the heap for memory
    int bytes     = 0;   // what one copy weighs
    int parked    = 0;   // v9 stage 6: set aside by a view for reuse, still whole
    int heap      = -1;  // what one copy holds on the heap besides, as measured; -1 unknown
};

// v9 stage 6: bytes the process heap holds now, for measuring what making
// something allocates. Every module of the preview allocates from it.
size_t heap_in_use();''')
r.save()

c = Patch('dil/runtime/dil_reflect.cpp')
c.rep(r'''#include "dil/runtime/dil_reflect.h"

#include <stdio.h>
''', r'''#include "dil/runtime/dil_reflect.h"

#include <stdio.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <malloc.h>
#endif
''')
c.rep(r'''// Counters for one frame: how much work a screen actually did.''', r'''// v9 stage 6. The CRT the preview is built with allocates from the process
// heap, whose summary counts bytes as they were asked for; elsewhere mallinfo's
// bytes in use.
size_t heap_in_use()
{
#ifdef _WIN32
    HEAP_SUMMARY hs = {};
    hs.cb = sizeof(hs);
    return HeapSummary(GetProcessHeap(), 0, &hs) ? (size_t)hs.cbAllocated : 0;
#else
    return (size_t)mallinfo().uordblks;
#endif
}

// Counters for one frame: how much work a screen actually did.''')
c.save()

# ---- generated code ------------------------------------------------------------
e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''                 "    auto add_ = [out_](int b_, int bytes_, size_t live_, const auto& pool_) {\n"
                 "        out_[b_].live      += (int)live_;\n"
                 "        out_[b_].spare     += (int)pool_.spare();\n"
                 "        out_[b_].made      += (int)pool_.made();\n"
                 "        out_[b_].dropped   += (int)pool_.dropped();\n"
                 "        out_[b_].allocated += (int)pool_.allocated();\n"
                 "        out_[b_].bytes      = bytes_;\n"
                 "    };\n";''', r'''                 "    auto add_ = [out_](int b_, int bytes_, size_t live_, const auto& pool_) {\n"
                 "        out_[b_].live      += (int)live_;\n"
                 "        out_[b_].spare     += (int)pool_.spare();\n"
                 "        out_[b_].made      += (int)pool_.made();\n"
                 "        out_[b_].dropped   += (int)pool_.dropped();\n"
                 "        out_[b_].allocated += (int)pool_.allocated();\n"
                 "        out_[b_].bytes      = bytes_;\n"
                 "        if (pool_.heap_per_copy() >= 0)\n"
                 "            out_[b_].heap = (int)pool_.heap_per_copy();\n"
                 "    };\n";''')
e.rep(r'''            o << in << "add_(" << rep->repeat_index << ", (int)sizeof(" << info.comp->name << "::"
              << rep_cls(*rep) << "), " << at << rep_vec(*rep) << ".size(), " << at << rep_vec(*rep)
              << ".pool());\n";''', r'''            o << in << "add_(" << rep->repeat_index << ", (int)sizeof(" << info.comp->name << "::"
              << rep_cls(*rep) << "), " << at << rep_vec(*rep) << ".size(), " << at << rep_vec(*rep)
              << ".pool());\n";
            if (rep->in_view && view_reuses(*rep))
                o << in << "out_[" << rep->repeat_index << "].parked += (int)" << at << rep_vec(*rep)
                  << "parked_.size();\n";''')

# measuring a view's copies as they are made: ListView, GridView, PathView, and
# a section's labels
e.rep(r'''        o << "\nvoid* " << scope << "::dil_view" << n << "_make_(void* s_, int row_, const dil::Ctx* c_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
             "    " << cls << "* r_ = s->" << vec << ".pool().make("
          << (rep.owning_repeat ? "s->o_, s, row_" : "s, row_") << ");\n"
             "    s->" << vec << ".items().push_back(r_);\n"
             "    if (c_)\n    {\n"
             "        // Computed once now, so the view can measure it.\n"
             "        r_->dil_attach_(c_);\n"
             "        r_->dil_sync_(*c_);\n"
             "        r_->dil_flush_(*c_, 0);\n"
             "    }\n"
             "    return r_;\n}\n";''', r'''        o << "\nvoid* " << scope << "::dil_view" << n << "_make_(void* s_, int row_, const dil::Ctx* c_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
          << heap_before("s->" + vec) <<
             "    " << cls << "* r_ = s->" << vec << ".pool().make("
          << (rep.owning_repeat ? "s->o_, s, row_" : "s, row_") << ");\n"
          << heap_between() <<
             "    s->" << vec << ".items().push_back(r_);\n"
          << heap_resume() <<
             "    if (c_)\n    {\n"
             "        // Computed once now, so the view can measure it.\n"
             "        r_->dil_attach_(c_);\n"
             "        r_->dil_sync_(*c_);\n"
             "        r_->dil_flush_(*c_, 0);\n"
             "    }\n"
          << heap_after("s->" + vec) <<
             "    return r_;\n}\n";''')
e.rep(r'''    // v9 stage 5: whether a view block's copies are a table's cells.''', r'''    // v9 stage 6: in the preview, what the heap grew by while a view made a
    // copy -- its construction and its first compute, not the vector holding it
    // -- noted on the block's pool for the inspector.
    static std::string heap_before(const std::string& vec)
    {
        return "#ifdef DIL_PREVIEW\n"
               "    const size_t heap_new0_ = " + vec + ".pool().allocated();\n"
               "    const size_t heap0_     = dil::heap_in_use();\n"
               "#endif\n";
    }
    static std::string heap_between()
    {
        return "#ifdef DIL_PREVIEW\n"
               "    const size_t heap1_ = dil::heap_in_use();\n"
               "#endif\n";
    }
    static std::string heap_resume()
    {
        return "#ifdef DIL_PREVIEW\n"
               "    const size_t heap2_ = dil::heap_in_use();\n"
               "#endif\n";
    }
    static std::string heap_after(const std::string& vec)
    {
        return "#ifdef DIL_PREVIEW\n"
               "    " + vec + ".pool().note_heap((long long)heap1_ - (long long)heap0_ + "
               "(long long)dil::heap_in_use() - (long long)heap2_, " + vec + ".pool().allocated() != heap_new0_);\n"
               "#endif\n";
    }

    // v9 stage 5: whether a view block's copies are a table's cells.''')
e.rep(r'''        o << "\nvoid* " << scope << "::dil_table" << n << "_make_(void* s_, int row_, int col_, const dil::Ctx* c_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
             "    " << cls << "* r_ = s->" << vec << ".pool().make("
          << (rep.owning_repeat ? "s->o_, s, " : "s, ") << (across ? "col_" : "row_") << ");\n"
             "    s->" << vec << ".items().push_back(r_);\n"
             "    r_->dil_set_cell_(row_, col_);\n"
             "    if (c_)\n    {\n"
             "        // Computed once now, so the table can measure it.\n"
             "        r_->dil_attach_(c_);\n"
             "        r_->dil_sync_(*c_);\n"
             "        r_->dil_flush_(*c_, 0);\n"
             "    }\n"
             "    return r_;\n}\n";''', r'''        o << "\nvoid* " << scope << "::dil_table" << n << "_make_(void* s_, int row_, int col_, const dil::Ctx* c_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
          << heap_before("s->" + vec) <<
             "    " << cls << "* r_ = s->" << vec << ".pool().make("
          << (rep.owning_repeat ? "s->o_, s, " : "s, ") << (across ? "col_" : "row_") << ");\n"
          << heap_between() <<
             "    s->" << vec << ".items().push_back(r_);\n"
          << heap_resume() <<
             "    r_->dil_set_cell_(row_, col_);\n"
             "    if (c_)\n    {\n"
             "        // Computed once now, so the table can measure it.\n"
             "        r_->dil_attach_(c_);\n"
             "        r_->dil_sync_(*c_);\n"
             "        r_->dil_flush_(*c_, 0);\n"
             "    }\n"
          << heap_after("s->" + vec) <<
             "    return r_;\n}\n";''')
e.save()

# ---- the preview shows it ------------------------------------------------------------
v = Patch('dil/preview/dil_preview.cpp')
v.rep(r'''// v9 stage 3: what was created while running, counted by type, through the
// screen's list and the lists of what it created, depth first.
void count_created(''', r'''// v9 stage 6: what a block's copies come to: every copy that exists -- live or
// set aside -- with what it holds on the heap, and the memory its pool keeps.
long block_total(const dil::BlockCount& b)
{
    const long heap = b.heap > 0 ? b.heap : 0;
    return (long)(b.live + b.parked) * (b.bytes + heap) + (long)b.spare * b.bytes;
}

// v9 stage 3: what was created while running, counted by type, through the
// screen's list and the lists of what it created, depth first.
void count_created(''')
v.rep(r'''        fprintf(f, "\n# blocks: live copies, kept in the pool, made and dropped so far, "
                   "heap allocations, bytes a copy\n");
        for (int i = 0; i < t->block_count; ++i)
            fprintf(f, "block %2d  %-24s live %4d  spare %4d  made %5d  dropped %5d  alloc %4d  bytes %d\n",
                    i, t->blocks[i].name, n[(size_t)i].live, n[(size_t)i].spare, n[(size_t)i].made,
                    n[(size_t)i].dropped, n[(size_t)i].allocated, n[(size_t)i].bytes);''', r'''        fprintf(f, "\n# blocks: live copies, set aside by a view for reuse, kept in the pool, made and "
                   "dropped so far, heap allocations, bytes a copy, heap a copy holds besides (-1 not "
                   "measured), and all of it\n");
        for (int i = 0; i < t->block_count; ++i)
        {
            const dil::BlockCount& b = n[(size_t)i];
            fprintf(f, "block %2d  %-24s live %4d  parked %3d  spare %4d  made %5d  dropped %5d  alloc %4d  "
                       "bytes %d  heap %d  total %ld\n",
                    i, t->blocks[i].name, b.live, b.parked, b.spare, b.made, b.dropped, b.allocated, b.bytes,
                    b.heap, block_total(b));
        }''')
v.rep(r'''    // ---- v9: repeated blocks ---------------------------------------------------
    if (t->block_count > 0 && t->block_counts && ImGui::TreeNode("blocks"))
    {
        std::vector<dil::BlockCount> counts((size_t)t->block_count);
        t->block_counts(g.screen, counts.data());
        int live = 0;
        long bytes = 0;
        for (const dil::BlockCount& b : counts)
        {
            live += b.live;
            bytes += (long)b.live * b.bytes;
        }
        ImGui::TextDisabled("%d copies live, %ld bytes of them", live, bytes);
        if (ImGui::BeginTable("##blocks", 6,
                              ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg))
        {
            ImGui::TableSetupColumn("block");
            ImGui::TableSetupColumn("live");
            ImGui::TableSetupColumn("spare");
            ImGui::TableSetupColumn("made");
            ImGui::TableSetupColumn("dropped");
            ImGui::TableSetupColumn("bytes");''', r'''    // ---- v9: repeated blocks ---------------------------------------------------
    if (t->block_count > 0 && t->block_counts && ImGui::TreeNode("blocks"))
    {
        std::vector<dil::BlockCount> counts((size_t)t->block_count);
        t->block_counts(g.screen, counts.data());
        int  live = 0, parked = 0;
        long bytes = 0;
        for (const dil::BlockCount& b : counts)
        {
            live   += b.live;
            parked += b.parked;
            bytes  += block_total(b);
        }
        ImGui::TextDisabled("%d copies live, %d set aside, %ld bytes with what they hold", live, parked, bytes);
        if (ImGui::BeginTable("##blocks", 8,
                              ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg))
        {
            ImGui::TableSetupColumn("block");
            ImGui::TableSetupColumn("live");
            ImGui::TableSetupColumn("aside");
            ImGui::TableSetupColumn("spare");
            ImGui::TableSetupColumn("made");
            ImGui::TableSetupColumn("dropped");
            ImGui::TableSetupColumn("bytes");
            ImGui::TableSetupColumn("heap");''')
v.rep(r'''                ImGui::TableNextColumn();
                ImGui::Text("%d", counts[(size_t)i].live);
                ImGui::TableNextColumn();
                ImGui::Text("%d", counts[(size_t)i].spare);''', r'''                ImGui::TableNextColumn();
                ImGui::Text("%d", counts[(size_t)i].live);
                ImGui::TableNextColumn();
                ImGui::Text("%d", counts[(size_t)i].parked);
                ImGui::TableNextColumn();
                ImGui::Text("%d", counts[(size_t)i].spare);''')
v.rep(r'''                ImGui::TableNextColumn();
                ImGui::Text("%d", counts[(size_t)i].bytes);''', r'''                ImGui::TableNextColumn();
                ImGui::Text("%d", counts[(size_t)i].bytes);
                ImGui::TableNextColumn();
                if (counts[(size_t)i].heap >= 0)
                    ImGui::Text("%d", counts[(size_t)i].heap);
                else
                    ImGui::TextDisabled("-");''')
v.save()
print('ok')
