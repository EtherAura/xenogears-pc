# Keep the MinGW linker's own script (including its startup and import tables).
# Only the final link collects the module inputs in .data and .bss. Their names
# stay in the map for the payload audit, and their bounds in the symbol table
# for the game and its state schema. Padding belongs to neither neighbour.
function(xg_windows_modules output)
    execute_process(COMMAND "${XG_LD}" --verbose OUTPUT_VARIABLE verbose COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCH "==+\n(.+)\n==+" match "${verbose}")
    set(script "${CMAKE_MATCH_1}")
    set(prefixes xg)
    if(XG_ENGINE STREQUAL "both")
        set(prefixes xgo xge)
        if(XG_BOTH_RELEASES)
            list(APPEND prefixes xgjo xgje)
        endif()
    endif()
    foreach(kind data bss)
        set(inputs "")
        foreach(prefix IN LISTS prefixes)
            set(modules ${XG_MODULES})
            if(prefix MATCHES "^xgj")
                set(modules ${XG_MODULES_JP})
            endif()
            foreach(module IN LISTS modules)
                set(name "${prefix}${kind}_${module}")
                string(APPEND inputs
                    ". = ALIGN(__section_alignment__);\n"
                    "    __start_${name} = .; KEEP(*(${name})) __stop_${name} = .;\n    ")
            endforeach()
        endforeach()
        if(NOT script MATCHES "__${kind}_end__[ \t]*=")
            message(FATAL_ERROR "Cannot find the end of .${kind} in ${XG_LD}'s default script")
        endif()
        string(REGEX REPLACE "(__${kind}_end__[ \t]*=)" "${inputs}\\1" script "${script}")
    endforeach()
    file(CONFIGURE OUTPUT "${output}" CONTENT "${script}" @ONLY)
endfunction()

# ld, the install's strip and the package check's second strip must agree.
# A day release starts at midnight UTC. Older tags have only a month.
function(xg_windows_timestamp)
    set(epoch "$ENV{SOURCE_DATE_EPOCH}")
    if(NOT epoch AND XG_PACKAGE_VERSION MATCHES "^[0-9]+[.][0-9]+[.][0-9]+([.][0-9]+)?$")
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        execute_process(COMMAND "${Python3_EXECUTABLE}" -c
            "import datetime, sys
v = list(map(int, sys.argv[1].split('.')))
day = datetime.date(v[0], v[1], v[2] if len(v) == 4 else 1)
print((day - datetime.date(1970, 1, 1)).days * 86400)"
            "${XG_PACKAGE_VERSION}" OUTPUT_VARIABLE epoch OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    endif()
    if(NOT epoch)
        set(epoch 0)
    endif()
    if(NOT epoch MATCHES "^[0-9]+$" OR epoch GREATER 4294967295)
        message(FATAL_ERROR "Invalid PE timestamp: ${epoch}")
    endif()
    set(XG_PE_TIMESTAMP "${epoch}" CACHE INTERNAL "SOURCE_DATE_EPOCH for the Windows link and strip")
    install(CODE "set(ENV{SOURCE_DATE_EPOCH} ${epoch})")
endfunction()

function(xg_windows_link)
    set(script "${CMAKE_CURRENT_BINARY_DIR}/windows-modules.ld")
    xg_windows_modules("${script}")
    set_property(TARGET xenogears APPEND PROPERTY LINK_DEPENDS "${script}")
    target_link_options(xenogears PRIVATE "-Wl,-T,${script}")
    get_property(launcher TARGET xenogears PROPERTY CXX_LINKER_LAUNCHER)
    set_property(TARGET xenogears PROPERTY CXX_LINKER_LAUNCHER
        "${CMAKE_COMMAND}" -E env "SOURCE_DATE_EPOCH=${XG_PE_TIMESTAMP}" ${launcher})
endfunction()
