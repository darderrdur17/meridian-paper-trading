// Stage 5: portfolio allocation.
//
// Reads per-fold out-of-sample returns for each strategy and reports what a
// portfolio of them would have done under equal, inverse-variance and
// Sharpe-proportional weights. The point is not to manufacture a better number
// but to test whether diversification actually helps given the measured
// strategy set.
//
// Input CSV: strategy,fold,ret_pct

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct Series {
    std::string name;
    std::vector<double> returns;
};

struct Stats {
    double mean = 0.0;
    double sd = 0.0;
    double sharpe = 0.0;
    double worst = 0.0;
};

Stats stats_of(const std::vector<double>& r) {
    Stats s;
    if (r.empty()) return s;
    double sum = 0.0;
    for (double v : r) sum += v;
    s.mean = sum / static_cast<double>(r.size());
    double var = 0.0;
    for (double v : r) var += (v - s.mean) * (v - s.mean);
    s.sd = r.size() > 1 ? std::sqrt(var / static_cast<double>(r.size() - 1)) : 0.0;
    s.sharpe = s.sd > 1e-12 ? s.mean / s.sd : 0.0;
    s.worst = *std::min_element(r.begin(), r.end());
    return s;
}

double correlation(const std::vector<double>& a, const std::vector<double>& b) {
    const std::size_t n = std::min(a.size(), b.size());
    if (n < 2) return 0.0;
    const Stats sa = stats_of(a);
    const Stats sb = stats_of(b);
    if (sa.sd < 1e-12 || sb.sd < 1e-12) return 0.0;
    double cov = 0.0;
    for (std::size_t i = 0; i < n; ++i) cov += (a[i] - sa.mean) * (b[i] - sb.mean);
    cov /= static_cast<double>(n - 1);
    return cov / (sa.sd * sb.sd);
}

bool parse_double(std::string_view text, double& out) {
    try {
        std::size_t used = 0;
        out = std::stod(std::string(text), &used);
        return used == text.size();
    } catch (...) {
        return false;
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::string input;
    for (int i = 1; i < argc; ++i) {
        const std::string_view flag(argv[i]);
        if (flag == "--help") {
            std::cout << "portfolio_alloc: strategy,fold,ret_pct\n";
            return 0;
        }
        if (flag == "--input" && i + 1 < argc) input = argv[++i];
    }
    if (input.empty()) {
        std::cerr << "usage: portfolio_alloc --input <csv>\n";
        return 1;
    }

    std::ifstream file(input);
    if (!file) {
        std::cerr << "cannot open " << input << "\n";
        return 1;
    }
    std::map<std::string, std::vector<double>> by_name;
    std::string line;
    std::getline(file, line);  // header
    while (std::getline(file, line)) {
        if (line.empty()) continue;
        std::stringstream ss(line);
        std::string name, fold, ret;
        if (!std::getline(ss, name, ',') || !std::getline(ss, fold, ',') ||
            !std::getline(ss, ret, ',')) {
            continue;
        }
        double value = 0.0;
        if (!parse_double(ret, value)) continue;
        by_name[name].push_back(value);
    }
    if (by_name.empty()) {
        std::cerr << "no rows parsed\n";
        return 1;
    }

    std::vector<Series> series;
    for (auto& entry : by_name) series.push_back(Series{entry.first, entry.second});

    std::cout << std::fixed << std::setprecision(3);
    std::cout << "Per-strategy out-of-sample statistics\n\n";
    std::cout << std::left << std::setw(12) << "strategy" << std::right << std::setw(10) << "folds"
              << std::setw(12) << "mean %" << std::setw(12) << "sd %"
              << std::setw(12) << "sharpe" << std::setw(12) << "worst %" << "\n";
    std::vector<Stats> all;
    for (const Series& s : series) {
        const Stats st = stats_of(s.returns);
        all.push_back(st);
        std::cout << std::left << std::setw(12) << s.name << std::right
                  << std::setw(10) << s.returns.size()
                  << std::setw(12) << st.mean << std::setw(12) << st.sd
                  << std::setw(12) << st.sharpe << std::setw(12) << st.worst << "\n";
    }

    if (series.size() >= 2) {
        std::cout << "\nCorrelation matrix\n\n";
        for (std::size_t i = 0; i < series.size(); ++i) {
            std::cout << std::left << std::setw(12) << series[i].name;
            for (std::size_t j = 0; j < series.size(); ++j) {
                std::cout << std::right << std::setw(10)
                          << correlation(series[i].returns, series[j].returns);
            }
            std::cout << "\n";
        }
    }

    // Equal weight.
    const double n = static_cast<double>(series.size());
    double equal_mean = 0.0;
    for (const Stats& st : all) equal_mean += st.mean / n;

    // Inverse variance, only for strategies with positive mean (a negative
    // expectancy strategy gets zero weight no matter how low its variance).
    std::vector<double> inv_var(series.size(), 0.0);
    double inv_sum = 0.0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (all[i].mean > 0.0 && all[i].sd > 1e-12) {
            inv_var[i] = 1.0 / (all[i].sd * all[i].sd);
            inv_sum += inv_var[i];
        }
    }
    double inv_mean = 0.0;
    if (inv_sum > 0.0) {
        for (std::size_t i = 0; i < all.size(); ++i) inv_mean += (inv_var[i] / inv_sum) * all[i].mean;
    }

    // Sharpe proportional, clipped at zero for non-positive Sharpe.
    std::vector<double> sh(series.size(), 0.0);
    double sh_sum = 0.0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        sh[i] = std::max(0.0, all[i].sharpe);
        sh_sum += sh[i];
    }
    double sh_mean = 0.0;
    if (sh_sum > 0.0) {
        for (std::size_t i = 0; i < all.size(); ++i) sh_mean += (sh[i] / sh_sum) * all[i].mean;
    }

    std::cout << "\nAllocation outcomes (mean out-of-sample return per fold)\n\n";
    std::cout << std::left << std::setw(24) << "scheme" << std::right << std::setw(14)
              << "mean %" << std::setw(30) << "weights" << "\n";
    std::cout << std::left << std::setw(24) << "equal weight" << std::right
              << std::setw(14) << equal_mean << "  ";
    for (const Series& s : series) std::cout << s.name << "=" << 100.0 / n << "% ";
    std::cout << "\n";
    std::cout << std::left << std::setw(24) << "inverse variance" << std::right
              << std::setw(14) << inv_mean << "  ";
    for (std::size_t i = 0; i < series.size(); ++i) {
        std::cout << series[i].name << "=" << (inv_sum > 0.0 ? 100.0 * inv_var[i] / inv_sum : 0.0)
                  << "% ";
    }
    std::cout << "\n";
    std::cout << std::left << std::setw(24) << "sharpe proportional" << std::right
              << std::setw(14) << sh_mean << "  ";
    for (std::size_t i = 0; i < series.size(); ++i) {
        std::cout << series[i].name << "=" << (sh_sum > 0.0 ? 100.0 * sh[i] / sh_sum : 0.0)
                  << "% ";
    }
    std::cout << "\n";

    std::cout << "\nA strategy with negative expectancy receives zero weight under both\n"
                 "risk-aware schemes. If every strategy has negative expectancy, no\n"
                 "allocation can produce a positive portfolio.\n";
    return 0;
}
