#ifndef SORREL_SDD_UTIL_SHELL_UTILS_H
#define SORREL_SDD_UTIL_SHELL_UTILS_H

#include <array>
#include <cstdio>
#include <string>
#include <utility>

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace Sorrel::Sdd::Util {

struct CommandResult {
    int exit_code = -1;
    std::string output;
};

inline CommandResult executeCommand(const std::string& cmd) {
    std::array<char, 256> buffer{};
    std::string output;
#ifdef _WIN32
    // Windows cmd.exe /c strips the first and last '"' when a command starts with '"'.
    // Wrapping the entire command in an extra pair of quotes preserves inner quotes.
    std::string effective_cmd = (!cmd.empty() && cmd.front() == '"') ? ("\"" + cmd + "\"") : cmd;
    FILE* pipe = _popen(effective_cmd.c_str(), "r");
#else
    FILE* pipe = popen(cmd.c_str(), "r");
#endif
    if (!pipe) {
        return {-1, ""};
    }
    while (std::fgets(buffer.data(), static_cast<int>(buffer.size()), pipe) != nullptr) {
        output += buffer.data();
    }
#ifdef _WIN32
    int exit_code = _pclose(pipe);
#else
    int status = pclose(pipe);
    int exit_code = (status != -1 && WIFEXITED(status)) ? WEXITSTATUS(status) : -1;
#endif
    return {exit_code, output};
}

inline std::string quoteArg(const std::string& s) {
#ifdef _WIN32
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else out += c;
    }
    return out + "\"";
#else
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out + "'";
#endif
}

} // namespace Sorrel::Sdd::Util

#endif // SORREL_SDD_UTIL_SHELL_UTILS_H
