#include "harness.h"

#include <iostream>
#include <string>

namespace {

void printUsage() {
    std::cout << "film_prototype - pure-code film-scoring feasibility prototype\n"
              << "\n"
              << "Usage:\n"
              << "  film_prototype render [--outdir DIR]   render demos, cue WAVs, probes and render_meta.json\n"
              << "  film_prototype verify [--out FILE]     run core correctness/stability checks\n"
              << "  film_prototype bench  [--out FILE]     measure CPU, callbacks and memory\n"
              << "  film_prototype profile [--out FILE]    profile 20-instance lanes and footprint\n"
              << "\n"
              << "Defaults:\n"
              << "  DIR  = artifacts/prototype\n"
              << "  FILE = artifacts/prototype/core_checks.json (verify)\n"
              << "         artifacts/prototype/benchmark.json  (bench)\n"
              << "         artifacts/prototype/profile.json    (profile)\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        printUsage();
        return 2;
    }

    const std::string command = argv[1];
    if (command == "--help" || command == "-h" || command == "help") {
        printUsage();
        return 0;
    }

    std::string outputArg;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--out" || arg == "--outdir" || arg == "--output") {
            if (i + 1 >= argc) {
                std::cerr << "Missing value after " << arg << "\n";
                return 2;
            }
            outputArg = argv[++i];
        } else if (arg == "--help" || arg == "-h") {
            printUsage();
            return 0;
        } else if (!arg.empty() && arg[0] != '-' && outputArg.empty()) {
            outputArg = arg;
        } else {
            std::cerr << "Unknown argument: " << arg << "\n";
            printUsage();
            return 2;
        }
    }

    if (command == "render") {
        return harness::runRender(outputArg.empty() ? "artifacts/prototype" : outputArg);
    }
    if (command == "verify") {
        return harness::runVerify(outputArg.empty() ? "artifacts/prototype/core_checks.json" : outputArg);
    }
    if (command == "bench") {
        return harness::runBench(outputArg.empty() ? "artifacts/prototype/benchmark.json" : outputArg);
    }
    if (command == "profile") {
        return harness::runProfile(outputArg.empty() ? "artifacts/prototype/profile.json" : outputArg);
    }

    std::cerr << "Unknown command: " << command << "\n";
    printUsage();
    return 2;
}
