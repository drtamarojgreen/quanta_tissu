#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "../cpp/util/fact_utils.h"
#include "RestrictionsClass.h"
#include "SystemClass.h"
#include "TissDBClass.h"
#include "TissQLClass.h"
#include "WebPlatformClass.h"

namespace fs = std::filesystem;
using Sorrel::Sdd::Util::FactReader;
using Sorrel::Sdd::Util::trim;

namespace {

// Locate repository root so the runner works from either repo root or tests/sdd/
fs::path find_repo_root() {
    fs::path cur = fs::current_path();
    for (int depth = 0; depth < 4; ++depth) {
        if (fs::exists(cur / "tests/sdd/facts") && fs::exists(cur / "tissdb")) {
            return cur;
        }
        if (!cur.has_parent_path() || cur.parent_path() == cur) break;
        cur = cur.parent_path();
    }
    return fs::current_path();
}

struct BypassReview {
    std::map<std::string, std::string> card_reasons;
    std::vector<std::string> invalid_entries;
    std::string path;

    static BypassReview load(const fs::path& file_path) {
        BypassReview review;
        review.path = file_path.string();
        if (!fs::exists(file_path)) return review;

        std::ifstream in(file_path);
        std::string line;
        int lineno = 0;
        while (std::getline(in, line)) {
            ++lineno;
            std::string t = trim(line);
            if (t.empty() || t[0] == '#') continue;
            size_t eq = t.find('=');
            if (eq == std::string::npos) {
                review.invalid_entries.push_back("line " + std::to_string(lineno) + ": missing '= <reason>'");
                continue;
            }
            std::string card = trim(t.substr(0, eq));
            std::string reason = trim(t.substr(eq + 1));
            if (card.empty() || reason.empty()) {
                review.invalid_entries.push_back("line " + std::to_string(lineno) + ": bypass entry requires both card name and reason");
                continue;
            }
            review.card_reasons[card] = reason;
        }
        return review;
    }
};

} // namespace

int main(int argc, char** argv) {
    fs::path repo_root = find_repo_root();
    fs::current_path(repo_root);

    auto facts = FactReader::readFacts("tests/sdd/facts/environment.facts");
    auto tissdb_facts = FactReader::readFacts("tests/sdd/facts/tissdb.facts");
    auto web_facts = FactReader::readFacts("tests/sdd/facts/web_platform.facts");
    facts.insert(tissdb_facts.begin(), tissdb_facts.end());
    facts.insert(web_facts.begin(), web_facts.end());

    // Review repository bypass exceptions before running any card (modeled on quanta_glia/GliaAppClass.cpp).
    const auto bypass = BypassReview::load("tests/sdd/facts/bypass.facts");
    std::cout << "--- Bypass Review ---" << std::endl;
    std::cout << "bypass_entries = " << bypass.card_reasons.size() << std::endl;
    std::cout << "bypass_invalid_entries = " << bypass.invalid_entries.size() << std::endl;
    if (!bypass.invalid_entries.empty()) {
        for (const auto& problem : bypass.invalid_entries) {
            std::cerr << "Invalid bypass: " << problem << std::endl;
        }
        std::cerr << "Fix " << bypass.path << " before running the SDD tests." << std::endl;
        return 2;
    }

    const std::vector<std::pair<std::string, std::function<int()>>> cards = {
        {"system", [&] { return system_verification(facts); }},
        {"tissdb", [&] { return tissdb_verification(facts); }},
        {"tissql", [&] { return tissql_verification(facts); }},
        {"restrictions", [&] { return restrictions_verification(facts); }},
        {"web_platform", [&] { return web_platform_verification(facts); }},
    };

    if (argc >= 2 && std::string(argv[1]) == "--list") {
        for (const auto& [name, _] : cards) {
            std::cout << name << std::endl;
        }
        return 0;
    }

    int executed = 0;
    int failed = 0;

    auto runCard = [&](const std::string& name, const std::function<int()>& card) {
        auto it = bypass.card_reasons.find(name);
        if (it != bypass.card_reasons.end()) {
            std::cout << "BYPASSED_CARD [" << name << "]: " << it->second << std::endl;
            return;
        }
        std::cout << "\n--- Card: " << name << " ---" << std::endl;
        ++executed;
        int rc = card();
        std::cout << name << "_exit_code = " << rc << std::endl;
        if (rc != 0) ++failed;
    };

    if (argc < 2) {
        for (const auto& [name, card] : cards) {
            runCard(name, card);
        }
    } else {
        const std::string cardName = argv[1];
        bool matched = false;
        for (const auto& [name, card] : cards) {
            if (name == cardName) {
                runCard(name, card);
                matched = true;
                break;
            }
        }
        if (!matched) {
            std::cerr << "Unknown logical card: " << cardName << std::endl;
            return 1;
        }
    }

    std::cout << "\n--- SDD Suite Summary ---" << std::endl;
    std::cout << "cards_executed = " << executed << std::endl;
    std::cout << "cards_failed = " << failed << std::endl;
    return failed == 0 ? 0 : 1;
}
