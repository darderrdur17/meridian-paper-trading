cmake_minimum_required(VERSION 3.20)
project(meridian VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

option(ENABLE_LIVE_GATEWAY "Build the gated live exchange adapter" OFF)

include(cmake/Dependencies.cmake)
find_package(SQLite3 REQUIRED)

add_library(meridian_core STATIC
    core/src/OrderBook.cpp
    core/src/LiquidityModel.cpp
    core/src/MatchingEngine.cpp
    core/src/LatencyRecorder.cpp
    core/src/CsvTradeSource.cpp
    core/src/ReplayRunner.cpp
    core/src/MetricsJsonWriter.cpp
    core/src/MomentumStrategy.cpp
    core/src/MarketMakingStrategy.cpp
    core/src/PairsStrategy.cpp
    core/src/L2DepthSource.cpp
    core/src/BpsGate.cpp
)
target_include_directories(meridian_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/core/include"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_link_libraries(meridian_core PUBLIC spdlog::spdlog_header_only)
target_compile_options(meridian_core PRIVATE -Wall -Wextra -Wpedantic)

add_library(meridian_trading STATIC
    exchange/IExchange.cpp
    exchange/SimulatedExchange.cpp
    execution/OrderManager.cpp
    risk/RiskEngine.cpp
    reconcile/Reconciler.cpp
    audit/AuditLog.cpp
    storage/Storage.cpp
    config/Config.cpp
    common/paths.cpp
    ops/Logger.cpp
    ops/HealthMonitor.cpp
    compliance/ComplianceLedger.cpp
)
target_include_directories(meridian_trading PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/core/include"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_link_libraries(meridian_trading PUBLIC meridian_core SQLite::SQLite3)
target_compile_options(meridian_trading PRIVATE -Wall -Wextra -Wpedantic)

add_executable(meridian apps/meridian.cpp)
target_link_libraries(meridian PRIVATE meridian_trading)
target_compile_options(meridian PRIVATE -Wall -Wextra -Wpedantic)

if(ENABLE_LIVE_GATEWAY)
    find_package(OpenSSL REQUIRED)
    add_library(meridian_live STATIC
        common/Signing.cpp
        common/TlsClient.cpp
        exchange/SecretsLoader.cpp
        exchange/BinanceSpotExchange.cpp
        exchange/MarketDataFeed.cpp
    )
    target_include_directories(meridian_live PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/core/include"
        "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_link_libraries(meridian_live PUBLIC meridian_trading OpenSSL::SSL OpenSSL::Crypto)
    target_compile_options(meridian_live PRIVATE -Wall -Wextra -Wpedantic)

    add_executable(meridian_live_app apps/meridian_live.cpp)
    target_link_libraries(meridian_live_app PRIVATE meridian_live)
    target_compile_options(meridian_live_app PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(replay apps/replay.cpp)
target_link_libraries(replay PRIVATE meridian_core)
target_compile_options(replay PRIVATE -Wall -Wextra -Wpedantic)

add_executable(validate_l2 apps/validate_l2.cpp)
target_link_libraries(validate_l2 PRIVATE meridian_core)
target_compile_options(validate_l2 PRIVATE -Wall -Wextra -Wpedantic)

add_executable(multi_replay apps/multi_replay.cpp)
target_link_libraries(multi_replay PRIVATE meridian_core)
target_compile_options(multi_replay PRIVATE -Wall -Wextra -Wpedantic)

add_executable(strategy_benchmark apps/benchmark.cpp)
target_link_libraries(strategy_benchmark PRIVATE meridian_core)
target_compile_options(strategy_benchmark PRIVATE -Wall -Wextra -Wpedantic)

add_executable(horizon_backtest apps/horizon_backtest.cpp)
target_link_libraries(horizon_backtest PRIVATE meridian_core)
target_compile_options(horizon_backtest PRIVATE -Wall -Wextra -Wpedantic)

add_executable(tick_screen apps/tick_screen.cpp)
target_link_libraries(tick_screen PRIVATE meridian_core)
target_compile_options(tick_screen PRIVATE -Wall -Wextra -Wpedantic)

add_executable(fee_tiers apps/fee_tiers.cpp)
target_compile_options(fee_tiers PRIVATE -Wall -Wextra -Wpedantic)

add_executable(portfolio_alloc apps/portfolio_alloc.cpp)
target_compile_options(portfolio_alloc PRIVATE -Wall -Wextra -Wpedantic)

add_executable(meridianctl apps/meridianctl.cpp)
target_link_libraries(meridianctl PRIVATE meridian_trading)
target_compile_options(meridianctl PRIVATE -Wall -Wextra -Wpedantic)

add_executable(replay_bench bench/replay_bench.cpp)
target_link_libraries(replay_bench PRIVATE meridian_core benchmark::benchmark)

add_executable(trading_bench bench/trading_bench.cpp)
target_link_libraries(trading_bench PRIVATE meridian_trading benchmark::benchmark)

enable_testing()
set(MERIDIAN_CORE_TESTS
    test_ring_buffer
    test_object_pool
    test_liquidity_model
    test_matching_engine
    test_latency
    test_market_making
    test_momentum_strategy
    test_pairs_strategy
    test_l2_depth_source
    test_bps_gate
)
foreach(test_name IN LISTS MERIDIAN_CORE_TESTS)
    add_executable(${test_name} "core/tests/${test_name}.cpp")
    target_link_libraries(${test_name} PRIVATE meridian_core GTest::gtest_main)
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()

add_executable(test_trading "tests/test_trading.cpp")
target_link_libraries(test_trading PRIVATE meridian_trading GTest::gtest_main)
add_test(NAME test_trading COMMAND test_trading)

# Exchange tests need the trading library, which the core test targets do not link.
add_executable(test_exchange_active_index "core/tests/test_exchange_active_index.cpp")
target_link_libraries(test_exchange_active_index PRIVATE meridian_trading GTest::gtest_main)
add_test(NAME test_exchange_active_index COMMAND test_exchange_active_index)

if(ENABLE_LIVE_GATEWAY)
    add_executable(test_binance_exchange tests/test_binance_exchange.cpp)
    target_link_libraries(test_binance_exchange PRIVATE meridian_live GTest::gtest_main)
    add_test(NAME test_binance_exchange COMMAND test_binance_exchange)
endif()
