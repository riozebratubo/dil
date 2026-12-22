# Opt-in linting during the build:
#
#     dil_app(... LINT)
#
# With it, dilc runs the linter's rules over each of the app's .dil files as
# it compiles them (`dilc --lint`): findings are printed as warnings, and a rule
# that the project's `.dillint` makes an error fails the build. Without it the
# build does not lint at all; `dilc --lint <file>` and the language server
# still do, on demand.
#
# dil_app() strips the word from its arguments and sets DIL_LINT, which
# dil_add_ui() reads for dilc's arguments.

# Splits LINT out of the arguments: <rest> gets everything else.
function(dil_lint_split_args rest)
    set(_rest "")
    set(_on FALSE)
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "LINT")
            set(_on TRUE)
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_LINT  "${_on}"   PARENT_SCOPE)
    set(${rest}   "${_rest}" PARENT_SCOPE)
endfunction()

# dilc's argument for it: --lint, or nothing.
function(dil_lint_dilc_args out)
    if(DIL_LINT)
        set(${out} --lint PARENT_SCOPE)
    else()
        set(${out} "" PARENT_SCOPE)
    endif()
endfunction()
