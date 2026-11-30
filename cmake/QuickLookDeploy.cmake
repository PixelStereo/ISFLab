# Run at install time, after Qt's deploy script (macdeployqt), with BUNDLE set to the installed application.
# macdeployqt bundles Qt for the application's executable: the frameworks and libraries it copies to
# Contents/Frameworks find each other through @executable_path/../Frameworks. The Quick Look extensions in
# Contents/PlugIns load the same frameworks, but their executable is elsewhere. Every reference to a bundled library
# then goes through @rpath, which both executables resolve to Contents/Frameworks: the application's executable through
# @executable_path/../Frameworks, the extensions' through @executable_path/../../../../Frameworks. References the build
# left absolute (Homebrew's Qt) and the build machine's rpaths are removed from the extensions.
function(isflab_macho_files directory result)
    file(GLOB_RECURSE candidates LIST_DIRECTORIES false "${directory}/*")
    set(binaries)
    foreach(candidate IN LISTS candidates)
        if(IS_SYMLINK "${candidate}" OR candidate MATCHES "/(Headers|Resources|_CodeSignature)/|\\.(plist|prl|h)$")
            continue()
        endif()
        execute_process(COMMAND file -b "${candidate}" OUTPUT_VARIABLE kind)
        if(kind MATCHES "^Mach-O")
            list(APPEND binaries "${candidate}")
        endif()
    endforeach()
    set(${result} "${binaries}" PARENT_SCOPE)
endfunction()

function(isflab_bundled_references binary keep_absolute)
    execute_process(COMMAND otool -L "${binary}" OUTPUT_VARIABLE libraries COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCHALL "\t[^\n]+ \\(compatibility" lines "${libraries}")
    foreach(line IN LISTS lines)
        string(REGEX REPLACE "^\t(.*) \\(compatibility$" "\\1" reference "${line}")
        set(bundled "")
        if(reference MATCHES "^@executable_path/\\.\\./Frameworks/(.*)$")
            set(bundled "@rpath/${CMAKE_MATCH_1}")
        elseif(NOT keep_absolute AND reference MATCHES "/(Qt[A-Za-z0-9]+\\.framework/.*)$")
            set(bundled "@rpath/${CMAKE_MATCH_1}")
        endif()
        if(bundled)
            execute_process(COMMAND install_name_tool -change "${reference}" "${bundled}" "${binary}"
                COMMAND_ERROR_IS_FATAL ANY)
        endif()
    endforeach()
endfunction()

function(isflab_rpaths binary result)
    execute_process(COMMAND otool -l "${binary}" OUTPUT_VARIABLE commands COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCHALL "path [^\n]* \\(offset" lines "${commands}")
    set(rpaths)
    foreach(line IN LISTS lines)
        string(REGEX REPLACE "^path (.*) \\(offset$" "\\1" rpath "${line}")
        list(APPEND rpaths "${rpath}")
    endforeach()
    set(${result} "${rpaths}" PARENT_SCOPE)
endfunction()

isflab_macho_files("${BUNDLE}/Contents/Frameworks" frameworks)
foreach(binary IN LISTS frameworks)
    isflab_bundled_references("${binary}" TRUE)
endforeach()

file(GLOB executables "${BUNDLE}/Contents/MacOS/*")
foreach(executable IN LISTS executables)
    isflab_rpaths("${executable}" rpaths)
    if(NOT "@executable_path/../Frameworks" IN_LIST rpaths)
        execute_process(COMMAND install_name_tool -add_rpath "@executable_path/../Frameworks" "${executable}"
            COMMAND_ERROR_IS_FATAL ANY)
    endif()
endforeach()

file(GLOB extensions "${BUNDLE}/Contents/PlugIns/*.appex")
foreach(extension IN LISTS extensions)
    isflab_macho_files("${extension}/Contents" binaries)
    foreach(binary IN LISTS binaries)
        isflab_bundled_references("${binary}" FALSE)
        isflab_rpaths("${binary}" rpaths)
        foreach(rpath IN LISTS rpaths)
            if(NOT rpath MATCHES "^@")
                execute_process(COMMAND install_name_tool -delete_rpath "${rpath}" "${binary}"
                    COMMAND_ERROR_IS_FATAL ANY)
            endif()
        endforeach()
    endforeach()
endforeach()
