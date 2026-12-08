#pragma once

// Deterministic composition of fee-reduction layers.
//
// A user's real cost is rarely a single published rate: it is a base tier
// multiplied by token discounts and adjusted by maker rebates. Stacking is
// permitted because it is the only realistic route to the sub-1 bps costs that
// make a thin edge viable. To keep it safe and auditable, composition follows
// one fixed rule:
//
//     effective = clamp( base * product(multipliers) + sum(addends), floor )
//
// Multipliers therefore commute, addends sum, and the result does not depend on
// the order layers are listed. Every applied layer keeps its provenance so a
// user can audit why a given cost was used.

#include <algorithm>
#include <cstddef>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace lowlatency {

struct FeeLayer {
    std::string name;          // e.g. "bnb_token_discount"
    double multiplier = 1.0;   // applied multiplicatively, e.g. 0.75 for 25% off
    double addend_bps = 0.0;   // applied additively after multipliers, e.g. -0.3
    std::string source;        // provenance, e.g. "binance fee schedule 2026-12-08"
    bool verified = false;     // false means the figure is an assumption
};

struct FeeStackConfig {
    std::string venue = "binance_spot_vip0";
    double base_maker_bps = 7.5;
    std::vector<FeeLayer> layers;
    // Clamp. Prevents a modelling mistake from producing an absurd negative
    // fee. Negative values are legitimate (maker rebates) so the default floor
    // is below zero rather than at zero.
    double floor_bps = -5.0;
    // When false only the first layer is applied. Stacking is on by default
    // because forbidding it forbids every viable configuration.
    bool allow_stacking = true;
};

class FeeStack {
public:
    explicit FeeStack(FeeStackConfig cfg)
        : cfg_(std::move(cfg)), effective_bps_(cfg_.base_maker_bps) {
        // Select layers. With stacking disabled only the first is used.
        std::vector<FeeLayer> selected;
        for (const FeeLayer& layer : cfg_.layers) {
            selected.push_back(layer);
            if (!cfg_.allow_stacking) break;
        }

        double product = 1.0;
        double addend = 0.0;
        for (const FeeLayer& layer : selected) {
            product *= layer.multiplier;
            addend += layer.addend_bps;
        }

        double value = cfg_.base_maker_bps * product + addend;
        clamped_ = value < cfg_.floor_bps;
        if (clamped_) value = cfg_.floor_bps;

        effective_bps_ = value;
        applied_ = std::move(selected);
        multiplier_ = product;
        addend_ = addend;
    }

    double effective_bps() const noexcept { return effective_bps_; }
    bool stacked() const noexcept { return applied_.size() > 1; }
    bool clamped() const noexcept { return clamped_; }
    const std::vector<FeeLayer>& applied() const noexcept { return applied_; }

    // True when any applied layer is unverified. Callers must surface this
    // rather than silently presenting an assumption as a measured cost.
    bool has_unverified_layer() const noexcept {
        for (const FeeLayer& layer : applied_) {
            if (!layer.verified) return true;
        }
        return false;
    }

    std::string breakdown() const {
        std::ostringstream out;
        out.precision(6);
        out << cfg_.base_maker_bps << " * " << multiplier_ << " + " << addend_
            << " = " << effective_bps_;
        if (clamped_) out << " (clamped at floor " << cfg_.floor_bps << ")";
        if (!applied_.empty()) {
            out << " [";
            for (std::size_t i = 0; i < applied_.size(); ++i) {
                if (i > 0) out << ", ";
                out << applied_[i].name;
            }
            out << "]";
        }
        return out.str();
    }

private:
    FeeStackConfig cfg_;
    std::vector<FeeLayer> applied_;
    double effective_bps_ = 0.0;
    double multiplier_ = 1.0;
    double addend_ = 0.0;
    bool clamped_ = false;
};

}  // namespace lowlatency
