# Install script for the macOS app bundle: copies the libraries the bundle
# and its plugins link into it (BundleUtilities), and points the executable
# at them. src/qt sets, before including it:
#   BUNDLE              the .app
#   BUNDLE_PLUGINS      the installed plugins and libraries loaded at runtime
#   BUNDLE_DIRS         where to look for the libraries
#   BUNDLE_EXECUTABLE   the executable
#   INSTALL_NAME_TOOL   install_name_tool, Apple's or LLVM's
# and, for an app with QML, the QML modules it imports go in Resources/qml:
#   QML_IMPORT_SCANNER  qmlimportscanner, which finds them
#   QML_SOURCES         the app's QML folder
#   QML_IMPORTS         Qt's QML folder

# Install scripts only know the host's platform: BundleUtilities is told the
# bundle is a macOS one, for Linux hosts that cross-compiled it.
set(APPLE 1)
include(BundleUtilities)

# As macdeployqt does: each module's folder, a module before the ones inside
# it, which come along with it. Links are copied as the files they lead to,
# as Homebrew's QML folder links to each module's own. The modules' plugins
# are fixed up as the bundle's own.
if(QML_IMPORT_SCANNER)
    execute_process(COMMAND "${QML_IMPORT_SCANNER}" -rootPath "${QML_SOURCES}" -importPath "${QML_IMPORTS}"
        OUTPUT_VARIABLE imports RESULT_VARIABLE scanned)
    if(NOT scanned EQUAL 0)
        message(FATAL_ERROR "qmlimportscanner failed: ${scanned}")
    endif()
    set(folders)
    string(JSON count LENGTH "${imports}")
    while(count GREATER 0)
        math(EXPR count "${count} - 1")
        string(JSON type ERROR_VARIABLE none GET "${imports}" ${count} type)
        string(JSON path ERROR_VARIABLE none GET "${imports}" ${count} path)
        string(FIND "${path}" "${QML_IMPORTS}/" at)
        if(type STREQUAL "module" AND at EQUAL 0)
            file(RELATIVE_PATH folder "${QML_IMPORTS}" "${path}")
            list(APPEND folders "${folder}")
        endif()
    endwhile()
    list(SORT folders)
    foreach(folder IN LISTS folders)
        if(NOT EXISTS "${BUNDLE}/Contents/Resources/qml/${folder}")
            file(GLOB_RECURSE files LIST_DIRECTORIES false FOLLOW_SYMLINKS RELATIVE "${QML_IMPORTS}/${folder}"
                "${QML_IMPORTS}/${folder}/*")
            foreach(file IN LISTS files)
                get_filename_component(source "${QML_IMPORTS}/${folder}/${file}" REALPATH)
                configure_file("${source}" "${BUNDLE}/Contents/Resources/qml/${folder}/${file}" COPYONLY)
            endforeach()
        endif()
    endforeach()
    file(GLOB_RECURSE plugins "${BUNDLE}/Contents/Resources/qml/*.dylib")
    list(APPEND BUNDLE_PLUGINS ${plugins})
endif()

fixup_bundle("${BUNDLE}" "${BUNDLE_PLUGINS}" "${BUNDLE_DIRS}")
execute_process(COMMAND "${INSTALL_NAME_TOOL}" -add_rpath "@executable_path/../Frameworks/" "${BUNDLE_EXECUTABLE}")
