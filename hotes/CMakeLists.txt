# Owner: EDJROSSE Steve - simulated hosts, chaos scenes 1 to 4.
file(GLOB_RECURSE NIMBUS_HOTES_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
list(FILTER NIMBUS_HOTES_SOURCES EXCLUDE REGEX "/main\\.cpp$")

add_library(nimbus-hotes STATIC ${NIMBUS_HOTES_SOURCES})
target_include_directories(nimbus-hotes PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(nimbus-hotes PUBLIC nimbus-core Qt6::Core Qt6::Sql)
target_compile_features(nimbus-hotes PUBLIC cxx_std_17)

add_executable(hotes src/main.cpp)
target_link_libraries(hotes PRIVATE nimbus-hotes Qt6::Core)

if(NIMBUS_BUILD_TESTS)
    add_executable(test-scenes tests/test_scenes.cpp)
    target_link_libraries(test-scenes PRIVATE nimbus-hotes Qt6::Test)
    add_test(NAME hotes.scenes COMMAND test-scenes)
endif()
