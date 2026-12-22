# Dynamic layouts from data.
#
#     dil_app(... DYNAMIC)                   # the runtime primitives only
#     dil_app(... DYNAMIC Button Card)       # and these components, by name
#
# DYNAMIC   lets a screen hold `Host { }` (dilc --module dynamic) and links
#           dil::dyn: the registry, the store, the JSON builder, the Ed25519
#           check for signed documents (dil/dyn). The words after it are the
#           compiled components -- the app's own or shipped controls -- a
#           document may name beside the primitives; each one's .dil.cpp gets a
#           table of its properties and callbacks (dilc --dyn <Name>), and no
#           other component carries one.
#
# The build writes gen/dil_dyn_primitives.cpp (the primitives' table, dilc
# --dyn-primitives) into the app, and gen/dil-layout.schema.json (dilc
# --schema): the JSON Schema of the app's documents, for validating them
# elsewhere and for an editor's completion. dil_app() strips the words from its
# arguments and sets DIL_DYNAMIC and DIL_DYNAMIC_COMPONENTS.

# Splits DYNAMIC and its names out of the arguments: <rest> gets everything else.
# A name is a component's (Card, StatTile); an all-capitals word is dil_app()'s
# next keyword and a .dil file is a screen, either of which ends the list.
function(dil_dynamic_split_args rest)
    set(_rest "")
    set(_mode "")
    set(_on FALSE)
    set(_names "")
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "DYNAMIC")
            set(_mode "DYNAMIC")
            set(_on TRUE)
        elseif(_a MATCHES "^[A-Z][A-Z_0-9]+$" OR _a MATCHES "\\.dil$")
            set(_mode "")
            list(APPEND _rest "${_a}")
        elseif(_mode STREQUAL "DYNAMIC")
            if(NOT _a MATCHES "^[A-Z][A-Za-z0-9_]*$")
                message(FATAL_ERROR "dil_app(): DYNAMIC takes component names (Card, StatTile), not '${_a}'")
            endif()
            list(APPEND _names "${_a}")
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_DYNAMIC            "${_on}"    PARENT_SCOPE)
    set(DIL_DYNAMIC_COMPONENTS "${_names}" PARENT_SCOPE)
    set(${rest}                "${_rest}"  PARENT_SCOPE)
endfunction()

# dilc's arguments for every .dil of the app: --module dynamic and a --dyn per
# component (each .dil.cpp acts only on the names it declares). Empty without
# DYNAMIC.
function(dil_dynamic_dilc_args out)
    set(_x "")
    if(DIL_DYNAMIC)
        set(_x --module dynamic)
        foreach(_n IN LISTS DIL_DYNAMIC_COMPONENTS)
            list(APPEND _x --dyn "${_n}")
        endforeach()
    endif()
    set(${out} "${_x}" PARENT_SCOPE)
endfunction()

# The generated files: the primitives' table (compiled into the app, whose
# static initialiser registers it -- no linker drops an app's own object) and
# the schema. Appends the table to <generated_var>; nothing without DYNAMIC.
function(dil_dynamic_generate gen dilc dilc_target generated_var)
    if(NOT DIL_DYNAMIC)
        return()
    endif()
    set(_dyn_args "")
    foreach(_n IN LISTS DIL_DYNAMIC_COMPONENTS)
        list(APPEND _dyn_args --dyn "${_n}")
    endforeach()
    add_custom_command(
        OUTPUT  "${gen}/dil_dyn_primitives.cpp"
        COMMAND "${dilc}" --dyn-primitives "${gen}/dil_dyn_primitives.cpp"
        DEPENDS "${dilc}" ${dilc_target}
        COMMENT "dilc --dyn-primitives"
        VERBATIM)
    add_custom_command(
        OUTPUT  "${gen}/dil-layout.schema.json"
        COMMAND "${dilc}" --schema "${gen}/dil-layout.schema.json" ${_dyn_args}
        DEPENDS "${dilc}" ${dilc_target}
        COMMENT "dilc --schema"
        VERBATIM)
    set(_g ${${generated_var}})
    list(APPEND _g "${gen}/dil_dyn_primitives.cpp" "${gen}/dil-layout.schema.json")
    set(${generated_var} "${_g}" PARENT_SCOPE)
endfunction()
