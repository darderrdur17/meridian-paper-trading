#include <lowlatency/MetricsJsonWriter.hpp>

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace lowlatency {

void MetricsJsonWriter::append_escaped(std::string& out, std::string_view value) {
    for (const char c : value) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c; break;
        }
    }
}

void MetricsJsonWriter::write(const ReplayResult& result, const ReplayConfig& cfg) const {
    (void)cfg;
    std::string metrics;
    std::ostringstream number;
    number << std::setprecision(10);
    const auto num = [&number](double value) {
        number.str("");
        number.clear();
        number << value;
        return number.str();
    };

    metrics += "{\n";
    metrics += "  \"schema_version\": 2,\n";
    metrics += "  \"input\": \"";
    append_escaped(metrics, result.metrics.input_path);
    metrics += "\",\n";
    metrics += "  \"seed\": " + std::to_string(result.metrics.seed) + ",\n";
    metrics += "  \"events_processed\": " + std::to_string(result.metrics.events_processed) + ",\n";
    metrics += "  \"malformed_rows\": " + std::to_string(result.metrics.malformed_rows) + ",\n";
    metrics += "  \"book_levels\": " + std::to_string(result.metrics.book_levels) + ",\n";
    metrics += "  \"wall_clock_ms\": " + num(result.metrics.wall_clock_ms) + ",\n";
    metrics += "  \"throughput_events_per_s\": " + num(result.metrics.throughput_events_per_s) + ",\n";
    metrics += "  \"latency_ns\": {\n";
    metrics += "    \"min\": " + std::to_string(result.metrics.latency.min_ns) + ",\n";
    metrics += "    \"median\": " + std::to_string(result.metrics.latency.median_ns) + ",\n";
    metrics += "    \"p95\": " + std::to_string(result.metrics.latency.p95_ns) + ",\n";
    metrics += "    \"p99\": " + std::to_string(result.metrics.latency.p99_ns) + ",\n";
    metrics += "    \"max\": " + std::to_string(result.metrics.latency.max_ns) + "\n";
    metrics += "  },\n";
    metrics += "  \"book_state_hash\": \"" + std::to_string(result.metrics.book_state_hash) + "\",\n";
    metrics += "  \"ring_capacity\": " + std::to_string(result.metrics.ring_capacity) + ",\n";
    metrics += "  \"input_validation\": {\n";
    metrics += "    \"duplicate_trade_ids\": " + std::to_string(result.metrics.validation.duplicate_trade_ids) + ",\n";
    metrics += "    \"out_of_order_ids\": " + std::to_string(result.metrics.validation.out_of_order_ids) + ",\n";
    metrics += "    \"out_of_order_timestamps\": " + std::to_string(result.metrics.validation.out_of_order_timestamps) + "\n";
    metrics += "  },\n";
    const auto& s = result.strategy_metrics;
    metrics += "  \"strategy\": {\n";
    metrics += "    \"name\": \"";
    append_escaped(metrics, s.name);
    metrics += "\",\n";
    metrics += "    \"fills\": " + std::to_string(s.fills) + ",\n";
    metrics += "    \"buy_fills\": " + std::to_string(s.buy_fills) + ",\n";
    metrics += "    \"sell_fills\": " + std::to_string(s.sell_fills) + ",\n";
    metrics += "    \"gross_pnl\": " + num(s.gross_pnl) + ",\n";
    metrics += "    \"fees\": " + num(s.fees) + ",\n";
    metrics += "    \"maker_fees\": " + num(s.maker_fees) + ",\n";
    metrics += "    \"taker_fees\": " + num(s.taker_fees) + ",\n";
    metrics += "    \"net_pnl\": " + num(s.net_pnl) + ",\n";
    metrics += "    \"final_inventory\": " + num(s.final_inventory) + ",\n";
    metrics += "    \"max_abs_inventory\": " + num(s.max_abs_inventory) + ",\n";
    metrics += "    \"max_drawdown\": " + num(s.max_drawdown) + ",\n";
    metrics += "    \"sharpe_event_scaled\": " + num(s.sharpe_event_scaled) + ",\n";
    metrics += "    \"adverse_selection_cost\": " + num(s.adverse_selection_cost) + ",\n";
    metrics += "    \"on_trade_total_ns\": " + num(s.on_trade_total_ns) + ",\n";
    metrics += "    \"on_trade_calls\": " + std::to_string(s.on_trade_calls) + ",\n";
    metrics += "    \"suppressed_fills\": " + std::to_string(s.suppressed_fills) + ",\n";
    metrics += "    \"final_sigma\": " + num(s.final_sigma) + ",\n";
    metrics += "    \"final_ofi\": " + num(s.final_ofi) + ",\n";
    metrics += "    \"markout_avg\": " + num(s.markout_avg) + ",\n";
    metrics += "    \"quote_saturation_events\": " + std::to_string(s.quote_saturation_events) + ",\n";
    metrics += "    \"halted\": " + std::string(s.halted ? "true" : "false") + "\n";
    metrics += "  },\n";
    metrics += "  \"latency_histogram\": {\n";
    metrics += "    \"bucket_width_power\": 2,\n";
    metrics += "    \"buckets\": [";
    for (std::size_t i = 0; i < result.latency_histogram.size(); ++i) {
        if (i > 0) {
            metrics += ", ";
        }
        metrics += "[" + std::to_string(i) + ", " + std::to_string(result.latency_histogram[i]) + "]";
    }
    metrics += "]\n";
    metrics += "  }\n";
    metrics += "}\n";
    if (!metrics_path_.empty()) {
        const std::filesystem::path path(metrics_path_);
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path());
        }
        std::ofstream out(path);
        out << metrics;
    }

    std::string snapshots;
    snapshots += "{\n";
    snapshots += "  \"schema_version\": 1,\n";
    snapshots += "  \"seed\": " + std::to_string(result.metrics.seed) + ",\n";
    snapshots += "  \"book_levels\": " + std::to_string(result.metrics.book_levels) + ",\n";
    snapshots += "  \"tick_size\": 0.01,\n";
    snapshots += "  \"size_scale\": 100000000,\n";
    snapshots += "  \"latency_sample_stride\": " + std::to_string(result.latency_sample_stride) + ",\n";
    snapshots += "  \"latency_samples_ns\": [";
    for (std::size_t i = 0; i < result.latency_samples_ns.size(); ++i) {
        if (i > 0) {
            snapshots += ", ";
        }
        snapshots += std::to_string(result.latency_samples_ns[i]);
    }
    snapshots += "],\n";
    snapshots += "  \"snapshots\": [";
    for (std::size_t i = 0; i < result.snapshots.size(); ++i) {
        const auto& snap = result.snapshots[i];
        if (i > 0) {
            snapshots += ",";
        }
        snapshots += "\n    {\n";
        snapshots += "      \"event_index\": " + std::to_string(snap.event_index) + ",\n";
        snapshots += "      \"timestamp_ms\": " + std::to_string(snap.timestamp_ms) + ",\n";
        snapshots += "      \"bids\": [";
        for (std::size_t j = 0; j < snap.bids.size(); ++j) {
            if (j > 0) {
                snapshots += ", ";
            }
            const auto& level = snap.bids[j];
            snapshots += "{\"price\": " + num(level.price) + ", \"size\": " + num(level.size)
                       + ", \"cumulative\": " + num(level.cumulative)
                       + ", \"side\": \"Buy\"}";
        }
        snapshots += "],\n";
        snapshots += "      \"asks\": [";
        for (std::size_t j = 0; j < snap.asks.size(); ++j) {
            if (j > 0) {
                snapshots += ", ";
            }
            const auto& level = snap.asks[j];
            snapshots += "{\"price\": " + num(level.price) + ", \"size\": " + num(level.size)
                       + ", \"cumulative\": " + num(level.cumulative)
                       + ", \"side\": \"Sell\"}";
        }
        snapshots += "],\n";
        snapshots += "      \"mid\": " + num(snap.mid) + ",\n";
        snapshots += "      \"spread\": " + num(snap.spread) + "\n";
        snapshots += "    }";
    }
    snapshots += "\n  ],\n";
    snapshots += "  \"strategy_snapshots\": [";
    for (std::size_t i = 0; i < result.strategy_snapshots.size(); ++i) {
        const auto& snap = result.strategy_snapshots[i];
        if (i > 0) {
            snapshots += ",";
        }
        snapshots += "\n    {\n";
        snapshots += "      \"event_index\": " + std::to_string(snap.event_index) + ",\n";
        snapshots += "      \"fair_value\": " + num(snap.fair_value) + ",\n";
        snapshots += "      \"bid_quote\": " + num(snap.bid_quote) + ",\n";
        snapshots += "      \"ask_quote\": " + num(snap.ask_quote) + ",\n";
        snapshots += "      \"inventory\": " + num(snap.inventory) + ",\n";
        snapshots += "      \"equity\": " + num(snap.equity) + ",\n";
        snapshots += "      \"ofi\": " + num(snap.ofi) + ",\n";
        snapshots += "      \"sigma\": " + num(snap.sigma) + ",\n";
        snapshots += "      \"queue_ahead_bid\": " + num(snap.queue_ahead_bid) + ",\n";
        snapshots += "      \"queue_ahead_ask\": " + num(snap.queue_ahead_ask) + ",\n";
        snapshots += "      \"markout_avg\": " + num(snap.markout_avg) + "\n";
        snapshots += "    }";
    }
    snapshots += "\n  ]\n";
    snapshots += "}\n";
    if (!snapshots_path_.empty()) {
        const std::filesystem::path path(snapshots_path_);
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path());
        }
        std::ofstream out(path);
        out << snapshots;
    }
}

}  // namespace lowlatency
