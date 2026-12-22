"""Add the new compiler and runtime units to every source list."""
import os

root = os.path.normpath(os.path.join(os.path.dirname(__file__), '..', '..'))


def patch(rel, a, b):
    p = os.path.join(root, rel)
    s = open(p, encoding='utf-8').read()
    if b in s:
        print('already', rel)
        return
    assert s.count(a) == 1, (rel, a)
    s = s.replace(a, b, 1)
    open(p, 'w', encoding='utf-8', newline='').write(s)
    print('patched', rel)


patch('dil/compiler/CMakeLists.txt',
      """    dil_qry_emit.cpp
""",
      """    dil_qry_emit.cpp
    # The fourth front end: .nav, the routes an app declares.
    # Lowered to a global and to the Navigator's dispatch, both .dil text the
    # parser above reads: no sema or emitter of its own.
    dil_nav_front.cpp
    dil_nav_lower.cpp
""")

patch('tests/net-req/req-build-dilc.ps1',
      """    "$c\\dil_qry_check.cpp", "$c\\dil_qry_map.cpp", "$c\\dil_qry_emit.cpp",
""",
      """    "$c\\dil_qry_check.cpp", "$c\\dil_qry_map.cpp", "$c\\dil_qry_emit.cpp",
    "$c\\dil_nav_front.cpp", "$c\\dil_nav_lower.cpp",
""")

patch('dil/CMakeLists.txt',
      """              "${DIL_ROOT}/runtime/dil_nav.cpp"
""",
      """              "${DIL_ROOT}/runtime/dil_nav.cpp"
              # A Navigator's back stack, links and persisted lines
              #: reached only by an app that declares a .nav.
              "${DIL_ROOT}/runtime/dil_navigator.cpp"
""")

patch('dil/preview/CMakeLists.txt',
      """    "${DIL_DIR}/runtime/dil_nav.cpp"              # StackView, TabBar, SwipeView, SplitView
""",
      """    "${DIL_DIR}/runtime/dil_nav.cpp"              # StackView, TabBar, SwipeView, SplitView
    "${DIL_DIR}/runtime/dil_navigator.cpp"        # a Navigator's back stack
""")
