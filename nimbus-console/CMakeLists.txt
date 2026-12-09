# Owner: TOLOFON Nelkaël (F12). GUI talks to IApiClient only.
qt_add_executable(nimbus-console
    src/main.cpp
    src/MainWindow.cpp
    src/ResourceModel.cpp
    include/nimbus/console/MainWindow.hpp
    include/nimbus/console/ResourceModel.hpp
)

target_include_directories(nimbus-console PRIVATE include)
target_link_libraries(nimbus-console PRIVATE
    nimbus-contracts nimbus-api Qt6::Widgets Qt6::Network Qt6::Sql
)

if(NIMBUS_BUILD_TESTS)
    qt_add_executable(test-console
        tests/test_console.cpp
        src/MainWindow.cpp
        src/ResourceModel.cpp
        include/nimbus/console/MainWindow.hpp
        include/nimbus/console/ResourceModel.hpp
    )
    target_include_directories(test-console PRIVATE include)
    target_link_libraries(test-console PRIVATE nimbus-contracts nimbus-api Qt6::Test Qt6::Widgets Qt6::Network Qt6::Sql)
    add_test(NAME console.preview COMMAND test-console)
    set_tests_properties(console.preview PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
