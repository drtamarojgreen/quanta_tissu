#pragma once

#include <cstddef>
#include <string>
#include <map>
#include <optional>
#include <memory>
#include <vector>

#include "../common/document.h"
#include "../common/schema.h"
#include "indexer.h"
#include "memtable.h"

namespace TissDB {
namespace Storage {

class LSMTree; // Forward declaration

// A Collection is an in-memory sorted data structure that holds all documents for a single collection.
// It is managed by the Database class.
class Collection : public Memtable {
public:
    Collection(LSMTree* parent_db, const std::string& path = "");
    Collection(const std::string& path, LSMTree* parent_db);

    // Inserts or updates a document in the collection.
    void put(const std::string& key, const Document& doc);

    // Marks a document as deleted by writing a "tombstone".
    // Returns true if the key existed, false otherwise.
    bool del(const std::string& key);

    // Retrieves a document from the collection.
    // Returns a pointer to the document if found.
    // Returns `std::nullopt` if the key is not found.
    // Returns a `nullptr` inside the optional if the key was deleted (tombstone).
    std::optional<std::shared_ptr<Document>> get(const std::string& key);

    // Returns all key-value pairs, sorted by key.
    // This is used when flushing the collection to an SSTable on disk.
    const std::map<std::string, std::shared_ptr<Document>>& get_all() const;

    // Clears all data from the collection.
    void clear();

    // Returns the approximate size of the collection in bytes.
    size_t approximate_size() const;

    // Scans all documents in the collection.
    std::vector<Document> scan() const;

    void set_schema(const TissDB::Schema& schema);
    void create_index(const std::vector<std::string>& field_names, bool is_unique = false);

    void save_indexes();
    // See Indexer::set_enforce_unique (used while replaying the write-ahead log).
    void set_enforce_unique(bool enforce);
    void load_indexes();

    // Indexer Wrappers
    bool has_index(const std::vector<std::string>& field_names) const;
    std::vector<std::vector<std::string>> get_available_indexes() const;
    std::vector<std::string> find_by_index(const std::vector<std::string>& field_names, const std::vector<std::string>& values) const;

private:
    std::string name_;
    TissDB::Schema schema_;
    LSMTree* parent_db_; // Pointer to the parent database
    std::unique_ptr<Indexer> indexer_;
    std::string path_;
};

} // namespace Storage
} // namespace TissDB
