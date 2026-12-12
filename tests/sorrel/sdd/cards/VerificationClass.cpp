// @Card: verify_persistence
// @Situation Default
// @Is api_available == 1
// @Needs node_available == 1
// @Results state_persisted_score == 100

// @Card: verify_platform_logs
// @Situation Default
// @Is api_available == 1
// @Needs node_available == 1
// @Results collection_created_score == 100

#include <iostream>
#include <string>
#include "../../../sdd/cpp/util/shell_utils.h"

using Sorrel::Sdd::Util::executeCommand;

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    std::string card = argv[1];
    std::string api_cmd = "node ../../../web_platform/frontend/js/api/platform_api.js ";

    if (card == "verify_persistence") {
        executeCommand(api_cmd + "clear_state");
        executeCommand(api_cmd + "switch_tab '\"playground\"'");
        executeCommand(api_cmd + "generate '\"Persistence Test\"'");
        executeCommand(api_cmd + "switch_tab '\"config\"'");
        executeCommand(api_cmd + "switch_tab '\"playground\"'");

        auto res = executeCommand(api_cmd + "get_module_state '\"ModelModule\"'");
        int persisted = (res.output.find("\"lastPrompt\": \"Persistence Test\"") != std::string::npos) ? 100 : 0;
        std::cout << "response_bytes = " << res.output.size() << std::endl;
        std::cout << "state_persisted_score = " << persisted << std::endl;
    } else if (card == "verify_platform_logs") {
        auto res = executeCommand(api_cmd + "create_platform_logs");
        int created = (res.output.find("created") != std::string::npos ||
                       res.output.find("exists") != std::string::npos ||
                       res.output.find("success") != std::string::npos) ? 100 : 0;
        std::cout << "response_bytes = " << res.output.size() << std::endl;
        std::cout << "collection_created_score = " << created << std::endl;
    } else {
        return 1;
    }
    return 0;
}
