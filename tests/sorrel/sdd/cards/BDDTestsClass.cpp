// @Card: bdd_state_persistence
// @Situation Default
// @Is api_available == 1
// @Needs node_available == 1
// @Results persistence_verified_score == 100

#include <iostream>
#include <string>
#include "../../../sdd/cpp/util/shell_utils.h"

using Sorrel::Sdd::Util::executeCommand;

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    std::string card = argv[1];
    std::string api_cmd = "node ../../../web_platform/frontend/js/api/platform_api.js ";

    if (card == "bdd_state_persistence") {
        executeCommand(api_cmd + "clear_state");
        executeCommand(api_cmd + "switch_tab '\"playground\"'");
        executeCommand(api_cmd + "generate '\"Hello greenhouse\"'");
        executeCommand(api_cmd + "switch_tab '\"config\"'");
        executeCommand(api_cmd + "switch_tab '\"playground\"'");

        auto res = executeCommand(api_cmd + "get_module_state '\"ModelModule\"'");
        int score = (res.output.find("\"lastPrompt\": \"Hello greenhouse\"") != std::string::npos) ? 100 : 0;
        std::cout << "response_bytes = " << res.output.size() << std::endl;
        std::cout << "persistence_verified_score = " << score << std::endl;
    } else {
        return 1;
    }
    return 0;
}
