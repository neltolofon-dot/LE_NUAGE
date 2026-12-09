# Owner: EDJROSSE Steve - F4 reconciliation controllers (replicas, autoscaling, rollouts).
file(GLOB_RECURSE NIMBUS_F4_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

add_library(nimbus-f4 STATIC ${NIMBUS_F4_SOURCES})

target_include_directories(nimbus-f4 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(nimbus-f4 PUBLIC nimbus-contracts Qt6::Core)
target_compile_features(nimbus-f4 PUBLIC cxx_std_17)

if(NIMBUS_BUILD_TESTS)
    file(GLOB NIMBUS_F4_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.cpp")
    foreach(test_source ${NIMBUS_F4_TESTS})
        get_filename_component(test_name ${test_source} NAME_WE)
        string(REGEX REPLACE "^test_" "" area ${test_name})
        add_executable(${test_name} ${test_source})
        target_link_libraries(${test_name} PRIVATE nimbus-f4 Qt6::Test)
        add_test(NAME f4.${area} COMMAND ${test_name})
    endforeach()
endif()
