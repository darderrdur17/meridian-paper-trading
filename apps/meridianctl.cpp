#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include <lowlatency/json.hpp>

#include "common/paths.hpp"
#include "config/Config.hpp"

namespace {

void print_usage() {
    std::cout << "usage: meridianctl [--config path] status|kill|resume\n";
}

}  // namespace

int main(int argc, char** argv) {
    std::string config_path;
    std::string command;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--config" && i + 1 < argc) {
            config_path = argv[++i];
        } else if (arg == "--help" || arg == "-h") {
            print_usage();
            return 0;
        } else if (arg.empty() == false && arg[0] != '-') {
            command = arg;
        } else {
            std::cerr << "unknown argument: " << arg << "\n";
            print_usage();
            return 2;
        }
    }

    if (command.empty()) {
        print_usage();
        return 2;
    }
    if (command != "status" && command != "kill" && command != "resume") {
        std::cerr << "unknown command: " << command << "\n";
        print_usage();
        return 2;
    }

    if (config_path.empty()) {
        config_path = meridian::paths::find_config().string();
    }
    std::string config_error;
    const auto config = meridian::Config::load(config_path, config_error);
    if (config_error.empty() == false) {
        std::cerr << "config error: " << config_error << "\n";
        return 2;
    }

    if (command == "status") {
        const std::filesystem::path summary = config.root / "results" / "meridian_summary.json";
        std::ifstream input(summary);
        if (input.is_open() == false) {
            std::cout << "no run summary found at " << summary.string() << "\n";
            return 0;
        }
        nlohmann::json parsed;
        try {
            input >> parsed;
        } catch (const std::exception& ex) {
            std::cerr << "malformed run summary: " << ex.what() << "\n";
            return 1;
        }
        std::cout << parsed.dump(2) << "\n";
        return 0;
    }

    const std::filesystem::path kill_switch(config.kill_switch_path);
    if (command == "kill") {
        std::error_code ec;
        std::filesystem::create_directories(kill_switch.parent_path(), ec);
        if (ec) {
            std::cerr << "cannot create kill switch directory: " << ec.message() << "\n";
            return 2;
        }
        std::ofstream output(kill_switch, std::ios::trunc);
        output << "halt\n";
        output.flush();
        if (output.good() == false) {
            std::cerr << "cannot write kill switch: " << kill_switch.string() << "\n";
            return 2;
        }
        std::cout << "kill switch armed at " << kill_switch.string() << "\n";
        return 0;
    }

    std::error_code ec;
    if (std::filesystem::exists(kill_switch)) {
        std::filesystem::remove(kill_switch, ec);
        if (ec) {
            std::cerr << "cannot remove kill switch: " << ec.message() << "\n";
            return 2;
        }
    }
    std::cout << "kill switch cleared; restart the daemon to resume\n";
    return 0;
}
