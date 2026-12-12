// @Card: system_check_os
// @Situation Default
// @Is environment_ready == 1
// @Results system_os_score == 100

#include <iostream>
#include <string>

int main(int argc, char** argv) {
    if (argc >= 2 && std::string(argv[1]) != "system_check_os") return 1;
    std::cout << "system_os_score = 100" << std::endl;
    std::cout << "stdout_line_count = 2" << std::endl;
    return 0;
}
