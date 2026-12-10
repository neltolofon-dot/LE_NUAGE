# Owner: TOLOFON Nelkaël (F7). The server consumes ICloudEngine / IAM / audit;
# it never opens the engine database directly.
add_library(nimbus-api STATIC
    src/api_version.cpp
    src/Protocol.cpp
    src/Server.cpp
    src/RealCloudEngine.cpp
)

target_include_directories(nimbus-api PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_link_libraries(nimbus-api PUBLIC nimbus-contracts nimbus-core nimbus-hotes Qt6::Core Qt6::Network Qt6::Sql OpenSSL::Crypto)
target_compile_features(nimbus-api PUBLIC cxx_std_17)

add_executable(nimbus-api-server src/main.cpp)
target_link_libraries(nimbus-api-server PRIVATE nimbus-api nimbus-contracts)

if(NIMBUS_BUILD_TESTS)
    add_executable(test-api tests/test_api_smoke.cpp)
    target_link_libraries(test-api PRIVATE nimbus-api Qt6::Test)
    add_test(NAME api.unit COMMAND test-api)
    foreach(suite protocol tcp)
        add_executable(test-api-${suite} tests/test_${suite}.cpp)
        target_link_libraries(test-api-${suite} PRIVATE nimbus-api Qt6::Test)
        add_test(NAME api.${suite} COMMAND test-api-${suite})
        set_tests_properties(api.${suite} PROPERTIES TIMEOUT 60)
    endforeach()
    foreach(suite real_engine real_tcp console_api controller_restart demo_boundaries)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_${suite}.cpp")
            add_executable(test-api-${suite} tests/test_${suite}.cpp)
            target_link_libraries(test-api-${suite} PRIVATE nimbus-api Qt6::Test)
            add_test(NAME api.${suite} COMMAND test-api-${suite})
            set_tests_properties(api.${suite} PROPERTIES TIMEOUT 120)
        endif()
    endforeach()
endif()
