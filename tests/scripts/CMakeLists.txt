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
    )
endif()
