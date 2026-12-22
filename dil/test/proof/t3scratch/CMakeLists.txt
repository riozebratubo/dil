#
# DIL Test scratch probes, kept per the intermediary-artifacts
# policy rather than deleted: smoke.test.dil (registration + rows +
# verify/compare), fail.test.dil (a deliberate failure: the test passes when
# the harness reports it exactly -- the line, actual and expected, where),
# click.test.dil (tap() against a real MouseArea). The official proof suites
# (one per v8-v10 area) are dil/test/proof/t3/.
#
#   cmake -S dil/test/proof/t3scratch -B build/dil-test-proof-t3scratch
#   cmake --build build/dil-test-proof-t3scratch --config Release
#
cmake_minimum_required(VERSION 3.22)
project(dil_test_proof_t3scratch CXX)

get_filename_component(DIL_TEST_PROOF_T3SCRATCH_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
include("${DIL_TEST_PROOF_T3SCRATCH_ROOT}/dil/CMakeLists.txt")

dil_add_test(t3_smoke DIL smoke.test.dil)
dil_add_test(t3_fail  DIL fail.test.dil)
dil_add_test(t3_click DIL click.test.dil)

# fail.test.dil's compare(n + 1, 5) must fail, and say so the way the harness
# promises: what was compared, both values, the .dil line, and one failure in
# the totals. A pass regex replaces the exit code as the verdict, so this is
# green exactly while the message is right (and red if the case ever passed).
set_tests_properties(t3_fail PROPERTIES PASS_REGULAR_EXPRESSION
    "FAIL!  : FailTest::test_fails\\(\\) Compared values are not the same[\r\n]+ +Actual +\\(n \\+ 1\\): 1[\r\n]+ +Expected \\(5\\) +: 5[\r\n]+ +Loc: \\[fail\\.test\\.dil\\(5\\)\\][\r\n]+Totals: 0 passed, 1 failed")
