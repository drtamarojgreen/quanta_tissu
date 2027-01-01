#pragma once

#include <string>
#include <memory>
#include <map>
#include <mutex>
#include <optional>
#include <vector>

#include "collection.h"
#include "transaction_manager.h"
#include "../common/schema.h"

namespace TissDB {
namespace Storage {

class WriteAheadLog; // Forward declaration

// LSMTree acts as the main database interface, managing all collections.
// In this simplified, in-memory version, it holds collections in a map.
// The HTTP server calls it from one thread per connection, so the operations on
// documents, collections and indexes lock the database.
class LSMTree {
public:
    LSMTree(); // Simplified constructor
    LSMTree(const std::string& path);
    ~LSMTree();


    // Collection management
    virtual void create_collection(const std::string& name, const TissDB::Schema& schema, bool is_recovery = false);
    virtual void delete_collection(const std::string& name);
    virtual std::vector<std::string> list_collections() const;

    // Document operations (delegated to specific collection)
    virtual void put(const std::string& collection_name, const std::string& key, const Document& doc, Transactions::TransactionID tid = -1, bool is_recovery = false);
    virtual std::optional<std::shared_ptr<Document>> get(const std::string& collection_name, const std::string& key, Transactions::TransactionID tid = -1);
    virtual std::vector<Document> get_many(const std::string& collection_name, const std::vector<std::string>& keys);
    virtual bool del(const std::string& collection_name, const std::string& key, Transactions::TransactionID tid = -1, bool is_recovery = false);
    virtual std::vector<Document> scan(const std::string& collection_name);
    virtual void create_index(const std::string& collection_name, const std::vector<std::string>& field_names, bool is_unique = false);

    virtual std::vector<std::string> find_by_index(const std::string& collection_name, const std::string& field_name, const std::string& value);
    virtual std::vector<std::string> find_by_index(const std::string& collection_name, const std::vector<std::string>& field_names, const std::vector<std::string>& values);
    virtual std::vector<std::string> find_by_index(const std::string& collection_name, const std::vector<std::string>& field_names, const std::vector<Value>& values);

    // Transaction management
    Transactions::TransactionID begin_transaction();
    bool commit_transaction(Transactions::TransactionID transaction_id);
    bool rollback_transaction(Transactions::TransactionID transaction_id);

    // Helper to get a collection, throws if not found
    Collection& get_collection(const std::string& name);
    const Collection& get_collection(const std::string& name) const;
    const std::string& get_path() const;

    bool has_index(const std::string& collection_name, const std::vector<std::string>& field_names);
    std::vector<std::vector<std::string>> get_available_indexes(const std::string& collection_name) const;
    void shutdown();

private:
    void load_collections();
    void save_collections();
    void recover();
    // Removes a collection from memory and disk without logging (used by
    // delete_collection after it logs, and by WAL replay).
    void drop_collection(const std::string& name, bool is_recovery);

    // Guards collections_ and the order of the entries in wal_. Recursive, because checking a
    // foreign key in Collection::put looks up an index of another collection. Never held while
    // calling transaction_manager_, which has its own lock and calls put() and del().
    mutable std::recursive_mutex mutex_;
    std::map<std::string, std::unique_ptr<Collection>> collections_;
    std::string path_;
    Transactions::TransactionManager transaction_manager_;
    std::unique_ptr<WriteAheadLog> wal_;
};

} // namespace Storage
} // namespace TissDB
