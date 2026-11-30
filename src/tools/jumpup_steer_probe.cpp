#include "jumpup_steer_probe_engine.hpp"
#include "jumpup_steer_probe_types.hpp"

#include <iostream>
#include <libtorrent/version.hpp>

int main(int argc, char** argv) {
    auto parsed = jumpup::steer::probe::parse_probe_args(argc, argv);
    if (!parsed) {
        bool wants_json = false;
        for (int i = 1; i < argc; ++i) {
            if (std::string_view(argv[i]) == "--json") {
                wants_json = true;
                break;
            }
        }
        if (wants_json) {
            jumpup::steer::probe::ProbeTelemetry err_t{};
            err_t.ok = false;
            err_t.libtorrent_version = lt::version();
            err_t.error = parsed.error().message;
            std::cout << jumpup::steer::probe::to_json(err_t) << '\n';
        } else {
            std::cerr << "Error: " << parsed.error().message << '\n'
                      << jumpup::steer::probe::probe_usage(argc > 0 ? argv[0] : "jumpup_steer_probe");
        }
        return 2;
    }

    const auto& opts = parsed.value();
    if (opts.show_help) {
        std::cout << jumpup::steer::probe::probe_usage(argc > 0 ? argv[0] : "jumpup_steer_probe");
        return 0;
    }
    if (opts.show_version) {
        std::cout << "jumpup_steer_probe (libtorrent " << lt::version() << ")\n";
        return 0;
    }

    jumpup::steer::probe::ProbeTelemetry telemetry{};
    try {
        telemetry = jumpup::steer::probe::run_probe(opts);
    } catch (const std::exception& ex) {
        telemetry.ok = false;
        telemetry.mode = std::string(jumpup::steer::probe::to_string(opts.mode));
        telemetry.libtorrent_version = lt::version();
        telemetry.error = ex.what();
    }
    if (opts.json) {
        std::cout << jumpup::steer::probe::to_json(telemetry) << '\n';
    } else if (!telemetry.ok) {
        std::cerr << "Error: " << telemetry.error << '\n';
    }

    return telemetry.ok ? 0 : 1;
}
