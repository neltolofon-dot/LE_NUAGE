# Owner: TOLOFON Nelkaël. Local scenario generator; talks to the API only.
add_library(nimbus-chacal STATIC src/Scenarios.cpp)
target_include_directories(nimbus-chacal PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(nimbus-chacal PUBLIC nimbus-contracts nimbus-api Qt6::Core Qt6::Network)
target_compile_features(nimbus-chacal PUBLIC cxx_std_17)

add_executable(chacal src/main.cpp)
target_link_libraries(chacal PRIVATE nimbus-chacal)

if(NIMBUS_BUILD_TESTS)
    add_executable(test-chacal tests/test_scenarios.cpp)
    target_link_libraries(test-chacal PRIVATE nimbus-chacal Qt6::Test)
    add_test(NAME chacal.scenarios COMMAND test-chacal)
endif()
