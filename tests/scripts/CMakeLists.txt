if(BUILD_TESTING AND UNIX)
    add_test(NAME Scripts.BuildDepCache
        COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/build_dep_cache_test.sh
                ${PROJECT_SOURCE_DIR}/scripts/build-dep-cache.sh
    )
    add_test(NAME Scripts.BuildDep
        COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/build_dep_test.sh ${PROJECT_SOURCE_DIR}/scripts
    )

    # The CI build scripts and actions
    add_test(NAME Scripts.ClangWrappers
        COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/clang_wrappers_test.sh ${PROJECT_SOURCE_DIR}/.ci/clang-wrappers.sh
                ${PROJECT_SOURCE_DIR}/.github/actions/ccache/action.yml
    )
    add_test(NAME Scripts.QtHostTools
        COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/qt_host_tools_test.sh ${PROJECT_SOURCE_DIR}/.ci/qt-host-tools.sh
    )
    add_test(NAME Scripts.QtTranslationsDir
        COMMAND ${CMAKE_COMMAND} -DMODULE=${PROJECT_SOURCE_DIR}/cmake/QtTranslationsDir.cmake
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/qt-translations-dir
                -P ${CMAKE_CURRENT_SOURCE_DIR}/qt_translations_dir_test.cmake
    )
    add_test(NAME Scripts.QtMocFrameworks
        COMMAND ${CMAKE_COMMAND} -DMODULE=${PROJECT_SOURCE_DIR}/cmake/QtMocFrameworks.cmake
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/qt-moc-frameworks
                -P ${CMAKE_CURRENT_SOURCE_DIR}/qt_moc_frameworks_test.cmake
    )
    if(NOT APPLE)
        add_test(NAME Scripts.MacBundle
            COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/mac_bundle_test.sh ${CMAKE_COMMAND}
                    ${PROJECT_SOURCE_DIR}/cmake/MacBundle.cmake
        )
    endif()
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME Scripts.TrimIcuData
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/trim_icu_data_test.py
                    ${PROJECT_SOURCE_DIR}/.ci/trim_icu_data.py
        )
        add_test(NAME Scripts.MacPortsDependencies
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/macports_dependencies_test.py
                    ${PROJECT_SOURCE_DIR}/.github/actions/setup-macports/action.yml
        )
        add_test(NAME Scripts.MacPortsQt
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/macports_qt_test.py
                    ${PROJECT_SOURCE_DIR}/.github/actions/setup-macports/action.yml
        )
        add_test(NAME Scripts.MacPortsImagePack
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/macports_image_pack_test.py
                    ${PROJECT_SOURCE_DIR}/.github/actions/env-image-save/action.yml
        )
        set_tests_properties(Scripts.MacPortsDependencies Scripts.MacPortsQt Scripts.MacPortsImagePack
            PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()
