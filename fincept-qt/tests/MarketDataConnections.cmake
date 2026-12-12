fincept_add_test(tst_market_data_connections
    tst_market_data_connections.cpp
    "${PROJECT_SOURCE_DIR}/src/screens/options_flow/MarketDataConnections.cpp"
    "${PROJECT_SOURCE_DIR}/src/services/unusual_whales/UnusualWhalesExplorerData.cpp"
    "${PROJECT_SOURCE_DIR}/src/services/unusual_whales/UnusualWhalesAccountActions.cpp"
    "${PROJECT_SOURCE_DIR}/src/services/quant_data/QuantDataAnalytics.cpp"
    "${PROJECT_SOURCE_DIR}/src/services/quant_data/QuantDataClient.cpp"
    "${PROJECT_SOURCE_DIR}/src/services/quant_data/QuantDataFlow.cpp"
    "${PROJECT_SOURCE_DIR}/src/core/market/MarketSessions.cpp"
    "${PROJECT_SOURCE_DIR}/src/core/events/EventBus.cpp"
    "${PROJECT_SOURCE_DIR}/src/storage/secure/SecureStorage.cpp"
    "${PROJECT_SOURCE_DIR}/src/core/logging/Logger.cpp"
    ${_UW_EXPLORER_TEST_RESOURCES})
target_link_libraries(tst_market_data_connections PRIVATE Qt6::Widgets Qt6::Network)
