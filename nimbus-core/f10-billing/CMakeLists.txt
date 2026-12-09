# Owner: EDJROSSE Steve - F10 metering, quotas and billing.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/schema/001_initial.sql" NIMBUS_F10_SCHEMA_SQL)
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/schema/billing_schema.cpp.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/billing_schema.cpp"
    @ONLY
)

file(GLOB_RECURSE NIMBUS_F10_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

add_library(nimbus-f10 STATIC
    ${NIMBUS_F10_SOURCES}
    "${CMAKE_CURRENT_BINARY_DIR}/generated/billing_schema.cpp"
)

target_include_directories(nimbus-f10 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(nimbus-f10 PUBLIC nimbus-contracts nimbus-f1 Qt6::Core Qt6::Gui Qt6::Sql)
target_compile_features(nimbus-f10 PUBLIC cxx_std_17)

if(NIMBUS_BUILD_TESTS)
    file(GLOB NIMBUS_F10_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.cpp")
    foreach(test_source ${NIMBUS_F10_TESTS})
        get_filename_component(test_name ${test_source} NAME_WE)
        string(REGEX REPLACE "^test_" "" area ${test_name})
        add_executable(${test_name} ${test_source})
        target_link_libraries(${test_name} PRIVATE nimbus-f10 nimbus-f3 Qt6::Test)
        add_test(NAME f10.${area} COMMAND ${test_name})
    endforeach()
endif()
