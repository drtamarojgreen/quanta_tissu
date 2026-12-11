// card_runner: discovers SDD verification cards, selects the ones whose
// preconditions hold in the current environment, runs them and checks their
// results.
//
//   ./card_runner [facts_file] [--list]
//
// Cards are C++ programs in cards/*.cpp. Each card is declared by decorator
// comments at the top of its source file:
//
//   // @Card: verify_something        starts a card (a file may declare several)
//   // @Situation Default             facts block to evaluate (default: Default)
//   // @Is api_available == true      precondition; all @Is lines must hold
//   // @Needs node == installed       requirement; all @Needs lines must hold
//   // @Results state_saved == true   expected "key = value" output; all must appear
//
// The facts file has "Situation: <name>" blocks of "<Is|Needs> <key> = <value>"
// lines. A card is run with its name as argv[1] and the sdd directory as working
// directory. It passes when it exits with status 0 and prints every @Results
// pair. Cards whose situation or preconditions do not match are reported as
// skipped. The exit status is non-zero if any card failed or is not compiled
// (run `make` in this directory to compile them).

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include <sys/wait.h>

namespace fs = std::filesystem;

namespace {

std::string trim(const std::string& s) {
    auto start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    auto end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

// Splits "key == value" or "key = value".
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

struct Card {
    std::string name;
    fs::path source;
    fs::path executable;
    std::string situation = "Default";
    std::vector<Condition> is;
    std::vector<Condition> needs;
    std::vector<Condition> results;
};

// facts[situation][level][key] = value
using Facts = std::map<std::string, std::map<std::string, std::map<std::string, std::string>>>;

Facts read_facts(const fs::path& path) {
    Facts facts;
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("Cannot open facts file: " + path.string());
    }
    std::string situation = "Default";
    std::string line;
    int lineno = 0;
    while (std::getline(in, line)) {
        ++lineno;
        std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;
        if (t.rfind("Situation:", 0) == 0) {
            situation = trim(t.substr(10));
            facts[situation];
            continue;
        }
        size_t sp = t.find(' ');
        std::string key, value;
        if (sp == std::string::npos || !split_condition(t.substr(sp + 1), key, value)) {
            std::cerr << "warning: " << path.string() << ":" << lineno << ": ignoring malformed fact: " << t << "\n";
            continue;
        }
        facts[situation][t.substr(0, sp)][key] = value;
    }
    return facts;
}

std::vector<Card> discover_cards(const fs::path& cards_dir) {
    std::vector<Card> cards;
    std::vector<fs::path> sources;
    for (const auto& entry : fs::directory_iterator(cards_dir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".cpp") sources.push_back(entry.path());
    }
    std::sort(sources.begin(), sources.end());
    for (const auto& src : sources) {
        std::ifstream in(src);
        std::string line;
        Card* current = nullptr;
        while (std::getline(in, line)) {
            std::string t = trim(line);
            if (t.rfind("// @", 0) != 0) continue;
            std::string decl = t.substr(4);
            if (decl.rfind("Card:", 0) == 0) {
                Card card;
                card.name = trim(decl.substr(5));
                card.source = src;
                card.executable = src.parent_path() / src.stem();
                cards.push_back(card);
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
                (kind == "Is" ? current->is : kind == "Needs" ? current->needs : current->results).push_back(c);
            } else {
                std::cerr << "warning: " << src.string() << ": card " << current->name
                          << ": ignoring decorator '@" << decl << "'\n";
            }
        }
    }
    return cards;
}

// Returns an empty string if every condition holds, otherwise why not.
std::string unmet(const std::vector<Condition>& conditions,
                  const std::map<std::string, std::string>& facts, const std::string& level) {
    for (const auto& c : conditions) {
        auto it = facts.find(c.key);
        if (it == facts.end()) return level + " " + c.key + " is not stated in the facts";
        if (it->second != c.value) return level + " " + c.key + " is " + it->second + ", needs " + c.value;
    }
    return "";
}

std::pair<int, std::string> run_command(const std::string& cmd) {
    std::array<char, 256> buffer{};
    std::string output;
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return {-1, ""};
    while (fgets(buffer.data(), buffer.size(), pipe) != nullptr) output += buffer.data();
    int status = pclose(pipe);
    int exit_code = (status != -1 && WIFEXITED(status)) ? WEXITSTATUS(status) : -1;
    return {exit_code, output};
}

std::string shell_quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out + "'";
}

}  // namespace

int main(int argc, char* argv[]) {
    fs::path sdd_dir = fs::current_path();
    if (sdd_dir.filename() != "sdd") sdd_dir = sdd_dir / "tests/sorrel/sdd";
    fs::path facts_path = sdd_dir / "facts/web_platform.facts";
    bool list_only = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--list") list_only = true;
        else if (arg == "-h" || arg == "--help") {
            std::cout << "Usage: card_runner [facts_file] [--list]\n";
            return 0;
        } else facts_path = fs::absolute(arg);
    }

    Facts facts;
    std::vector<Card> cards;
    try {
        facts = read_facts(facts_path);
        cards = discover_cards(sdd_dir / "cards");
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 2;
    }

    // Cards use paths relative to the sdd directory.
    fs::current_path(sdd_dir);

    int passed = 0, failed = 0, skipped = 0, not_compiled = 0;
    for (const auto& card : cards) {
        if (list_only) {
            std::cout << card.name << "  (" << card.source.filename().string() << ", situation "
                      << card.situation << ")\n";
            continue;
        }
        if (!fs::exists(card.executable)) {
            ++not_compiled;
            std::cout << "NOT COMPILED " << card.name << ": " << card.executable.string()
                      << " does not exist (run make in " << sdd_dir.string() << ")\n";
            continue;
        }
        auto sit = facts.find(card.situation);
        if (sit == facts.end()) {
            ++skipped;
            std::cout << "SKIPPED " << card.name << ": situation '" << card.situation
                      << "' is not in " << facts_path.filename().string() << "\n";
            continue;
        }
        std::string why = unmet(card.is, sit->second["Is"], "Is");
        if (why.empty()) why = unmet(card.needs, sit->second["Needs"], "Needs");
        if (!why.empty()) {
            ++skipped;
            std::cout << "SKIPPED " << card.name << ": " << why << "\n";
            continue;
        }

        std::cout << "Executing Card: " << card.name << std::endl;
        auto [exit_code, output] = run_command(shell_quote(card.executable.string()) + " " +
                                               shell_quote(card.name) + " 2>&1");
        std::map<std::string, std::string> reported;
        std::istringstream lines(output);
        std::string line;
        while (std::getline(lines, line)) {
            std::cout << "  | " << line << "\n";
            std::string key, value;
            if (split_condition(line, key, value)) reported[key] = value;
        }
        std::vector<std::string> problems;
        if (exit_code != 0) problems.push_back("exited with status " + std::to_string(exit_code));
        for (const auto& r : card.results) {
            auto it = reported.find(r.key);
            if (it == reported.end()) problems.push_back("did not report " + r.key);
            else if (it->second != r.value) problems.push_back(r.key + " = " + it->second + ", expected " + r.value);
        }
        if (card.results.empty()) problems.push_back("declares no @Results to verify");
        if (problems.empty()) {
            ++passed;
            std::cout << "PASSED " << card.name << "\n";
        } else {
            ++failed;
            std::cout << "FAILED " << card.name << ":";
            for (const auto& p : problems) std::cout << " " << p << ";";
            std::cout << "\n";
        }
    }

    if (list_only) return 0;
    std::cout << "\n--- SDD Summary ---\n"
              << "Passed: " << passed << "\nFailed: " << failed << "\nSkipped (preconditions not met): "
              << skipped << "\nNot compiled: " << not_compiled << std::endl;
    return (failed == 0 && not_compiled == 0) ? 0 : 1;
}
