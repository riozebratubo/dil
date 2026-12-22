// Probe kept from writing docs/TESTING.md (2026-10-19). Pasted temporarily into
// samples/testingguide/tests/screen_test.cpp and run with
//   .\tools\docs-guides\testing\run.ps1 -Exe screen_test -TestArgs 'SplitterScreen/probe*'
//
// Finding: Screen<T>::settle() right after a C++ write (s->set_amount("0"))
// returns at once -- dil::take_frame_wants() reports idle, because a set_ made
// outside a frame registers no "wants a frame" -- so no frame runs and every
// binding that reads the property (share, the TextField's text) is still the
// old value. Output:
//   frame 0 amount=0 share=0.00 each      (loop of s.frame(): recomputed at once)
//   settled=yes amount=0 share= field=    (settle(): nothing recomputed)
// The guide's rule: after writing a property from a test, s.frame() once
// (or advance()) before settle()/reading what depends on it.

DIL_TEST_F(SplitterScreen, probe_twoway)
{
    Screen<ui::Splitter> s;
    s->set_amount("0");
    for (int i = 0; i < 6; ++i)
    {
        s.frame();
        dil::test::detail::note("frame " + std::to_string(i) + " amount=" + s->amount() + " share=" + s->share(), DIL_TEST_LOC_);
    }
    Screen<ui::Splitter> t;
    t->set_amount("0");
    const bool settled = t.settle();
    dil::test::detail::note(std::string("settled=") + (settled ? "yes" : "no") + " amount=" + t->amount() + " share=" + t->share() + " field=" + t.find("#amountField").prop("text"), DIL_TEST_LOC_);
}
