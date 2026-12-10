# Finds the directory of Qt's own translations (qtbase_*.qm), which builds
# with EMBED_QTBASE_TRANSLATIONS embed.
#
# qt_translations_dir(<qmake> <var>): sets <var> to the directory qmake
# names, unless <var> already names one. Cross builds name it, as the
# target's qmake doesn't run on the host.
include_guard(GLOBAL)

function(qt_translations_dir qmake var)
    if(${var})
        return()
    endif()
    execute_process(COMMAND ${qmake} -query QT_INSTALL_TRANSLATIONS OUTPUT_VARIABLE dir OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(QT_STATIC AND MINGW AND USE_QT6)
        # Workaround for incorrect translations path of MSYS2's static Qt 6
        string(REGEX REPLACE "-static/translations$" "-static/share/qt${QT_MAJOR}/translations" dir "${dir}")
    endif()
    set(${var} "${dir}" PARENT_SCOPE)
endfunction()
