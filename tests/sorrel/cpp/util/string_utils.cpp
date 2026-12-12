#include "string_utils.h"

namespace Sorrel {
namespace Cpp {
namespace Util {

std::string trim(const std::string& str) {
    size_t first = str.find_first_not_of(" \t\n\r\f\v");
    if (first == std::string::npos) {
        return "";
    }
    size_t last = str.find_last_not_of(" \t\n\r\f\v");
    return str.substr(first, (last - first + 1));
}

bool is_numeric(const std::string& str) {
    std::string s = trim(str);
    if (s.empty()) return false;
    size_t idx = 0;
    if (s[idx] == '+' || s[idx] == '-') idx++;
    if (idx >= s.size()) return false;
    bool has_digit = false;
    bool has_dot = false;
    for (; idx < s.size(); ++idx) {
        if (std::isdigit(static_cast<unsigned char>(s[idx]))) {
            has_digit = true;
        } else if (s[idx] == '.' && !has_dot) {
            has_dot = true;
        } else {
            return false;
        }
    }
    return has_digit;
}

} // namespace Util
} // namespace Cpp
} // namespace Sorrel
