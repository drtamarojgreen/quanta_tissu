#include "TissDBClass.h"
#include "storage/lsm_tree.h"
#include <filesystem>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

namespace {

TissDB::Document make_sdd_doc(const std::string& id, const std::string& name, double price) {
    TissDB::Document d;
    d.id = id;
    d.elements.push_back({"name", name});
    d.elements.push_back({"price", price});
    return d;
}

} // namespace

// @Card: tissdb_storage_empirical_verification
// TOOLS: g++, tissdb/storage
// PARAMETERS: tissdb.facts
// RESULTS: tissdb_crud_row_count == 3, tissdb_index_hits == 1, tissdb_recovery_row_count == 2, tissdb_storage_score == 100
int tissdb_verification(const std::map<std::string, std::string>& facts) {
    fs::path temp_dir = fs::temp_directory_path() / "quanta_tissu_sdd_tissdb";
    fs::remove_all(temp_dir);

    int expected_crud = facts.count("tissdb_expected_crud_rows") ? std::stoi(facts.at("tissdb_expected_crud_rows")) : 3;
    int expected_hits = facts.count("tissdb_expected_index_hits") ? std::stoi(facts.at("tissdb_expected_index_hits")) : 1;
    int expected_rec = facts.count("tissdb_expected_recovery_rows") ? std::stoi(facts.at("tissdb_expected_recovery_rows")) : 2;

    size_t crud_rows = 0;
    size_t index_hits = 0;
    size_t recovered_rows = 0;

    {
        TissDB::Storage::LSMTree db(temp_dir.string());
        db.create_collection("items", TissDB::Schema{});
        db.create_index("items", {"name"});
        db.put("items", "i1", make_sdd_doc("i1", "Alpha", 10.0));
        db.put("items", "i2", make_sdd_doc("i2", "Beta", 20.0));
        db.put("items", "i3", make_sdd_doc("i3", "Gamma", 30.0));

        crud_rows = db.scan("items").size();
        index_hits = db.find_by_index("items", std::vector<std::string>{"name"}, std::vector<std::string>{"Beta"}).size();

        db.del("items", "i2");
        db.shutdown();
    }

    {
        TissDB::Storage::LSMTree reopened(temp_dir.string());
        recovered_rows = reopened.scan("items").size();
        reopened.shutdown();
    }

    fs::remove_all(temp_dir);

    bool ok = (static_cast<int>(crud_rows) == expected_crud) &&
              (static_cast<int>(index_hits) == expected_hits) &&
              (static_cast<int>(recovered_rows) == expected_rec);

    std::cout << "tissdb_crud_row_count = " << crud_rows << std::endl;
    std::cout << "tissdb_index_hits = " << index_hits << std::endl;
    std::cout << "tissdb_recovery_row_count = " << recovered_rows << std::endl;
    std::cout << "tissdb_storage_score = " << (ok ? 100 : 0) << std::endl;
    return ok ? 0 : 1;
}
