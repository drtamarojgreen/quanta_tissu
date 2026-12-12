#include "RestrictionsClass.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

// @Card: sdd_restrictions_empirical_verification
// TOOLS: g++, filesystem, regex
// PARAMETERS: web_platform.facts
// RESULTS: total_restrictions_violations == 0, restrictions_health_index == 100
int restrictions_verification(const std::map<std::string, std::string>& facts) {
    const std::vector<std::string> card_dirs = {
        "tests/sorrel/sdd/cards",
        "tests/sdd/cards"
    };

    const std::regex empty_catch_re(R"(catch\s*\([^)]*\)\s*\{\s*\})");
    const std::regex deferred_marker_re(std::string("TO") + "DO|" + "FIX" + "ME");
    const std::regex lazy_results_re(std::string(R"(//\s*@Resu)") + R"(lts\s+\S+\s*==\s*(true|false|pass|fail|success)\b)", std::regex::icase);

    int files_scanned = 0;
    int empty_catch_violations = 0;
    int deferred_marker_violations = 0;
    int lazy_results_violations = 0;

    for (const auto& dir : card_dirs) {
        if (!fs::exists(dir) || !fs::is_directory(dir)) continue;
        for (const auto& entry : fs::recursive_directory_iterator(dir)) {
            if (!entry.is_regular_file()) continue;
            auto ext = entry.path().extension().string();
            if (ext != ".cpp" && ext != ".h") continue;

            std::ifstream in(entry.path());
            if (!in.is_open()) continue;
            std::ostringstream ss;
            ss << in.rdbuf();
            std::string content = ss.str();
            ++files_scanned;

            if (std::regex_search(content, empty_catch_re)) {
                ++empty_catch_violations;
                std::cerr << "Restriction violation (empty catch): " << entry.path().string() << std::endl;
            }
            if (std::regex_search(content, deferred_marker_re)) {
                ++deferred_marker_violations;
                std::cerr << "Restriction violation (deferred marker): " << entry.path().string() << std::endl;
            }
            if (std::regex_search(content, lazy_results_re)) {
                ++lazy_results_violations;
                std::cerr << "Restriction violation (non-numeric @Results): " << entry.path().string() << std::endl;
            }
        }
    }

    int total_violations = empty_catch_violations + deferred_marker_violations + lazy_results_violations;
    int max_allowed = facts.count("restrictions_max_violations") ? std::stoi(facts.at("restrictions_max_violations")) : 0;
    int health = (total_violations <= max_allowed) ? 100 : std::max(0, 100 - total_violations * 20);

    std::cout << "sdd_files_scanned = " << files_scanned << std::endl;
    std::cout << "sdd_empty_catch_violations = " << empty_catch_violations << std::endl;
    std::cout << "sdd_deferred_marker_violations = " << deferred_marker_violations << std::endl;
    std::cout << "sdd_lazy_results_violations = " << lazy_results_violations << std::endl;
    std::cout << "total_restrictions_violations = " << total_violations << std::endl;
    std::cout << "restrictions_health_index = " << health << std::endl;
    return (total_violations <= max_allowed) ? 0 : 1;
}
