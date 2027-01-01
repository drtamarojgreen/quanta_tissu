#include "native_b_tree.h"
#include <iterator> // For std::make_move_iterator

namespace TissDB {
namespace Storage {

// BTreeNode Implementation
template<typename Key, typename Value, int Order>
BTree<Key, Value, Order>::BTreeNode::BTreeNode(bool leaf) : is_leaf(leaf) {}

template<typename Key, typename Value, int Order>
BTree<Key, Value, Order>::BTreeNode::~BTreeNode() {}

// BTree Implementation
template<typename Key, typename Value, int Order>
BTree<Key, Value, Order>::BTree() {
    root_ = std::make_unique<BTreeNode>(true);
}

template<typename Key, typename Value, int Order>
BTree<Key, Value, Order>::~BTree() {}

// --- INSERT ---
template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::insert(const Key& key, const Value& value) {
    if (Value* existing = find_value(key)) {
        *existing = value;
        return;
    }
    if (root_->keys.size() == 2 * Order - 1) {
        auto new_root = std::make_unique<BTreeNode>(false);
        new_root->children.push_back(std::move(root_));
        split_child(new_root.get(), 0);
        root_ = std::move(new_root);
    }
    insert_non_full(root_.get(), key, value);
}

template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::insert_non_full(BTreeNode* node, const Key& key, const Value& value) {
    auto it = std::lower_bound(node->keys.begin(), node->keys.end(), key);
    int i = std::distance(node->keys.begin(), it);

    if (node->is_leaf) {
        node->keys.insert(it, key);
        node->values.insert(node->values.begin() + i, value);
    } else {
        if (node->children[i]->keys.size() == 2 * Order - 1) {
            split_child(node, i);
            if (key > node->keys[i]) {
                i++;
            }
        }
        insert_non_full(node->children[i].get(), key, value);
    }
}

template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::split_child(BTreeNode* parent, int index) {
    BTreeNode* child = parent->children[index].get();
    auto new_child = std::make_unique<BTreeNode>(child->is_leaf);

    // The middle entry moves up, the ones after it to the new node.
    parent->keys.insert(parent->keys.begin() + index, std::move(child->keys[Order - 1]));
    parent->values.insert(parent->values.begin() + index, std::move(child->values[Order - 1]));

    new_child->keys.assign(
        std::make_move_iterator(child->keys.begin() + Order),
        std::make_move_iterator(child->keys.end())
    );
    new_child->values.assign(
        std::make_move_iterator(child->values.begin() + Order),
        std::make_move_iterator(child->values.end())
    );
    child->keys.resize(Order - 1);
    child->values.resize(Order - 1);

    if (!child->is_leaf) {
        new_child->children.assign(
            std::make_move_iterator(child->children.begin() + Order),
            std::make_move_iterator(child->children.end())
        );
        child->children.resize(Order);
    }

    parent->children.insert(parent->children.begin() + index + 1, std::move(new_child));
}


// --- FIND ---
template<typename Key, typename Value, int Order>
std::optional<Value> BTree<Key, Value, Order>::find(const Key& key) {
    const Value* value = find_value(key);
    return value ? std::optional<Value>(*value) : std::nullopt;
}

template<typename Key, typename Value, int Order>
Value* BTree<Key, Value, Order>::find_value(const Key& key) {
    BTreeNode* node = root_.get();
    for (;;) {
        auto it = std::lower_bound(node->keys.begin(), node->keys.end(), key);
        const size_t i = static_cast<size_t>(it - node->keys.begin());
        if (it != node->keys.end() && *it == key) return &node->values[i];
        if (node->is_leaf) return nullptr;
        node = node->children[i].get();
    }
}


// --- ERASE ---
template<typename Key, typename Value, int Order>
int BTree<Key, Value, Order>::find_key(BTreeNode* node, const Key& key) {
    auto it = std::lower_bound(node->keys.begin(), node->keys.end(), key);
    if (it != node->keys.end() && *it == key) {
        return std::distance(node->keys.begin(), it);
    }
    return -1; // Not found
}

template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::erase(const Key& key) {
    erase_recursive(root_.get(), key);
    if (root_->keys.empty() && !root_->is_leaf) {
        std::unique_ptr<BTreeNode> only_child = std::move(root_->children[0]);
        root_ = std::move(only_child);
    }
}

template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::erase_recursive(BTreeNode* node, const Key& key) {
    int index = find_key(node, key);
    if (index != -1) { // Key is in this node
        if (node->is_leaf) {
            remove_from_leaf(node, index);
        } else {
            remove_from_non_leaf(node, index);
        }
    } else { // Key is not in this node
        int i = std::distance(node->keys.begin(), std::lower_bound(node->keys.begin(), node->keys.end(), key));
        if (node->is_leaf) {
            return; // Key not found
        }
        bool flag = (static_cast<size_t>(i) == node->keys.size());
        if (node->children[i]->keys.size() < Order) {
            fill(node, i);
        }
        if (flag && static_cast<size_t>(i) > node->keys.size()) {
            erase_recursive(node->children[i - 1].get(), key);
        } else {
            erase_recursive(node->children[i].get(), key);
        }
    }
}

template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::remove_from_leaf(BTreeNode* node, int index) {
    node->keys.erase(node->keys.begin() + index);
    node->values.erase(node->values.begin() + index);
}

template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::remove_from_non_leaf(BTreeNode* node, int index) {
    const Key key = node->keys[index];

    // The entry is replaced by its neighbour from a leaf below, which is then removed there.
    if (node->children[index]->keys.size() >= Order) {
        auto neighbour = get_predecessor(node, index);
        node->keys[index] = neighbour.first;
        node->values[index] = std::move(neighbour.second);
        erase_recursive(node->children[index].get(), neighbour.first);
    } else if (node->children[index + 1]->keys.size() >= Order) {
        auto neighbour = get_successor(node, index);
        node->keys[index] = neighbour.first;
        node->values[index] = std::move(neighbour.second);
        erase_recursive(node->children[index + 1].get(), neighbour.first);
    } else {
        merge(node, index);
        erase_recursive(node->children[index].get(), key);
    }
}

template<typename Key, typename Value, int Order>
std::pair<Key, Value> BTree<Key, Value, Order>::get_predecessor(BTreeNode* node, int index) {
    BTreeNode* current = node->children[index].get();
    while (!current->is_leaf) {
        current = current->children.back().get();
    }
    return {current->keys.back(), current->values.back()};
}

template<typename Key, typename Value, int Order>
std::pair<Key, Value> BTree<Key, Value, Order>::get_successor(BTreeNode* node, int index) {
    BTreeNode* current = node->children[index + 1].get();
    while (!current->is_leaf) {
        current = current->children.front().get();
    }
    return {current->keys.front(), current->values.front()};
}

template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::fill(BTreeNode* node, int index) {
    if (index != 0 && node->children[index - 1]->keys.size() >= Order) {
        borrow_from_prev(node, index);
    } else if (static_cast<size_t>(index) != node->keys.size() && node->children[index + 1]->keys.size() >= Order) {
        borrow_from_next(node, index);
    } else {
        if (static_cast<size_t>(index) != node->keys.size()) {
            merge(node, index);
        } else {
            merge(node, index - 1);
        }
    }
}

template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::borrow_from_prev(BTreeNode* node, int index) {
    BTreeNode* child = node->children[index].get();
    BTreeNode* sibling = node->children[index - 1].get();

    child->keys.insert(child->keys.begin(), std::move(node->keys[index - 1]));
    child->values.insert(child->values.begin(), std::move(node->values[index - 1]));
    node->keys[index - 1] = std::move(sibling->keys.back());
    node->values[index - 1] = std::move(sibling->values.back());
    sibling->keys.pop_back();
    sibling->values.pop_back();

    if (!child->is_leaf) {
        child->children.insert(child->children.begin(), std::move(sibling->children.back()));
        sibling->children.pop_back();
    }
}

template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::borrow_from_next(BTreeNode* node, int index) {
    BTreeNode* child = node->children[index].get();
    BTreeNode* sibling = node->children[index + 1].get();

    child->keys.push_back(std::move(node->keys[index]));
    child->values.push_back(std::move(node->values[index]));
    node->keys[index] = std::move(sibling->keys.front());
    node->values[index] = std::move(sibling->values.front());
    sibling->keys.erase(sibling->keys.begin());
    sibling->values.erase(sibling->values.begin());

    if (!child->is_leaf) {
        child->children.push_back(std::move(sibling->children.front()));
        sibling->children.erase(sibling->children.begin());
    }
}

template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::merge(BTreeNode* node, int index) {
    BTreeNode* child = node->children[index].get();
    BTreeNode* sibling = node->children[index + 1].get();

    // The entry between the two nodes moves down.
    child->keys.push_back(std::move(node->keys[index]));
    child->values.push_back(std::move(node->values[index]));
    std::move(sibling->keys.begin(), sibling->keys.end(), std::back_inserter(child->keys));
    std::move(sibling->values.begin(), sibling->values.end(), std::back_inserter(child->values));
    std::move(sibling->children.begin(), sibling->children.end(), std::back_inserter(child->children));

    node->keys.erase(node->keys.begin() + index);
    node->values.erase(node->values.begin() + index);
    node->children.erase(node->children.begin() + index + 1);
}

// --- SERIALIZATION ---
template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::write_string(std::ostream& os, const std::string& s) {
    size_t len = s.length();
    os.write(reinterpret_cast<const char*>(&len), sizeof(len));
    os.write(s.c_str(), len);
}

template<typename Key, typename Value, int Order>
std::string BTree<Key, Value, Order>::read_string(std::istream& is) {
    size_t len;
    is.read(reinterpret_cast<char*>(&len), sizeof(len));
    std::vector<char> buf(len);
    is.read(buf.data(), len);
    return std::string(buf.begin(), buf.end());
}


template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::dump(std::ostream& os) {
    if (root_) {
        dump_recursive(root_.get(), os);
    }
}

template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::dump_recursive(BTreeNode* node, std::ostream& os) {
    os.write(reinterpret_cast<const char*>(&node->is_leaf), sizeof(node->is_leaf));
    size_t num_keys = node->keys.size();
    os.write(reinterpret_cast<const char*>(&num_keys), sizeof(num_keys));
    for (const auto& key : node->keys) {
        if constexpr (std::is_same_v<Key, std::string>) {
            size_t key_len = key.size();
            os.write(reinterpret_cast<const char*>(&key_len), sizeof(key_len));
            os.write(key.data(), key_len);
        } else {
            os.write(reinterpret_cast<const char*>(&key), sizeof(key));
        }
    }
    for (const auto& value : node->values) {
        size_t val_len = value.size();
        os.write(reinterpret_cast<const char*>(&val_len), sizeof(val_len));
        os.write(value.data(), val_len);
    }

    if (!node->is_leaf) {
        for (const auto& child : node->children) {
            dump_recursive(child.get(), os);
        }
    }
}

template<typename Key, typename Value, int Order>
void BTree<Key, Value, Order>::load(std::istream& is) {
    if (is.peek() != EOF) {
        root_ = load_recursive(is);
    }
}

template<typename Key, typename Value, int Order>
std::unique_ptr<typename BTree<Key, Value, Order>::BTreeNode> BTree<Key, Value, Order>::load_recursive(std::istream& is) {
    auto node = std::make_unique<BTreeNode>();
    is.read(reinterpret_cast<char*>(&node->is_leaf), sizeof(node->is_leaf));
    size_t num_keys;
    is.read(reinterpret_cast<char*>(&num_keys), sizeof(num_keys));
    node->keys.resize(num_keys);
    node->values.resize(num_keys);
    for (size_t i = 0; i < num_keys; ++i) {
        if constexpr (std::is_same_v<Key, std::string>) {
            size_t key_len;
            is.read(reinterpret_cast<char*>(&key_len), sizeof(key_len));
            node->keys[i].resize(key_len);
            is.read(&node->keys[i][0], key_len);
        } else {
            is.read(reinterpret_cast<char*>(&node->keys[i]), sizeof(Key));
        }
    }
    for (size_t i = 0; i < num_keys; ++i) {
        size_t val_len;
        is.read(reinterpret_cast<char*>(&val_len), sizeof(val_len));
        node->values[i].resize(val_len);
        is.read(&node->values[i][0], val_len);
    }

    if (!node->is_leaf) {
        node->children.resize(num_keys + 1);
        for (size_t i = 0; i < num_keys + 1; ++i) {
            node->children[i] = load_recursive(is);
        }
    }
    return node;
}

// Explicit template instantiation
template class BTree<std::string, std::string>;
template class BTree<int64_t, std::string>;


} // namespace Storage
} // namespace TissDB
