// @Card: check_os
// @Situation Default
// @Is environment_ready == 1
// @Results platform_detected_score == 100

// @Card: check_integrity
// @Situation Default
// @Is environment_ready == 1
// @Needs filesystem_ready == 1
// @Results system_integrity_score == 100

// @Card: check_sdd_layout
// @Situation Default
// @Is environment_ready == 1
// @Results sdd_layout_complete_score == 100

#include <filesystem>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

namespace {

void run_check_os() {
#ifdef _WIN32
    std::cout << "platform_id = 2" << std::endl;
#elif defined(__APPLE__)
    std::cout << "platform_id = 3" << std::endl;
#else
    std::cout << "platform_id = 1" << std::endl;
#endif
    std::cout << "platform_detected_score = 100" << std::endl;
}

void run_check_integrity() {
    int present = 0;
    const char* required[] = {
        "facts/environment.facts",
        "facts/web_platform.facts",
        "sorrel_checkins.md",
        "sorrel_checkouts.md"
    };
    for (const char* path : required) {
        if (fs::exists(path)) ++present;
    }
    std::cout << "required_artifacts_found = " << present << std::endl;
    std::cout << "system_integrity_score = " << (present == 4 ? 100 : (present * 25)) << std::endl;
}

void run_check_sdd_layout() {
    int checks = 0;
    if (fs::exists("cards") && fs::is_directory("cards")) ++checks;
    if (fs::exists("facts") && fs::is_directory("facts")) ++checks;
    if (fs::exists("../../sdd/cards") && fs::is_directory("../../sdd/cards")) ++checks;
    if (fs::exists("../../sdd/facts") && fs::is_directory("../../sdd/facts")) ++checks;
    if (fs::exists("../../../sdd_restrictions.md")) ++checks;
    std::cout << "sdd_layout_checks_passed = " << checks << std::endl;
    std::cout << "sdd_layout_complete_score = " << (checks == 5 ? 100 : (checks * 20)) << std::endl;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    std::string card = argv[1];
    if (card == "check_os") run_check_os();
    else if (card == "check_integrity") run_check_integrity();
    else if (card == "check_sdd_layout") run_check_sdd_layout();
    else return 1;
    return 0;
}
