// @Card: unit_switch_tab
// @Situation Default
// @Is api_available == 1
// @Needs node_available == 1
// @Results switch_tab_score == 100

// @Card: unit_get_state
// @Situation Default
// @Is api_available == 1
// @Needs node_available == 1
// @Results get_state_score == 100

// @Card: unit_list_tasks
// @Situation Default
// @Is api_available == 1
// @Needs node_available == 1
// @Results list_tasks_score == 100

// @Card: unit_train
// @Situation Default
// @Is api_available == 1
// @Needs node_available == 1
// @Results train_started_score == 100

// @Card: unit_generate
// @Situation Default
// @Is api_available == 1
// @Needs node_available == 1
// @Results generate_score == 100

// @Card: unit_query_db
// @Situation Default
// @Is api_available == 1
// @Needs node_available == 1
// @Results query_db_score == 100

// @Card: unit_create_logs
// @Situation Default
// @Is api_available == 1
// @Needs node_available == 1
// @Results logs_created_score == 100

#include <iostream>
#include <string>
#include "../../../sdd/cpp/util/shell_utils.h"

using Sorrel::Sdd::Util::executeCommand;

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    std::string card = argv[1];
    std::string api_cmd = "node ../../../web_platform/frontend/js/api/platform_api.js ";

    if (card == "unit_switch_tab") {
        auto res = executeCommand(api_cmd + "switch_tab '\"playground\"'");
        int score = (res.output.find("\"status\": \"success\"") != std::string::npos) ? 100 : 0;
        std::cout << "response_bytes = " << res.output.size() << std::endl;
        std::cout << "switch_tab_score = " << score << std::endl;
    } else if (card == "unit_get_state") {
        auto res = executeCommand(api_cmd + "get_state");
        int score = (res.output.find("\"tabs\"") != std::string::npos) ? 100 : 0;
        std::cout << "response_bytes = " << res.output.size() << std::endl;
        std::cout << "get_state_score = " << score << std::endl;
    } else if (card == "unit_list_tasks") {
        auto res = executeCommand(api_cmd + "list_tasks");
        int score = (res.output.find("{") != std::string::npos) ? 100 : 0;
        std::cout << "response_bytes = " << res.output.size() << std::endl;
        std::cout << "list_tasks_score = " << score << std::endl;
    } else if (card == "unit_train") {
        auto res = executeCommand(api_cmd + "train '{\"epochs\": 1}'");
        int score = (res.output.find("\"status\": \"started\"") != std::string::npos) ? 100 : 0;
        std::cout << "response_bytes = " << res.output.size() << std::endl;
        std::cout << "train_started_score = " << score << std::endl;
    } else if (card == "unit_generate") {
        auto res = executeCommand(api_cmd + "generate '\"Test prompt\"'");
        int score = (res.output.find("\"status\": \"success\"") != std::string::npos) ? 100 : 0;
        std::cout << "response_bytes = " << res.output.size() << std::endl;
        std::cout << "generate_score = " << score << std::endl;
    } else if (card == "unit_query_db") {
        auto res = executeCommand(api_cmd + "query_db '{\"query\": \"SELECT * FROM platform_logs\", \"collection\": \"platform_logs\"}'");
        int score = (res.output.find("\"status\": \"success\"") != std::string::npos) ? 100 : 0;
        std::cout << "response_bytes = " << res.output.size() << std::endl;
        std::cout << "query_db_score = " << score << std::endl;
    } else if (card == "unit_create_logs") {
        auto res = executeCommand(api_cmd + "create_platform_logs");
        int score = (res.output.find("created") != std::string::npos ||
                     res.output.find("exists") != std::string::npos ||
                     res.output.find("success") != std::string::npos) ? 100 : 0;
        std::cout << "response_bytes = " << res.output.size() << std::endl;
        std::cout << "logs_created_score = " << score << std::endl;
    } else {
        return 1;
    }
    return 0;
}
