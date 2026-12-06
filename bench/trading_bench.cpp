#include <benchmark/benchmark.h>

#include "risk/RiskEngine.hpp"

static void BM_RiskCheck(benchmark::State& state) {
    meridian::RiskEngine risk(meridian::RiskEngine::defaults());
    meridian::OrderRequest request;
    request.client_order_id = "bench";
    request.side = "BUY";
    request.type = "LIMIT";
    request.price = 50000.0;
    request.qty = 0.001;
    meridian::RiskContext context;
    context.last_price = 50000.0;
    std::string error;
    for (auto _ : state) {
        benchmark::DoNotOptimize(risk.check(request, context, error));
    }
}

BENCHMARK(BM_RiskCheck);

BENCHMARK_MAIN();
