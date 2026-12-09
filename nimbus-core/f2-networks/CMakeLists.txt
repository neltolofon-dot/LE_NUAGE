# Owner: EDJROSSE Steve - F2 private networks (CIDR, IPAM, security groups, pairing).
file(GLOB_RECURSE NIMBUS_F2_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

add_library(nimbus-f2 STATIC ${NIMBUS_F2_SOURCES})

target_include_directories(nimbus-f2 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(nimbus-f2 PUBLIC nimbus-contracts Qt6::Core)
target_compile_features(nimbus-f2 PUBLIC cxx_std_17)

if(NIMBUS_BUILD_TESTS)
    file(GLOB NIMBUS_F2_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.cpp")
    foreach(test_source ${NIMBUS_F2_TESTS})
        get_filename_component(test_name ${test_source} NAME_WE)
        string(REGEX REPLACE "^test_" "" area ${test_name})
        add_executable(${test_name} ${test_source})
        target_link_libraries(${test_name} PRIVATE nimbus-f2 Qt6::Test)
        add_test(NAME f2.${area} COMMAND ${test_name})
    endforeach()
endif()
