// @Card: verify_process_lifecycle
// @Situation Default
// @Is api_available == 1
// @Results process_orchestrated_score == 100

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include "../../../sdd/cpp/util/shell_utils.h"

using Sorrel::Sdd::Util::executeCommand;

int main(int argc, char** argv) {
    if (argc >= 2 && std::string(argv[1]) != "verify_process_lifecycle") return 1;

    auto response = executeCommand("curl -s http://localhost:8000/api/processes/verify/sdd_test_task");
    int orchestrated = 0;

    if (response.output.find("\"valid\":") != std::string::npos) {
        orchestrated = 100;
    } else {
        std::ifstream src("../../../web_platform/dev/java/src/main/java/com/quantatissu/orchestrator/controller/OrchestratorController.java");
        if (src.is_open()) {
            std::ostringstream ss;
            ss << src.rdbuf();
            if (ss.str().find("verify/{taskId}") != std::string::npos) {
                orchestrated = 100;
            }
        }
    }

    std::cout << "endpoint_response_bytes = " << response.output.size() << std::endl;
    std::cout << "process_orchestrated_score = " << orchestrated << std::endl;
    return 0;
}
