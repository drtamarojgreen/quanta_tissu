#include "WebPlatformClass.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

// @Card: web_platform_structure_empirical_verification
// TOOLS: g++, filesystem
// PARAMETERS: web_platform.facts
// RESULTS: web_platform_markers_found == 2, web_platform_structure_score == 100
int web_platform_verification(const std::map<std::string, std::string>& facts) {
    int markers = 0;

    if (fs::exists("web_platform/frontend/js/api/platform_api.js")) {
        ++markers;
    }

    std::ifstream orch("web_platform/dev/java/src/main/java/com/quantatissu/orchestrator/controller/OrchestratorController.java");
    if (orch.is_open()) {
        std::ostringstream ss;
        ss << orch.rdbuf();
        if (ss.str().find("verify/{taskId}") != std::string::npos) {
            ++markers;
        }
    }

    int expected = facts.count("web_platform_expected_markers") ? std::stoi(facts.at("web_platform_expected_markers")) : 2;
    int score = (markers == expected) ? 100 : (markers * 100 / expected);

    std::cout << "web_platform_markers_found = " << markers << std::endl;
    std::cout << "web_platform_structure_score = " << score << std::endl;
    return (score == 100) ? 0 : 1;
}
