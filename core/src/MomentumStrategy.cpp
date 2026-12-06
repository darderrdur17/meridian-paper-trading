#include <lowlatency/MomentumStrategy.hpp>

#include <lowlatency/OrderBook.hpp>

namespace lowlatency {

void MomentumStrategy::on_trade(const TradeEvent& event, const OrderBook& book) {
    (void)book;
    prices_.push_back(event.price);
    if (prices_.size() > window_) {
        prices_.pop_front();
    }
    if (prices_.size() < window_) {
        position_ = 0;
        return;
    }
    double sum = 0.0;
    for (const double price : prices_) {
        sum += price;
    }
    const double mean = sum / static_cast<double>(prices_.size());
    position_ = event.price > mean ? 1 : (event.price < mean ? -1 : 0);
}

}  // namespace lowlatency
