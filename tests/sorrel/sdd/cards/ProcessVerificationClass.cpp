// @Card: verify_process_continuity
// @Situation Default
// @Is api_available == 1
// @Is backend_running == 1
// @Needs node_available == 1
// @Results process_continued_score == 100

// @Card: verify_log_integrity
// @Situation Default
// @Is api_available == 1
// @Is backend_running == 1
// @Needs node_available == 1
// @Results logs_consistent_score == 100

#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include "../../../sdd/cpp/util/shell_utils.h"

using Sorrel::Sdd::Util::executeCommand;

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    std::string card = argv[1];
    std::string api_cmd = "node ../../../web_platform/frontend/js/api/platform_api.js ";

    if (card == "verify_process_continuity") {
        executeCommand(api_cmd + "execute_analyzer_start");
        std::this_thread::sleep_for(std::chrono::seconds(2));
        executeCommand(api_cmd + "rehydrate");

        auto res = executeCommand(api_cmd + "get_task_status '\"analyzer\"'");
        int score = (res.output.find("\"status\": \"running\"") != std::string::npos) ? 100 : 0;
        std::cout << "status_response_bytes = " << res.output.size() << std::endl;
        std::cout << "process_continued_score = " << score << std::endl;

        executeCommand(api_cmd + "execute_analyzer_stop");
    } else if (card == "verify_log_integrity") {
        executeCommand(api_cmd + "execute_analyzer_start");
        std::this_thread::sleep_for(std::chrono::seconds(3));

        auto logs1 = executeCommand(api_cmd + "get_task_status '\"analyzer\"'");
        executeCommand(api_cmd + "rehydrate");
        std::this_thread::sleep_for(std::chrono::seconds(1));

        auto logs2 = executeCommand(api_cmd + "get_task_status '\"analyzer\"'");
        int score = (logs2.output.find("\"logs\"") != std::string::npos &&
                     logs2.output.size() >= logs1.output.size()) ? 100 : 0;
        std::cout << "logs_before_bytes = " << logs1.output.size() << std::endl;
        std::cout << "logs_after_bytes = " << logs2.output.size() << std::endl;
        std::cout << "logs_consistent_score = " << score << std::endl;

        executeCommand(api_cmd + "execute_analyzer_stop");
    } else {
        return 1;
    }
    return 0;
}
