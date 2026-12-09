# Owner: EDJROSSE Steve - F1 resource model and engine.sqlite persistence.
# The schema file is the single source of truth and is embedded at configure time.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/schema/001_initial.sql" NIMBUS_F1_SCHEMA_SQL)
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/schema/engine_schema.cpp.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/engine_schema.cpp"
    @ONLY
)

file(GLOB_RECURSE NIMBUS_F1_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

add_library(nimbus-f1 STATIC
    ${NIMBUS_F1_SOURCES}
    "${CMAKE_CURRENT_BINARY_DIR}/generated/engine_schema.cpp"
)

target_include_directories(nimbus-f1 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(nimbus-f1 PUBLIC nimbus-contracts nimbus-f2 Qt6::Core Qt6::Sql)
target_compile_features(nimbus-f1 PUBLIC cxx_std_17)

if(NIMBUS_BUILD_TESTS)
    file(GLOB NIMBUS_F1_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.cpp")
    foreach(test_source ${NIMBUS_F1_TESTS})
        get_filename_component(test_name ${test_source} NAME_WE)
        string(REGEX REPLACE "^test_" "" area ${test_name})
        add_executable(${test_name} ${test_source})
        target_link_libraries(${test_name} PRIVATE nimbus-f1 Qt6::Test)
        add_test(NAME f1.${area} COMMAND ${test_name})
    endforeach()
endif()
