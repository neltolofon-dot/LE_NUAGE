# Owner: TOLOFON Nelkaël. Local scenario generator; talks to the API only.
add_executable(chacal src/main.cpp)
target_link_libraries(chacal PRIVATE nimbus-contracts nimbus-api Qt6::Core Qt6::Network)
