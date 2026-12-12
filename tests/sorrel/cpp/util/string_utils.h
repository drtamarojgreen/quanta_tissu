#ifndef SORREL_STRING_UTILS_H
#define SORREL_STRING_UTILS_H

#include <string>
#include <cctype>

namespace Sorrel {
namespace Cpp {
namespace Util {

// Trim leading and trailing whitespace from a string.
std::string trim(const std::string& str);

// Check whether a string represents a numeric empirical measurement (integer or decimal).
bool is_numeric(const std::string& str);

} // namespace Util
} // namespace Cpp
} // namespace Sorrel

#endif // SORREL_STRING_UTILS_H
