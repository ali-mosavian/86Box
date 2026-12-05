if(BUILD_TESTING AND UNIX)
    add_test(NAME Scripts.BuildDepCache
        COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/build_dep_cache_test.sh
                ${PROJECT_SOURCE_DIR}/scripts/build-dep-cache.sh
    )
    add_test(NAME Scripts.BuildDep
        COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/build_dep_test.sh ${PROJECT_SOURCE_DIR}/scripts
    )
endif()
