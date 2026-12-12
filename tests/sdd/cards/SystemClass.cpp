#include "SystemClass.h"
#include <filesystem>
#include <iostream>
#include <vector>

namespace fs = std::filesystem;

// @Card: system_environment_empirical_verification
// TOOLS: g++, filesystem
// PARAMETERS: environment.facts
// RESULTS: system_core_paths_found == 5, system_health_score == 100
int system_verification(const std::map<std::string, std::string>& facts) {
    const std::vector<std::string> core_paths = {
        "tissdb",
        "tests/sdd",
        "tests/sorrel/sdd",
        "sdd_restrictions.md",
        "docs/tissql.ebnf"
    };

    int found = 0;
    for (const auto& p : core_paths) {
        if (fs::exists(p)) ++found;
    }

    int expected = 5;
    auto it = facts.find("sdd_layout_expected_paths");
    if (it != facts.end()) expected = std::stoi(it->second);

    int score = (found == expected) ? 100 : (found * 100 / expected);
    std::cout << "system_facts_loaded = " << facts.size() << std::endl;
    std::cout << "system_core_paths_found = " << found << std::endl;
    std::cout << "system_health_score = " << score << std::endl;
    return (score == 100) ? 0 : 1;
}
