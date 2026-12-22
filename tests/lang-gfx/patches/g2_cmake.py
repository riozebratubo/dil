"""dil_gradient.cpp in the source lists, after the fxc headers."""
import pathlib, sys
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/CMakeLists.txt', [
("""        set_source_files_properties("${DIL_ROOT}/render/dil_d3d11.cpp" PROPERTIES OBJECT_DEPENDS "${_outs}")""",
 """        set_source_files_properties("${DIL_ROOT}/render/dil_d3d11.cpp" "${DIL_ROOT}/render/dil_gradient.cpp"
                                    PROPERTIES OBJECT_DEPENDS "${_outs}")"""),
("""              "${DIL_ROOT}/render/dil_path_text.cpp"
""", """              "${DIL_ROOT}/render/dil_path_text.cpp"
              # gradients through a shader variant, and the ramp
              # atlas; reached only by code that draws a gradient.
              "${DIL_ROOT}/render/dil_gradient.cpp"
"""),
])
patch('dil/preview/CMakeLists.txt', [
("""set_source_files_properties("${DIL_DIR}/render/dil_d3d11.cpp" PROPERTIES OBJECT_DEPENDS "${_d3d11_outs}")""",
 """set_source_files_properties("${DIL_DIR}/render/dil_d3d11.cpp" "${DIL_DIR}/render/dil_gradient.cpp"
                            PROPERTIES OBJECT_DEPENDS "${_d3d11_outs}")"""),
("""    "${DIL_DIR}/render/dil_path_text.cpp"  # PathText
""", """    "${DIL_DIR}/render/dil_path_text.cpp"  # PathText
    "${DIL_DIR}/render/dil_gradient.cpp"   # the graphics work: gradient variant + ramp atlas
"""),
])
print('ok')

patch('dil/cmake/dil_linux.cmake', [
("""    set_source_files_properties("${DIL_ROOT}/render/dil_vulkan.cpp" PROPERTIES
        OBJECT_DEPENDS "${_vk_dir}/dil_spirv_builtins.h")""",
 """    set_source_files_properties("${DIL_ROOT}/render/dil_vulkan.cpp" "${DIL_ROOT}/render/dil_gradient.cpp" PROPERTIES
        OBJECT_DEPENDS "${_vk_dir}/dil_spirv_builtins.h")"""),
])
patch('dil/CMakeLists.txt', [
("""        set_source_files_properties("${DIL_ROOT}/render/dil_metal.mm" PROPERTIES""",
 """        set_source_files_properties("${DIL_ROOT}/render/dil_metal.mm" "${DIL_ROOT}/render/dil_gradient.cpp" PROPERTIES"""),
])
print('ok2')
