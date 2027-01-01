#include "test_framework.h"
#include "../../tissdb/storage/native_b_tree.h"
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include "../../tissdb/storage/lsm_tree.h"

TEST_CASE(NativeBTreeInsertAndFind) {
    TissDB::Storage::BTree<std::string, std::string> btree;

    btree.insert("key1", "doc1");
    btree.insert("key2", "doc2");
    btree.insert("key3", "doc3");

    auto result1 = btree.find("key1");
    ASSERT_TRUE(result1.has_value());
    ASSERT_EQ("doc1", result1.value());

    auto result2 = btree.find("key2");
    ASSERT_TRUE(result2.has_value());
    ASSERT_EQ("doc2", result2.value());

    auto result3 = btree.find("key3");
    ASSERT_TRUE(result3.has_value());
    ASSERT_EQ("doc3", result3.value());

    auto result4 = btree.find("non_existent");
    ASSERT_FALSE(result4.has_value());
}

TEST_CASE(NativeBTreeRemove) {
    TissDB::Storage::BTree<std::string, std::string> btree;

    btree.insert("key1", "doc1");
    btree.insert("key2", "doc2");
    btree.insert("key3", "doc3");

    auto result1 = btree.find("key2");
    ASSERT_TRUE(result1.has_value());

    btree.erase("key2");
    auto result2 = btree.find("key2");
    ASSERT_FALSE(result2.has_value());

    auto result3 = btree.find("key1");
    ASSERT_TRUE(result3.has_value());
    auto result4 = btree.find("key3");
    ASSERT_TRUE(result4.has_value());

    // Remove non-existent key
    btree.erase("non_existent");
    auto result5 = btree.find("key1");
    ASSERT_TRUE(result5.has_value());
}

TEST_CASE(NativeBTreeSerialization) {
    std::string file_path = "test_native_b_tree.bin";
    if (std::filesystem::exists(file_path)) {
        std::filesystem::remove(file_path);
    }

    // Create and serialize a B-Tree
    {
        TissDB::Storage::BTree<std::string, std::string> btree;
        btree.insert("apple", "doc_apple");
        btree.insert("banana", "doc_banana");
        btree.insert("cherry", "doc_cherry");

        std::ofstream ofs(file_path, std::ios::binary);
        btree.dump(ofs);
    }

    // Deserialize and verify
    {
        TissDB::Storage::BTree<std::string, std::string> btree;
        std::ifstream ifs(file_path, std::ios::binary);
        btree.load(ifs);

        auto result1 = btree.find("apple");
        ASSERT_TRUE(result1.has_value());
        ASSERT_EQ("doc_apple", result1.value());

        auto result2 = btree.find("banana");
        ASSERT_TRUE(result2.has_value());
        ASSERT_EQ("doc_banana", result2.value());

        auto result3 = btree.find("cherry");
        ASSERT_TRUE(result3.has_value());
        ASSERT_EQ("doc_cherry", result3.value());

        auto result4 = btree.find("grape");
        ASSERT_FALSE(result4.has_value());
    }

    std::filesystem::remove(file_path);
}

// Against std::map, with trees of several levels.
namespace native_b_tree_test {

template <typename Key, typename MakeKey>
void compare_with_map(unsigned seed, int distinct_keys, int steps, MakeKey make_key) {
    std::mt19937 rng(seed);
    TissDB::Storage::BTree<Key, std::string> tree;
    std::map<Key, std::string> model;
    auto check_all = [&](TissDB::Storage::BTree<Key, std::string>& t) {
        std::vector<std::pair<Key, std::string>> entries;
        t.foreach([&](const Key& k, const std::string& v) { entries.push_back({k, v}); });
        ASSERT_TRUE((entries == std::vector<std::pair<Key, std::string>>(model.begin(), model.end())));
        for (int i = 0; i < distinct_keys; ++i) {
            const Key key = make_key(i);
            const auto found = t.find(key);
            const auto expected = model.find(key);
            ASSERT_EQ(expected != model.end(), found.has_value());
            if (found) ASSERT_EQ(expected->second, *found);
        }
        Key from = make_key(static_cast<int>(rng() % distinct_keys)), to = make_key(static_cast<int>(rng() % distinct_keys));
        if (to < from) std::swap(from, to);
        ASSERT_TRUE((t.find_range(from, to) ==
                     std::vector<std::pair<Key, std::string>>(model.lower_bound(from), model.upper_bound(to))));
    };
    for (int phase = 0; phase < 4; ++phase) { // grows, shrinks, grows, is emptied
        for (int i = 0; i < steps; ++i) {
            const Key key = make_key(static_cast<int>(rng() % distinct_keys));
            const bool erase = phase == 3 || rng() % 10 < (phase == 1 ? 8u : 2u);
            if (erase) {
                tree.erase(key);
                model.erase(key);
            } else {
                const std::string value = "value " + std::to_string(rng());
                tree.insert(key, value); // replaces an existing one
                model[key] = value;
            }
        }
        check_all(tree);
        std::stringstream stored(std::ios::in | std::ios::out | std::ios::binary);
        tree.dump(stored);
        TissDB::Storage::BTree<Key, std::string> loaded;
        loaded.load(stored);
        check_all(loaded);
    }
    for (int i = 0; i < distinct_keys; ++i) {
        tree.erase(make_key(i));
        model.erase(make_key(i));
    }
    check_all(tree);
}

} // namespace native_b_tree_test

TEST_CASE(NativeBTreeWithManyKeys) {
    for (bool forward : {true, false}) {
        TissDB::Storage::BTree<std::string, std::string> tree;
        const int count = 20000;
        for (int i = 0; i < count; ++i) {
            const int k = forward ? i : count - 1 - i;
            tree.insert("key" + std::to_string(100000 + k), "value" + std::to_string(k));
        }
        for (int k = 0; k < count; ++k) {
            const auto found = tree.find("key" + std::to_string(100000 + k));
            ASSERT_TRUE(found.has_value());
            ASSERT_EQ("value" + std::to_string(k), *found);
        }
    }
}

TEST_CASE(NativeBTreeBehavesLikeAMap) {
    using namespace native_b_tree_test;
    for (unsigned seed = 1; seed <= 5; ++seed) {
        for (int keys : {15, 60, 250, 5000}) {
            compare_with_map<std::string>(seed, keys, keys * 4, [](int i) { return "k" + std::to_string(i); });
            compare_with_map<int64_t>(seed, keys, keys * 4, [](int i) { return static_cast<int64_t>(i) - 100; });
        }
    }
}

TEST_CASE(IndexFollowsManyDocuments) {
    const std::string dir = "index_many_documents_test";
    std::filesystem::remove_all(dir);
    std::mt19937 rng(11);
    std::map<std::string, std::string> model; // document -> name
    auto check = [&](TissDB::Storage::LSMTree& db) {
        std::map<std::string, std::vector<std::string>> by_name;
        for (const auto& [id, name] : model) by_name[name].push_back(id);
        for (int i = 0; i < 900; ++i) {
            const std::string name = "name" + std::to_string(i);
            auto ids = db.find_by_index("people", "name", name);
            std::sort(ids.begin(), ids.end());
            ASSERT_TRUE(ids == by_name[name]);
        }
    };
    {
        TissDB::Storage::LSMTree db(dir);
        db.create_collection("people", TissDB::Schema{});
        db.create_index("people", {"name"});
        for (int i = 0; i < 6000; ++i) { // new, renamed and deleted documents; several share a name
            const std::string id = "d" + std::to_string(rng() % 1500);
            if (rng() % 3 == 0) {
                ASSERT_EQ(model.erase(id) == 1, db.del("people", id));
                continue;
            }
            model[id] = "name" + std::to_string(rng() % 900);
            db.put("people", id, TissDB::Document{id, {{"name", model[id]}}});
        }
        check(db);
        db.shutdown();
    }
    {
        TissDB::Storage::LSMTree db(dir); // the index is built again from the documents
        check(db);
        for (const auto& entry : std::map<std::string, std::string>(model)) {
            db.del("people", entry.first);
            model.erase(entry.first);
        }
        check(db);
    }
    std::filesystem::remove_all(dir);
}
