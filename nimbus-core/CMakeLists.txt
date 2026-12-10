# Owner: TOLOFON Nelkaël. Steve's engine sources live in f1-resources .. f11-chaos
# and are added here by Steve when his branch is merged; do not edit his files.

add_subdirectory(f1-resources)
add_subdirectory(f2-networks)
add_subdirectory(f3-scheduler)
add_subdirectory(f4-controllers)
add_subdirectory(f11-chaos)

add_library(nimbus-core STATIC
    src/core_version.cpp
    src/iam/SecureToken.cpp
    src/iam/IamStore.cpp
    src/iam/PolicyJson.cpp
    src/iam/PolicyEngine.cpp
    src/iam/IamService.cpp
    src/audit/AuditLog.cpp
    src/secretvault/SecretVault.cpp
    src/privileges/PrivilegeAnalyzer.cpp
    src/billing/Metering.cpp
)

target_include_directories(nimbus-core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_link_libraries(nimbus-core PUBLIC
    nimbus-contracts
    nimbus-f1
    nimbus-f2
    nimbus-f3
    nimbus-f4
    nimbus-f11
    Qt6::Core
    Qt6::Sql
    Qt6::Gui
    OpenSSL::Crypto
)
target_compile_features(nimbus-core PUBLIC cxx_std_17)

if(NIMBUS_BUILD_TESTS)
    add_executable(test-core tests/test_core_smoke.cpp)
    target_link_libraries(test-core PRIVATE nimbus-core Qt6::Test)
    add_test(NAME core.unit COMMAND test-core)

    foreach(test_name IN ITEMS iam_policy iam_persistence iam_sessions audit secrets privileges billing)
        set(target test-core-${test_name})
        add_executable(${target} tests/test_${test_name}.cpp)
        target_link_libraries(${target} PRIVATE nimbus-core Qt6::Test Qt6::Sql)
        add_test(NAME core.${test_name} COMMAND ${target})
    endforeach()
endif()
