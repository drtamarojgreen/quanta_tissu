#ifndef SORREL_SDD_UTIL_FACT_UTILS_H
#define SORREL_SDD_UTIL_FACT_UTILS_H

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <string>

namespace Sorrel::Sdd::Util {

inline std::string trim(const std::string& s) {
    size_t first = s.find_first_not_of(" \t\n\r\f\v");
    if (first == std::string::npos) return "";
    size_t last = s.find_last_not_of(" \t\n\r\f\v");
    return s.substr(first, last - first + 1);
}

// facts[situation][level][key] = value
using SituationFacts = std::map<std::string, std::map<std::string, std::map<std::string, std::string>>>;

class FactReader {
public:
    // Flat key-value reader matching quanta_glia's FactReader::readFacts
    static std::map<std::string, std::string> readFacts(const std::string& filepath) {
        std::map<std::string, std::string> facts;
        std::ifstream file(filepath);
        if (!file.is_open()) return facts;

        std::string line;
        while (std::getline(file, line)) {
            std::string trimmed = trim(line);
            if (trimmed.empty() || trimmed[0] == '#' || trimmed.rfind("Situation:", 0) == 0) continue;

            // Handle "Is key = value", "Needs key = value", "Results key = value"
            size_t space_pos = trimmed.find(' ');
            if (space_pos == std::string::npos) continue;

            std::string rest = trimmed.substr(space_pos + 1);
            size_t eq_pos = rest.find('=');
            if (eq_pos != std::string::npos) {
                std::string key = trim(rest.substr(0, eq_pos));
                std::string value = trim(rest.substr(eq_pos + 1));
                if (!key.empty()) {
                    facts[key] = value;
                }
            }
        }
        return facts;
    }

    // Situation- and level-indexed reader for card_runner
    static SituationFacts readSituations(const std::string& filepath) {
        SituationFacts indexed;
        std::ifstream file(filepath);
        if (!file.is_open()) return indexed;

        std::string situation = "Default";
        std::string line;
        while (std::getline(file, line)) {
            std::string trimmed = trim(line);
            if (trimmed.empty() || trimmed[0] == '#') continue;

            if (trimmed.rfind("Situation:", 0) == 0) {
                situation = trim(trimmed.substr(10));
                indexed[situation];
                continue;
            }

            size_t space_pos = trimmed.find(' ');
            if (space_pos == std::string::npos) continue;
            std::string level = trimmed.substr(0, space_pos);
            std::string rest = trim(trimmed.substr(space_pos + 1));

            size_t eq_pos = rest.find("==");
            size_t eq_len = 2;
            if (eq_pos == std::string::npos) {
                eq_pos = rest.find('=');
                eq_len = 1;
            }
            if (eq_pos != std::string::npos) {
                std::string key = trim(rest.substr(0, eq_pos));
                std::string value = trim(rest.substr(eq_pos + eq_len));
                if (!key.empty()) {
                    indexed[situation][level][key] = value;
                }
            }
        }
        return indexed;
    }
};

} // namespace Sorrel::Sdd::Util

#endif // SORREL_SDD_UTIL_FACT_UTILS_H
