# Owner: TOLOFON Nelkaël (F12). GUI talks to IApiClient only.
qt_add_executable(nimbus-console
    src/main.cpp
)

add_library(nimbus-console-ui STATIC
    src/MainWindow.cpp
    src/ResourceModel.cpp
    src/ApiSession.cpp
    src/Style.cpp
    include/nimbus/console/MainWindow.hpp
    include/nimbus/console/ResourceModel.hpp
    include/nimbus/console/ApiSession.hpp
    include/nimbus/console/Style.hpp
)
target_include_directories(nimbus-console-ui PUBLIC include)
target_link_libraries(nimbus-console-ui PUBLIC nimbus-contracts nimbus-api Qt6::Widgets Qt6::Network)
target_link_libraries(nimbus-console PRIVATE nimbus-console-ui)

if(NIMBUS_BUILD_TESTS)
    qt_add_executable(test-console
        tests/test_console.cpp
    )
    target_link_libraries(test-console PRIVATE nimbus-console-ui Qt6::Test Qt6::Widgets Qt6::Network)
    add_test(NAME console.preview COMMAND test-console)
    set_tests_properties(console.preview PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    qt_add_executable(test-console-workflows
        tests/test_workflows.cpp
    )
    target_include_directories(test-console-workflows PRIVATE include)
    target_link_libraries(test-console-workflows PRIVATE nimbus-console-ui Qt6::Test Qt6::Widgets Qt6::Network)
    add_test(NAME console.workflows COMMAND test-console-workflows)
    set_tests_properties(console.workflows PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
endif()
