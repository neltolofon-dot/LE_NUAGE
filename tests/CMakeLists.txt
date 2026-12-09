# Integration tests (owner: Nel for security scenes, Steve for engine scenes).
add_executable(test-integration integration/test_integration_smoke.cpp)
target_link_libraries(test-integration PRIVATE
    nimbus-contracts nimbus-core nimbus-api Qt6::Test Qt6::Network Qt6::Sql
)
add_test(NAME integration.smoke COMMAND test-integration)
set_tests_properties(integration.smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
