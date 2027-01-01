#include "lsm_tree.h"
#include "../common/log.h"
#include "../common/serialization.h"
#include "../crypto/kms.h"
#include <stdexcept>
#include <filesystem>
#include <functional>
#include <set>
#include "wal.h" // For LogEntry, LogEntryType
#include "../query/executor_common.h" // For value_to_string

namespace TissDB {
namespace Storage {

namespace {
// This is a placeholder for a proper dependency injection mechanism.
TissDB::Crypto::KeyManagementSystem& get_kms_instance() {
    static TissDB::Crypto::Key master_key = {
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
        0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10
    };
    static TissDB::Crypto::KeyManagementSystem instance(master_key);
    return instance;
}
} // anonymous namespace

LSMTree::LSMTree(const std::string& path) : path_(path), transaction_manager_(*this) {
    std::filesystem::path db_path(path_);
    if (!std::filesystem::exists(db_path)) {
        std::filesystem::create_directories(db_path);
    }

    std::string wal_path = (db_path / "wal.log").string();
    wal_ = std::make_unique<WriteAheadLog>(wal_path);

    LOG_INFO("Database opened at: " + path_ + ". Starting recovery.");
    recover();
    LOG_INFO("Recovery complete.");
    LOG_INFO("Loading collections and indexes...");
    load_collections();
    LOG_INFO("Collection loading complete.");
}

void LSMTree::recover() {
    auto log_entries = wal_->recover();
    std::set<Transactions::TransactionID> aborted_tids;

    for (const auto& entry : log_entries) {
        if (entry.type == LogEntryType::TXN_ABORT) {
            aborted_tids.insert(entry.transaction_id);
        }
    }

    // Replay is deterministic: an entry that fails here also failed when it was
    // first applied (e.g. a write to a collection that did not exist, or one that
    // violated a unique or foreign-key constraint after being logged), so it never
    // changed the database. Skipping it reproduces the state the server had,
    // instead of refusing to start.
    size_t skipped = 0;
    auto replay = [&](const LogEntry& entry, const std::function<void()>& apply) {
        try {
            apply();
        } catch (const std::exception& e) {
            ++skipped;
            LOG_WARNING("Recovery: skipping WAL entry for collection '" + entry.collection_name +
                        "' (key '" + entry.document_id + "') that cannot be applied: " + e.what());
        }
    };

    for (const auto& entry : log_entries) {
        switch (entry.type) {
            case LogEntryType::PUT:
                replay(entry, [&] { put(entry.collection_name, entry.document_id, entry.doc, -1, true); });
                break;
            case LogEntryType::DELETE:
                replay(entry, [&] { del(entry.collection_name, entry.document_id, -1, true); });
                break;
            case LogEntryType::CREATE_COLLECTION:
                if (!collections_.count(entry.collection_name)) {
                    replay(entry, [&] { create_collection(entry.collection_name, {}, true); });
                } else {
                    LOG_WARNING("Recovery: Attempted to re-create collection '" + entry.collection_name + "' which already exists. Skipping.");
                }
                break;
            case LogEntryType::DELETE_COLLECTION:
                replay(entry, [&] { drop_collection(entry.collection_name, true); });
                break;
            case LogEntryType::TXN_COMMIT:
                if (aborted_tids.find(entry.transaction_id) == aborted_tids.end()) {
                    for (const auto& op : entry.operations) {
                        LogEntry op_entry;
                        op_entry.collection_name = op.collection_name;
                        op_entry.document_id = op.key;
                        if (op.type == Transactions::OperationType::PUT) {
                            replay(op_entry, [&] { put(op.collection_name, op.key, op.doc, -1, true); });
                        } else if (op.type == Transactions::OperationType::DELETE) {
                            replay(op_entry, [&] { del(op.collection_name, op.key, -1, true); });
                        }
                    }
                }
                break;
            default:
                break;
        }
    }
    for (auto& pair : collections_) {
        pair.second->set_enforce_unique(true);
    }
    if (skipped > 0) {
        LOG_WARNING("Recovery: skipped " + std::to_string(skipped) + " WAL entr" +
                    (skipped == 1 ? "y" : "ies") + " that could not be applied.");
    }
}

LSMTree::~LSMTree() {}

LSMTree::LSMTree() : LSMTree(".") {
    // Delegating constructor
}

std::vector<std::string> LSMTree::find_by_index(const std::string& collection_name, const std::string& field_name, const std::string& value) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    try {
        const Collection& collection = get_collection(collection_name);
        return collection.find_by_index({field_name}, {value});
    } catch (const std::runtime_error& e) {
        return {};
    }
}

std::vector<std::string> LSMTree::find_by_index(const std::string& collection_name, const std::vector<std::string>& field_names, const std::vector<std::string>& values) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    try {
        const Collection& collection = get_collection(collection_name);
        return collection.find_by_index(field_names, values);
    } catch (const std::runtime_error& e) {
        return {};
    }
}

void LSMTree::create_collection(const std::string& name, const TissDB::Schema& schema, bool is_recovery) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (collections_.count(name)) {
        LOG_ERROR("Attempted to create collection that already exists: " + name);
        throw std::runtime_error("Collection already exists: " + name);
    }

    if (!is_recovery) {
        LogEntry entry;
        entry.type = LogEntryType::CREATE_COLLECTION;
        entry.collection_name = name;
        wal_->append(entry);
    }

    LOG_INFO("Creating collection: " + name);
    std::filesystem::path db_path(path_);
    std::string collection_path = (db_path / name).string();
    if (!std::filesystem::exists(collection_path)) {
        std::filesystem::create_directories(collection_path);
    }
    auto collection = std::make_unique<Collection>(this, collection_path);
    collection->set_schema(schema);
    if (is_recovery) {
        collection->set_enforce_unique(false);  // re-enabled at the end of recover()
    }
    collections_[name] = std::move(collection);
}

void LSMTree::delete_collection(const std::string& name) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!collections_.count(name)) {
        LOG_ERROR("Attempted to delete collection that does not exist: " + name);
        throw std::runtime_error("Collection does not exist: " + name);
    }

    LOG_INFO("Shredding encryption key for collection: " + name);
    get_kms_instance().delete_dek(name);

    LogEntry entry;
    entry.type = LogEntryType::DELETE_COLLECTION;
    entry.collection_name = name;
    wal_->append(entry);

    drop_collection(name, false);
}

void LSMTree::drop_collection(const std::string& name, bool is_recovery) {
    if (!collections_.count(name)) {
        if (is_recovery) {
            throw std::runtime_error("Collection does not exist: " + name);
        }
        return;
    }
    LOG_INFO(std::string(is_recovery ? "Recovery: deleting collection: " : "Deleting collection: ") + name);
    collections_.erase(name);

    // Remove the directory too, otherwise load_collections() would bring an
    // empty copy of the collection back on the next start.
    try {
        std::filesystem::path db_path(path_);
        std::string collection_path = (db_path / name).string();
        if (std::filesystem::exists(collection_path)) {
            std::filesystem::remove_all(collection_path);
            LOG_INFO("Removed collection data directory: " + collection_path);
        }
    } catch (const std::filesystem::filesystem_error& e) {
        LOG_ERROR("Error deleting collection directory: " + std::string(e.what()));
    }
}

std::vector<std::string> LSMTree::list_collections() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::vector<std::string> names;
    for (const auto& pair : collections_) {
        names.push_back(pair.first);
    }
    return names;
}

void LSMTree::put(const std::string& collection_name, const std::string& key, const Document& doc, Transactions::TransactionID tid, bool is_recovery) {
    std::unique_lock<std::recursive_mutex> lock(mutex_);
    Collection& collection = get_collection(collection_name);  // throws for a missing collection
    if (tid != -1) {
        lock.unlock();
        transaction_manager_.add_put_operation(tid, collection_name, key, doc);
        return;
    }
    if (is_recovery) {
        collection.put(key, doc);
        return;
    }

    // Apply first, then log. Collections live in memory, so this is as durable as
    // logging first (the caller is told about success only after both steps), and
    // a write rejected by a constraint (primary, foreign or unique key) is never
    // logged, so a restart cannot replay a write that did not happen.
    std::optional<std::shared_ptr<Document>> previous = collection.get(key);
    collection.put(key, doc);

    LogEntry entry;
    entry.type = LogEntryType::PUT;
    entry.collection_name = collection_name;
    entry.document_id = key;
    entry.doc = doc;
    try {
        wal_->append(entry);
    } catch (...) {
        // Not durable: undo the in-memory change so memory matches the log.
        if (previous && *previous) {
            collection.put(key, **previous);
        } else {
            collection.del(key);
        }
        throw;
    }
}

std::optional<std::shared_ptr<Document>> LSMTree::get(const std::string& collection_name, const std::string& key, Transactions::TransactionID tid) {
    if (tid != -1) {
        const auto* transaction = transaction_manager_.get_transaction(tid);
        if (transaction) {
            const auto& operations = transaction->get_operations();
            for (auto it = operations.rbegin(); it != operations.rend(); ++it) {
                if (it->collection_name == collection_name && it->key == key) {
                    if (it->type == Transactions::OperationType::PUT) {
                        return std::make_shared<Document>(it->doc);
                    }
                    if (it->type == Transactions::OperationType::DELETE) {
                        return nullptr; // Tombstone
                    }
                }
            }
        }
    }

    std::lock_guard<std::recursive_mutex> lock(mutex_);
    try {
        Collection& collection = get_collection(collection_name);
        return collection.get(key);
    } catch (const std::runtime_error& e) {
        return std::nullopt;
    }
}

std::vector<Document> LSMTree::get_many(const std::string& collection_name, const std::vector<std::string>& keys) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::vector<Document> result_docs;
    try {
        Collection& collection = get_collection(collection_name);
        for (const auto& key : keys) {
            auto doc_opt = collection.get(key);
            if (doc_opt && *doc_opt) {
                result_docs.push_back(**doc_opt);
            }
        }
    } catch (const std::runtime_error& e) {
        LOG_WARNING("LSMTree::get_many failed for collection '" + collection_name + "': " + e.what());
    }
    return result_docs;
}

bool LSMTree::del(const std::string& collection_name, const std::string& key, Transactions::TransactionID tid, bool is_recovery) {
    std::unique_lock<std::recursive_mutex> lock(mutex_);
    auto it = collections_.find(collection_name);
    if (it == collections_.end()) {
        if (is_recovery) {
            throw std::runtime_error("Collection not found: " + collection_name);
        }
        return false;  // nothing to delete; do not log it
    }
    Collection& collection = *it->second;
    if (tid != -1) {
        lock.unlock();
        transaction_manager_.add_delete_operation(tid, collection_name, key);
        return true;
    }
    if (is_recovery) {
        return collection.del(key);
    }

    // Same order as put(): apply, then log only deletes that happened.
    std::optional<std::shared_ptr<Document>> previous = collection.get(key);
    if (!collection.del(key)) {
        return false;
    }
    LogEntry entry;
    entry.type = LogEntryType::DELETE;
    entry.collection_name = collection_name;
    entry.document_id = key;
    try {
        wal_->append(entry);
    } catch (...) {
        if (previous && *previous) {
            collection.put(key, **previous);
        }
        throw;
    }
    return true;
}

std::vector<Document> LSMTree::scan(const std::string& collection_name) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    try {
        Collection& collection = get_collection(collection_name);
        return collection.scan();
    } catch (const std::runtime_error& e) {
        return {};
    }
}

Collection& LSMTree::get_collection(const std::string& name) {
    auto it = collections_.find(name);
    if (it == collections_.end()) {
        throw std::runtime_error("Collection not found: " + name);
    }
    return *it->second;
}

const std::string& LSMTree::get_path() const {
    return path_;
}

const Collection& LSMTree::get_collection(const std::string& name) const {
    auto it = collections_.find(name);
    if (it == collections_.end()) {
        throw std::runtime_error("Collection not found: " + name);
    }
    return *it->second;
}

void LSMTree::create_index(const std::string& collection_name, const std::vector<std::string>& field_names, bool is_unique) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    try {
        Collection& collection = get_collection(collection_name);
        collection.create_index(field_names, is_unique);
    } catch (const std::runtime_error& e) {
        LOG_ERROR("Error creating index: " + std::string(e.what()));
        throw;
    }
}

std::vector<std::string> LSMTree::find_by_index(const std::string& collection_name, const std::vector<std::string>& field_names, const std::vector<Value>& values) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    try {
        const Collection& collection = get_collection(collection_name);
        std::vector<std::string> string_values;
        for(const auto& v : values) {
            string_values.push_back(TissDB::Query::value_to_string(v));
        }
        return collection.find_by_index(field_names, string_values);
    } catch (const std::runtime_error& e) {
        return {};
    }
}

Transactions::TransactionID LSMTree::begin_transaction() {
    return transaction_manager_.begin_transaction();
}

bool LSMTree::commit_transaction(Transactions::TransactionID transaction_id) {
    return transaction_manager_.commit_transaction(transaction_id);
}

bool LSMTree::rollback_transaction(Transactions::TransactionID transaction_id) {
    return transaction_manager_.rollback_transaction(transaction_id);
}

bool LSMTree::has_index(const std::string& collection_name, const std::vector<std::string>& field_names) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    try {
        const Collection& collection = get_collection(collection_name);
        return collection.has_index(field_names);
    } catch (const std::runtime_error& e) {
        return false;
    }
}

std::vector<std::vector<std::string>> LSMTree::get_available_indexes(const std::string& collection_name) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    try {
        const Collection& collection = get_collection(collection_name);
        return collection.get_available_indexes();
    } catch (const std::runtime_error& e) {
        return {};
    }
}

void LSMTree::shutdown() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    LOG_INFO("Shutting down database at: " + path_);
    save_collections();
    if (wal_) {
        wal_->shutdown();
    }
    LOG_INFO("Database shutdown complete.");
}

void LSMTree::load_collections() {
    namespace fs = std::filesystem;
    if (!fs::exists(path_) || !fs::is_directory(path_)) {
        return;
    }
    for (const auto& entry : fs::directory_iterator(path_)) {
        if (entry.is_directory()) {
            std::string collection_name = entry.path().filename().string();
            if (collections_.find(collection_name) == collections_.end()) {
                LOG_INFO("Discovered and loading collection: " + collection_name);
                std::string collection_path = entry.path().string();
                collections_[collection_name] = std::make_unique<Collection>(collection_path, this);
            }
        }
    }
}

void LSMTree::save_collections() {
    LOG_INFO("Saving all collection indexes...");
    for (auto const& [name, collection] : collections_) {
        collection->save_indexes();
    }
    LOG_INFO("Finished saving all collection indexes.");
}

} // namespace Storage
} // namespace TissDB
