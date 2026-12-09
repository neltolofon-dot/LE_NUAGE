# Owner: TOLOFON Nelkaël (architecture). Changes require coordination with Steve.
add_library(nimbus-contracts STATIC
    src/Types.cpp
    src/Errors.cpp
    src/Clock.cpp
    src/Policy.cpp
    src/TestDoubles.cpp
)

target_include_directories(nimbus-contracts PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_link_libraries(nimbus-contracts PUBLIC Qt6::Core)
target_compile_features(nimbus-contracts PUBLIC cxx_std_17)

if(NIMBUS_BUILD_TESTS)
    foreach(test_name IN ITEMS ids clock result)
        set(target test-contracts-${test_name})
        add_executable(${target} tests/test_${test_name}.cpp)
        target_link_libraries(${target} PRIVATE nimbus-contracts Qt6::Test)
        add_test(NAME contracts.${test_name} COMMAND ${target})
    endforeach()
endif()
