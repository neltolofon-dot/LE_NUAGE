# Owner: TOLOFON Nelkaël (F12). GUI talks to IApiClient only.
qt_add_executable(nimbus-console
    src/main.cpp
    src/MainWindow.cpp
    include/nimbus/console/MainWindow.hpp
)

target_include_directories(nimbus-console PRIVATE include)
target_link_libraries(nimbus-console PRIVATE
    nimbus-contracts nimbus-api Qt6::Widgets Qt6::Network Qt6::Sql
)
