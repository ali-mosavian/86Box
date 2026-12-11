# Lets moc find the headers of a Qt built as frameworks, as macOS Qts are.
# CMake gives moc a framework path only for include folders ending in
# .framework/Headers, which Qt's targets don't name. MacPorts' Qt include
# folders forward to the frameworks' headers, so without one moc misses
# declarations such as QQmlParserStatus's interface.
#
# qt_moc_frameworks(<dir> <var>): adds -F <dir> to the moc options in <var>,
# if <dir> holds Qt frameworks.
include_guard(GLOBAL)

function(qt_moc_frameworks dir var)
    if(EXISTS "${dir}/QtCore.framework")
        set(${var} ${${var}} -F "${dir}" PARENT_SCOPE)
    endif()
endfunction()
