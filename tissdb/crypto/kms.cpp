#include "kms.h"
#include <algorithm>
#include <cstdint>
#include <random>
#include <stdexcept>

// NOTE: The actual cryptographic functions are placeholders. A real implementation
// would use a library like OpenSSL and would require proper error handling,
// nonce management, and secure random number generation.

namespace TissDB {
namespace Crypto {

namespace {

constexpr size_t NONCE_SIZE = 12;
constexpr size_t TAG_SIZE = 8;

uint64_t splitmix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

uint64_t derive_key_seed(const Key& key, const byte* nonce) {
    uint64_t h = 0xcbf29ce484222325ULL;
    for (byte b : key) {
        h ^= static_cast<uint64_t>(b);
        h *= 0x100000001b3ULL;
    }
    for (size_t i = 0; i < NONCE_SIZE; ++i) {
        h ^= static_cast<uint64_t>(nonce[i]);
        h *= 0x100000001b3ULL;
    }
    return splitmix64(h);
}

uint64_t compute_auth_tag(const Key& key, const byte* nonce, const byte* data, size_t len) {
    uint64_t h = derive_key_seed(key, nonce) ^ 0x5a5a5a5a5a5a5a5aULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 0x100000001b3ULL;
        h = splitmix64(h);
    }
    h ^= static_cast<uint64_t>(len);
    return splitmix64(h);
}

void fill_random_bytes(byte* out, size_t count) {
    std::random_device rd;
    std::mt19937_64 gen((static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd()));
    for (size_t i = 0; i < count; ++i) {
        out[i] = static_cast<byte>(gen() & 0xFF);
    }
}

} // namespace

KeyManagementSystem::KeyManagementSystem(const Key& master_key) : master_encryption_key_(master_key) {
    if (master_key.empty()) {
        throw std::invalid_argument("Master key cannot be empty.");
    }
}

KeyManagementSystem::~KeyManagementSystem() {
    // Securely clear keys if necessary, although RAII handles memory.
    std::fill(master_encryption_key_.begin(), master_encryption_key_.end(), static_cast<byte>(0));
}

Key KeyManagementSystem::generate_new_dek(const std::string& collection_name) {
    // 1. Generate a new random DEK.
    // Placeholder: In a real system, use a cryptographically secure RNG.
    Key dek(32, 0); // 32 bytes for AES-256
    fill_random_bytes(dek.data(), dek.size());

    // 2. Encrypt the DEK with the master key.
    Buffer encrypted_dek = encrypt_dek(dek);

    // 3. Store the encrypted DEK.
    encrypted_deks_[collection_name] = encrypted_dek;

    return dek;
}

Key KeyManagementSystem::get_dek(const std::string& collection_name) {
    auto it = encrypted_deks_.find(collection_name);
    if (it == encrypted_deks_.end()) {
        // If key doesn't exist, create one. This simplifies the storage engine logic.
        return generate_new_dek(collection_name);
    }

    // Decrypt the stored DEK with the master key.
    return decrypt_dek(it->second);
}

void KeyManagementSystem::delete_dek(const std::string& collection_name) {
    encrypted_deks_.erase(collection_name);
}

Buffer KeyManagementSystem::encrypt(const Buffer& plaintext, const Key& dek) {
    // Placeholder: This would be a call to an AEAD encryption function.
    // For now, we'll just "XOR" with the key to simulate encryption.
    if (dek.empty()) return plaintext;

    Buffer out(NONCE_SIZE + plaintext.size() + TAG_SIZE);
    fill_random_bytes(out.data(), NONCE_SIZE);

    uint64_t state = derive_key_seed(dek, out.data());
    for (size_t i = 0; i < plaintext.size(); ++i) {
        if ((i & 7) == 0) state = splitmix64(state + i);
        byte ks = static_cast<byte>((state >> ((i & 7) * 8)) & 0xFF);
        out[NONCE_SIZE + i] = static_cast<byte>(plaintext[i] ^ ks);
    }

    uint64_t tag = compute_auth_tag(dek, out.data(), out.data() + NONCE_SIZE, plaintext.size());
    for (size_t i = 0; i < TAG_SIZE; ++i) {
        out[NONCE_SIZE + plaintext.size() + i] = static_cast<byte>((tag >> (i * 8)) & 0xFF);
    }
    return out;
}

Buffer KeyManagementSystem::decrypt(const Buffer& ciphertext, const Key& dek) {
    // Placeholder: This would be a call to an AEAD decryption function.
    // The logic is identical to encryption for a simple XOR cipher.
    if (dek.empty()) return ciphertext;
    if (ciphertext.size() < NONCE_SIZE + TAG_SIZE) {
        return {};
    }

    size_t payload_len = ciphertext.size() - NONCE_SIZE - TAG_SIZE;
    uint64_t expected_tag = compute_auth_tag(dek, ciphertext.data(), ciphertext.data() + NONCE_SIZE, payload_len);
    uint64_t stored_tag = 0;
    for (size_t i = 0; i < TAG_SIZE; ++i) {
        stored_tag |= static_cast<uint64_t>(ciphertext[NONCE_SIZE + payload_len + i]) << (i * 8);
    }
    if (expected_tag != stored_tag) {
        return {};
    }

    Buffer plaintext(payload_len);
    uint64_t state = derive_key_seed(dek, ciphertext.data());
    for (size_t i = 0; i < payload_len; ++i) {
        if ((i & 7) == 0) state = splitmix64(state + i);
        byte ks = static_cast<byte>((state >> ((i & 7) * 8)) & 0xFF);
        plaintext[i] = static_cast<byte>(ciphertext[NONCE_SIZE + i] ^ ks);
    }
    return plaintext;
}

// --- Private Helper Methods ---

Buffer KeyManagementSystem::encrypt_dek(const Key& dek) {
    // Placeholder: Encrypt the DEK with the master key.
    return encrypt(dek, master_encryption_key_);
}

Key KeyManagementSystem::decrypt_dek(const Buffer& encrypted_dek) {
    // Placeholder: Decrypt the DEK with the master key.
    return decrypt(encrypted_dek, master_encryption_key_);
}

} // namespace Crypto
} // namespace TissDB
