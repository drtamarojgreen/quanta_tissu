// card_runner: discovers SDD verification cards recursively under cards/,
// evaluates @Situation, @Is, and @Needs preconditions against fact files,
// runs compiled cards, validates numeric empirical @Results, and writes
// timestamped reports under reports/.
//
// Usage:
//   ./card_runner [facts_file] [--list] [--card <name>] [--no-report]

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "../cpp/util/string_utils.h"
#include "../../sdd/cpp/util/fact_utils.h"
#include "../../sdd/cpp/util/shell_utils.h"

namespace fs = std::filesystem;
using Sorrel::Cpp::Util::is_numeric;
using Sorrel::Cpp::Util::trim;
using Sorrel::Sdd::Util::executeCommand;
using Sorrel::Sdd::Util::FactReader;
using Sorrel::Sdd::Util::quoteArg;
using Sorrel::Sdd::Util::SituationFacts;

namespace {

bool split_condition(const std::string& text, std::string& key, std::string& value) {
    size_t pos = text.find("==");
    size_t len = 2;
    if (pos == std::string::npos) {
        pos = text.find('=');
        len = 1;
    }
    if (pos == std::string::npos) return false;
    key = trim(text.substr(0, pos));
    value = trim(text.substr(pos + len));
    return !key.empty();
}

struct Condition {
    std::string key;
    std::string value;
};

struct LogicalCard {
    std::string name;
    std::string class_name;
    fs::path source;
    fs::path executable;
    std::string situation = "Default";
    std::vector<Condition> is;
    std::vector<Condition> needs;
    std::vector<Condition> results;
};

fs::path resolve_executable_path(const fs::path& source_path) {
    fs::path base = source_path.parent_path() / source_path.stem();
#ifdef _WIN32
    fs::path exe = base;
    exe += ".exe";
    if (fs::exists(exe)) return exe;
    return exe;
#else
    return base;
#endif
}

std::vector<LogicalCard> discover_cards(const fs::path& cards_dir) {
    std::vector<LogicalCard> cards;
    if (!fs::exists(cards_dir) || !fs::is_directory(cards_dir)) {
        return cards;
    }

    std::vector<fs::path> sources;
    for (const auto& entry : fs::recursive_directory_iterator(cards_dir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".cpp") {
            sources.push_back(entry.path());
        }
    }
    std::sort(sources.begin(), sources.end());

    for (const auto& src : sources) {
        fs::path rel = fs::relative(src, cards_dir);
        std::string class_name = rel.parent_path().empty()
                                     ? src.stem().string()
                                     : rel.parent_path().generic_string() + "/" + src.stem().string();
        fs::path exe_path = resolve_executable_path(src);

        std::ifstream in(src);
        std::string line;
        LogicalCard* current = nullptr;

        while (std::getline(in, line)) {
            std::string t = trim(line);
            if (t.rfind("// @", 0) != 0) {
                if (!t.empty() && t.rfind("//", 0) != 0) {
                    current = nullptr;
                }
                continue;
            }
            std::string decl = t.substr(4);
            if (decl.rfind("Card:", 0) == 0) {
                LogicalCard card;
                card.name = trim(decl.substr(5));
                card.class_name = class_name;
                card.source = src;
                card.executable = exe_path;
                cards.push_back(std::move(card));
                current = &cards.back();
                continue;
            }
            if (!current) continue;
            size_t sp = decl.find(' ');
            if (sp == std::string::npos) continue;
            std::string kind = decl.substr(0, sp);
            std::string rest = trim(decl.substr(sp + 1));
            Condition c;
            if (kind == "Situation") {
                current->situation = rest;
            } else if ((kind == "Is" || kind == "Needs" || kind == "Results") && split_condition(rest, c.key, c.value)) {
                if (kind == "Is") current->is.push_back(c);
                else if (kind == "Needs") current->needs.push_back(c);
                else current->results.push_back(c);
            } else {
                std::cerr << "warning: " << src.string() << ": card " << current->name
                          << ": ignoring decorator '@" << decl << "'\n";
            }
        }
    }
    return cards;
}

std::string check_conditions(const std::vector<Condition>& conditions,
                             const std::map<std::string, std::map<std::string, std::string>>& sit_facts,
                             const std::string& level) {
    for (const auto& c : conditions) {
        bool matched = false;
        std::string found_val;
        bool key_found = false;

        auto lvl_it = sit_facts.find(level);
        if (lvl_it != sit_facts.end()) {
            auto k_it = lvl_it->second.find(c.key);
            if (k_it != lvl_it->second.end()) {
                key_found = true;
                found_val = k_it->second;
                if (k_it->second == c.value) matched = true;
            }
        }

        // Following quanta_glia: @Needs may also be satisfied by a verified @Is fact
        if (!matched && level == "Needs") {
            auto is_it = sit_facts.find("Is");
            if (is_it != sit_facts.end()) {
                auto k_it = is_it->second.find(c.key);
                if (k_it != is_it->second.end()) {
                    key_found = true;
                    found_val = k_it->second;
                    if (k_it->second == c.value) matched = true;
                }
            }
        }

        if (!matched) {
            if (!key_found) return level + " " + c.key + " is not stated in the facts";
            return level + " " + c.key + " is " + found_val + ", needs " + c.value;
        }
    }
    return "";
}

fs::path locate_sdd_dir(const char* argv0) {
    fs::path cwd = fs::current_path();
    if (cwd.filename() == "sdd" && fs::exists(cwd / "cards")) return cwd;
    if (fs::exists(cwd / "tests/sorrel/sdd/cards")) return cwd / "tests/sorrel/sdd";
    std::error_code ec;
    fs::path exe_dir = fs::canonical(argv0, ec).parent_path();
    if (!ec && fs::exists(exe_dir / "cards")) return exe_dir;
    return cwd;
}

} // namespace

int main(int argc, char* argv[]) {
    fs::path sdd_dir = locate_sdd_dir(argv[0]);
    fs::path facts_path = sdd_dir / "facts/environment.facts";
    bool explicit_facts = false;
    bool list_only = false;
    bool write_report = true;
    std::string filter_card;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--list") {
            list_only = true;
        } else if (arg == "--no-report") {
            write_report = false;
        } else if (arg == "--card" && i + 1 < argc) {
            filter_card = argv[++i];
        } else if (arg == "-h" || arg == "--help") {
            std::cout << "Usage: card_runner [facts_file] [--list] [--card <name>] [--no-report]\n";
            return 0;
        } else {
            fs::path candidate(arg);
            if (candidate.is_relative() && !fs::exists(candidate) && fs::exists(sdd_dir / "facts" / candidate)) {
                facts_path = sdd_dir / "facts" / candidate;
            } else {
                facts_path = fs::absolute(candidate);
            }
            explicit_facts = true;
        }
    }

    if (!explicit_facts && !fs::exists(facts_path)) {
        facts_path = sdd_dir / "facts/web_platform.facts";
    }

    std::ofstream report_file;
    fs::path report_path;
    if (write_report && !list_only) {
        fs::path reports_dir = sdd_dir / "reports";
        fs::create_directories(reports_dir);
        auto now = std::chrono::system_clock::now();
        std::time_t tt = std::chrono::system_clock::to_time_t(now);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &tt);
#else
        localtime_r(&tt, &tm);
#endif
        std::ostringstream ts;
        ts << std::put_time(&tm, "%Y%m%d_%H%M%S");
        report_path = reports_dir / ("run_" + ts.str() + ".report");
        report_file.open(report_path);
    }

    auto log = [&](const std::string& msg, bool to_cerr = false) {
        if (to_cerr) std::cerr << msg << "\n";
        else std::cout << msg << "\n";
        if (report_file.is_open()) report_file << msg << "\n";
    };

    log("SORREL card runner");
    log("Facts file: " + facts_path.string());

    if (!fs::exists(facts_path)) {
        log("error: Cannot open facts file: " + facts_path.string(), true);
        return 2;
    }

    SituationFacts facts = FactReader::readSituations(facts_path.string());
    std::vector<LogicalCard> cards = discover_cards(sdd_dir / "cards");

    fs::current_path(sdd_dir);

    int passed = 0, failed = 0, skipped = 0, not_compiled = 0, non_numeric_warnings = 0;

    for (const auto& card : cards) {
        if (!filter_card.empty() && card.name != filter_card) {
            continue;
        }
        if (list_only) {
            std::cout << card.name << "  [" << card.class_name << "]  (situation: " << card.situation << ")\n";
            continue;
        }

        log("Class: [" + card.class_name + "] Card: [" + card.name + "] Situation: [" + card.situation + "]");

        auto sit = facts.find(card.situation);
        if (sit == facts.end()) {
            ++skipped;
            log("  SKIPPED " + card.name + ": situation '" + card.situation + "' not in " + facts_path.filename().string());
            continue;
        }

        std::string why = check_conditions(card.is, sit->second, "Is");
        if (why.empty()) why = check_conditions(card.needs, sit->second, "Needs");
        if (!why.empty()) {
            ++skipped;
            log("  SKIPPED " + card.name + ": " + why);
            continue;
        }

        if (!fs::exists(card.executable)) {
            ++not_compiled;
            log("  NOT COMPILED " + card.name + ": " + card.executable.string() + " does not exist (run make in " + sdd_dir.string() + ")");
            continue;
        }

        std::string cmd = quoteArg(card.executable.string()) + " " + quoteArg(card.name) + " 2>&1";
        auto res = executeCommand(cmd);

        std::map<std::string, std::string> reported;
        std::istringstream lines(res.output);
        std::string line;
        while (std::getline(lines, line)) {
            log("  | " + line);
            std::string key, value;
            if (split_condition(line, key, value)) {
                reported[key] = value;
            }
        }

        std::vector<std::string> problems;
        if (res.exit_code != 0) {
            problems.push_back("exited with status " + std::to_string(res.exit_code));
        }
        if (card.results.empty()) {
            problems.push_back("declares no @Results to verify");
        }
        for (const auto& r : card.results) {
            if (!is_numeric(r.value)) {
                ++non_numeric_warnings;
                log("  WARNING: @Results " + r.key + " == " + r.value + " is non-numeric (SDD requires numeric empirical evidence)");
            }
            auto it = reported.find(r.key);
            if (it == reported.end()) {
                problems.push_back("did not report " + r.key);
            } else if (it->second != r.value) {
                problems.push_back(r.key + " = " + it->second + ", expected " + r.value);
            }
        }

        if (problems.empty()) {
            ++passed;
            log("  OBSERVED_VERIFIED " + card.name);
        } else {
            ++failed;
            std::string msg = "  MISMATCH " + card.name + ":";
            for (const auto& p : problems) msg += " " + p + ";";
            log(msg);
        }
    }

    if (list_only) return 0;

    log("\n--- SDD Summary ---");
    log("cards_verified = " + std::to_string(passed));
    log("cards_failed = " + std::to_string(failed));
    log("cards_skipped = " + std::to_string(skipped));
    log("cards_not_compiled = " + std::to_string(not_compiled));
    log("non_numeric_result_warnings = " + std::to_string(non_numeric_warnings));
    if (!report_path.empty()) {
        log("report_file = " + report_path.string());
    }

    return (failed == 0 && not_compiled == 0) ? 0 : 1;
}
