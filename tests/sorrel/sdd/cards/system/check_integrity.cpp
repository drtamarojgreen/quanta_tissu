// @Card: system_check_integrity
// @Situation Default
// @Is environment_ready == 1
// @Is compiler_available == 1
// @Results system_subdir_integrity_score == 100

#include <filesystem>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

int main(int argc, char** argv) {
    if (argc >= 2 && std::string(argv[1]) != "system_check_integrity") return 1;
    int exists_count = 0;
    if (fs::exists("../../../tissdb/query/parser.cpp")) ++exists_count;
    if (fs::exists("../../../tissdb/query/executor.cpp")) ++exists_count;
    if (fs::exists("../../../sdd_restrictions.md")) ++exists_count;
    std::cout << "verified_core_files = " << exists_count << std::endl;
    std::cout << "system_subdir_integrity_score = " << (exists_count == 3 ? 100 : 0) << std::endl;
    return 0;
}
