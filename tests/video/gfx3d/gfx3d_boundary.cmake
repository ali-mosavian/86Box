#
# 86Box    A hypervisor and IBM PC system emulator that specializes in
#          running old operating systems and software designed for IBM
#          PC systems and compatibles from 1981 through fairly recent
#          system designs based on the PCI bus.
#
#          This file is part of the 86Box distribution.
#
#          Counts what crosses the line between the chips and gfx3d,
#          against a table of what is allowed (doc/gfx3d/rules.md):
#          chip code produces data, gfx3d does everything per pixel.
#
#          cmake -DROOT=<source tree> -DTABLE=<table> -DMODE=gfx3d|chip
#                [-DCHIP_DIRS=<dirs>] -P gfx3d_boundary.cmake
#
#          MODE gfx3d counts, in gfx3d's sources and headers:
#            chips      lines that name a chip;
#            registers  a chip register's name in a public header: an
#                       upper-case name with an underscore that is not
#                       gfx3d's own, nor a C limit;
#            untested   an enum value or field of gfx3d.h no gfx3d test
#                       names.
#          MODE chip counts, in the chip code under CHIP_DIRS:
#            host       a host graphics API or a gfx3d internal header;
#            stores     a store into video memory, its index holding
#                       at most two levels of parentheses.
#
#          A table row is "kind path count", or "untested name". Each
#          count must equal what is found, so a rise fails and a fall
#          asks for the table to fall with it; a file with something
#          found and no row fails until its row is added.
#
# Authors: Ali Mosavian
#
#          Copyright 2026 Ali Mosavian.
#
cmake_minimum_required(VERSION 3.16)

set(chip_names "voodoo[0-9]?|3dfx|banshee|glide|tmus?|rage|mach64|ati|nv[0-9]+|nvidia|riva|geforce[0-9]?|tnt2?|s3|virge")

string(ASCII 3 semicolon)

# The file's text with every line padded by a space each side, so a name is always between two characters that cannot
# be part of it, and with the characters a CMake list splits or nests on made harmless: ; as semicolon, [ and ] as ( and
# ).
function(boundary_read path out)
    file(READ "${path}" text)
    string(REPLACE ";" "${semicolon}" text "${text}")
    string(REPLACE "[" "(" text "${text}")
    string(REPLACE "]" ")" text "${text}")
    string(REPLACE "\n" " \n " text " ${text} ")
    set(${out} "${text}" PARENT_SCOPE)
endfunction()

# The text without its comments.
function(boundary_uncomment text out)
    string(ASCII 1 open)
    string(ASCII 2 close)
    string(REPLACE "/*" "${open}" text "${text}")
    string(REPLACE "*/" "${close}" text "${text}")
    string(REGEX REPLACE "${open}[^${close}]*${close}" "" text "${text}")
    string(REGEX REPLACE "//[^\n]*" "" text "${text}")
    set(${out} "${text}" PARENT_SCOPE)
endfunction()

# The number of lines of text that match regex.
function(boundary_lines text regex out)
    string(REGEX MATCHALL "[^\n]+" lines "${text}")
    list(FILTER lines INCLUDE REGEX "${regex}")
    list(LENGTH lines n)
    set(${out} ${n} PARENT_SCOPE)
endfunction()

function(boundary_chips path out)
    boundary_read("${path}" text)
    string(TOLOWER "${text}" text)
    boundary_lines("${text}" "[^a-z0-9_](${chip_names})[^a-z0-9_]" n)
    set(${out} ${n} PARENT_SCOPE)
endfunction()

# Not counted: a name of gfx3d's own (GFX3D_*, or the end of one, as a comment shortens it), a C limit, an include
# guard.
function(boundary_registers path out)
    boundary_read("${path}" text)
    string(REGEX MATCHALL "GFX3D_[A-Z0-9_]+" own "${text}")
    list(REMOVE_DUPLICATES own)
    string(REGEX MATCHALL "[^A-Za-z0-9_][A-Z][A-Z0-9]*_[A-Z0-9_]*[A-Z0-9]" names "${text}")
    set(n 0)
    foreach(name IN LISTS names)
        string(SUBSTRING "${name}" 1 -1 name)
        if(name MATCHES "^GFX3D_|^(U?INT(8|16|32|64)?|SIZE|FLT|DBL)_(MAX|MIN)$|_H$")
            continue()
        endif()
        set(shortened ${own})
        list(FILTER shortened INCLUDE REGEX "_${name}$")
        if(NOT shortened)
            math(EXPR n "${n} + 1")
        endif()
    endforeach()
    set(${out} ${n} PARENT_SCOPE)
endfunction()

function(boundary_host path out)
    boundary_read("${path}" text)
    boundary_uncomment("${text}" text)
    boundary_lines("${text}"
        "([^A-Za-z0-9_](SDL_|VK_|GL_|MTL)[A-Za-z]|[^A-Za-z0-9_](gl|vk)[A-Z][a-z]|#[ \t]*include[ \t]*[<\"][^>\"]*(SDL|vulkan|GL/|OpenGL|Metal|gfx3d_internal|gfx3d_device|video/gfx3d/))"
        n)
    set(${out} ${n} PARENT_SCOPE)
endfunction()

function(boundary_stores path out)
    boundary_read("${path}" text)
    boundary_uncomment("${text}" text)
    boundary_lines("${text}"
        "([^A-Za-z0-9_](vram|fb_mem)\\(([^()]|\\(([^()]|\\([^()]*\\))*\\))*\\)[ \t]*([-+*/|&^]|<<|>>)?=[^=]|mem(cpy|set|move)[ \t]*\\([^,]*[^A-Za-z0-9_](vram|fb_mem)[^A-Za-z0-9_])"
        n)
    set(${out} ${n} PARENT_SCOPE)
endfunction()

# The enum values and fields gfx3d.h declares.
function(boundary_declared path out)
    boundary_read("${path}" text)
    boundary_uncomment("${text}" text)
    string(REGEX REPLACE "#[ \t]*ifdef[ \t]+__cplusplus[^#]*#[ \t]*endif" "" text "${text}") # extern "C" { and its }
    set(names "")
    string(REGEX MATCHALL "typedef enum[^{]*{[^}]*}" enums "${text}")
    foreach(body IN LISTS enums)
        string(REGEX MATCHALL "[{,][ \t\n]*GFX3D_[A-Z0-9_]+" values "${body}")
        foreach(value IN LISTS values)
            string(REGEX REPLACE "^[{,][ \t\n]*" "" value "${value}")
            list(APPEND names "${value}")
        endforeach()
    endforeach()

    # a field is a declaration inside a struct or union block, at any depth: its last name before ; [ or :, and a
    # declaration that spans lines is read whole
    string(REPLACE "\n" ";" lines "${text}")
    set(depth 0)
    set(head "")
    set(kind "")
    set(decl "")
    foreach(line IN LISTS lines)
        string(REGEX MATCHALL "{" opens "${line}")
        string(REGEX MATCHALL "}" closes "${line}")
        list(LENGTH opens o)
        list(LENGTH closes c)
        math(EXPR after "${depth} + ${o} - ${c}")
        if(depth EQUAL 0)
            string(APPEND head " ${line}")
            if(o GREATER 0)
                if(head MATCHES "(struct|union)[^(]*{")
                    set(kind field)
                else()
                    set(kind other)
                endif()
            endif()
            if(line MATCHES "${semicolon}")
                set(head "")
            endif()
        elseif((kind STREQUAL "field") AND (after GREATER 0) AND NOT (line MATCHES "{|^[ \t]*#"))
            string(APPEND decl " ${line}")
            if(decl MATCHES "${semicolon}")
                string(REGEX REPLACE ".*}" "" decl "${decl}")
                string(REGEX REPLACE "${semicolon}.*" "" decl "${decl}")
                string(REGEX REPLACE "\\([^)]*\\)|:[ \t]*[0-9]+" "" decl "${decl}")
                string(REPLACE "," ";" parts "${decl}")
                foreach(part IN LISTS parts)
                    if(part MATCHES "([A-Za-z_][A-Za-z0-9_]*)[ \t]*$")
                        list(APPEND names "${CMAKE_MATCH_1}")
                    endif()
                endforeach()
                set(decl "")
            endif()
        endif()
        set(depth ${after})
        if(depth EQUAL 0)
            set(kind "")
            set(decl "")
            if(c GREATER 0)
                set(head "")
            endif()
        endif()
    endforeach()
    list(REMOVE_DUPLICATES names)
    set(${out} "${names}" PARENT_SCOPE)
endfunction()

# The enum values and fields of gfx3d.h no gfx3d test names: a value as itself, a field after . or ->.
function(boundary_untested out)
    boundary_declared("${ROOT}/src/include/86box/gfx3d.h" declared)
    file(GLOB tests "${ROOT}/tests/video/gfx3d/*.c")
    set(named "")
    foreach(test IN LISTS tests)
        boundary_read("${test}" text)
        string(REGEX MATCHALL "GFX3D_[A-Z0-9_]+|(\\.|->)[ \t]*[A-Za-z_][A-Za-z0-9_]*" found "${text}")
        list(APPEND named ${found})
    endforeach()
    list(TRANSFORM named REPLACE "^(\\.|->)[ \t]*" "")
    list(REMOVE_DUPLICATES named)
    set(missing "")
    foreach(name IN LISTS declared)
        list(FIND named "${name}" at)
        if(at EQUAL -1)
            list(APPEND missing "${name}")
        endif()
    endforeach()
    set(${out} "${missing}" PARENT_SCOPE)
endfunction()

if(NOT ROOT OR NOT TABLE OR NOT MODE)
    message(FATAL_ERROR "usage: cmake -DROOT=<source tree> -DTABLE=<table> -DMODE=gfx3d|chip [-DCHIP_DIRS=<dirs>] -P ${CMAKE_CURRENT_LIST_FILE}")
endif()

# kind;path pairs and their counts as found
set(found "")
if(MODE STREQUAL "gfx3d")
    file(GLOB_RECURSE files LIST_DIRECTORIES false "${ROOT}/src/video/gfx3d/*" "${ROOT}/src/include/86box/gfx3d*.h")
    list(FILTER files EXCLUDE REGEX "/gfx3d_shaders\\.h$") # generated
    foreach(path IN LISTS files)
        file(RELATIVE_PATH rel "${ROOT}" "${path}")
        boundary_chips("${path}" n)
        if(n GREATER 0)
            list(APPEND found "chips ${rel}=${n}")
        endif()
        if(rel MATCHES "^src/include/")
            boundary_registers("${path}" n)
            if(n GREATER 0)
                list(APPEND found "registers ${rel}=${n}")
            endif()
        endif()
    endforeach()
    boundary_untested(missing)
    foreach(name IN LISTS missing)
        list(APPEND found "untested ${name}=")
    endforeach()
elseif(MODE STREQUAL "chip")
    foreach(dir IN LISTS CHIP_DIRS)
        file(GLOB_RECURSE files LIST_DIRECTORIES false "${ROOT}/${dir}/*.c" "${ROOT}/${dir}/*.cpp" "${ROOT}/${dir}/*.h")
        foreach(path IN LISTS files)
            file(RELATIVE_PATH rel "${ROOT}" "${path}")
            foreach(kind host stores)
                cmake_language(CALL boundary_${kind} "${path}" n)
                if(n GREATER 0)
                    list(APPEND found "${kind} ${rel}=${n}")
                endif()
            endforeach()
        endforeach()
    endforeach()
else()
    message(FATAL_ERROR "MODE is gfx3d or chip, not ${MODE}")
endif()

# each row's key, and allowed_<md5 of the key> its count
file(STRINGS "${TABLE}" rows REGEX "^[a-z]")
set(keys "")
foreach(row IN LISTS rows)
    string(REGEX REPLACE "[ \t]+" " " row "${row}")
    string(STRIP "${row}" row)
    if(row MATCHES "^(untested [A-Za-z0-9_]+)$")
        set(value "")
    elseif(row MATCHES "^([a-z]+ [^ ]+) ([0-9]+)$")
        set(value "${CMAKE_MATCH_2}")
    else()
        message(FATAL_ERROR "${TABLE}: not a row: ${row}")
    endif()
    set(key "${CMAKE_MATCH_1}")
    string(MD5 id "${key}")
    set(allowed_${id} "${value}")
    list(APPEND keys "${key}")
endforeach()

set(failures "")
foreach(entry IN LISTS found)
    string(REGEX MATCH "^[^=]*" key "${entry}")
    string(REGEX REPLACE "^[^=]*=" "" n "${entry}")
    string(MD5 id "${key}")
    set(found_${id} 1)
    if(NOT DEFINED allowed_${id})
        if(key MATCHES "^untested ")
            list(APPEND failures "${key}: no gfx3d test names it, so model it in one")
        else()
            list(APPEND failures "${key}: ${n} found, and the table has no row")
        endif()
    elseif(n GREATER "${allowed_${id}}")
        list(APPEND failures "${key}: ${n} found, the table allows ${allowed_${id}}")
    elseif(n LESS "${allowed_${id}}")
        list(APPEND failures "${key}: ${n} found, fewer than the table's ${allowed_${id}}, so lower the table")
    endif()
endforeach()
foreach(key IN LISTS keys)
    string(MD5 id "${key}")
    if(DEFINED found_${id})
        continue()
    elseif(key MATCHES "^untested ")
        list(APPEND failures "${key}: a gfx3d test names it now, so remove its row")
    else()
        list(APPEND failures "${key}: none found, so remove its row")
    endif()
endforeach()

if(failures)
    list(JOIN failures "\n  " text)
    message(FATAL_ERROR "${TABLE}:\n  ${text}")
endif()
