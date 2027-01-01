#include "wal.h"
#include "../common/log.h"
#include "../common/serialization.h"
#include "../common/binary_stream_buffer.h"
#include "../crypto/kms.h"
#include <filesystem>
#include <iostream>
#include <vector>
#include <sstream>

namespace TissDB {
namespace Storage {

namespace {
// This is a placeholder for a proper dependency injection mechanism.
TissDB::Crypto::KeyManagementSystem& get_kms_instance() {
    // This master key should be loaded from a secure configuration or vault, not hardcoded.
    static TissDB::Crypto::Key master_key = {
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
        0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10
    };
    static TissDB::Crypto::KeyManagementSystem instance(master_key);
    return instance;
}
// The WAL's key has to be the same after a restart, or recovery can't read the log.
// Derived from the master key, not drawn at random and kept only in memory.
const TissDB::Crypto::Key& wal_key() {
    static const TissDB::Crypto::Key key = [] {
        const TissDB::Crypto::Key master = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
                                            0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10};
        TissDB::Crypto::Key derived(32);
        for (size_t i = 0; i < derived.size(); ++i) derived[i] = static_cast<TissDB::Crypto::byte>(master[i % master.size()] ^ (0x5A + i * 31));
        return derived;
    }();
    return key;
}
} // anonymous namespace

WriteAheadLog::WriteAheadLog(const std::string& path) : log_path(path) {
    log_file.open(log_path, std::ios::app | std::ios::binary);
    if (!log_file.is_open()) {
        throw std::runtime_error("Failed to open WAL file: " + log_path);
    }
}

WriteAheadLog::~WriteAheadLog() {
    if (log_file.is_open()) {
        log_file.close();
    }
}

void WriteAheadLog::append(const LogEntry& entry) {
    if (!log_file.is_open()) {
        throw std::runtime_error("WAL file is not open.");
    }

    std::stringstream buffer_stream;
    BinaryStreamBuffer bsb(static_cast<std::ostream&>(buffer_stream));

    bsb.write(entry.type);
    bsb.write(entry.transaction_id);
    bsb.write_string(entry.collection_name);
    bsb.write_string(entry.document_id); // For collection ops, this can be empty

    if (entry.type == LogEntryType::PUT) {
        std::vector<uint8_t> doc_bytes = TissDB::serialize(entry.doc);
        bsb.write_bytes(doc_bytes);
    } else {
        // For DELETE, CREATE_COLLECTION, DELETE_COLLECTION, no doc is needed.
        size_t zero_len = 0;
        bsb.write(zero_len);
    }

    std::string buffer_str = buffer_stream.str();

    // Encrypt the entire log entry
    auto dek = wal_key(); // Use a dedicated key for the WAL
    Crypto::Buffer plaintext_buffer(buffer_str.begin(), buffer_str.end());
    Crypto::Buffer encrypted_buffer = get_kms_instance().encrypt(plaintext_buffer, dek);

    uint32_t checksum = Common::crc32(encrypted_buffer.data(), encrypted_buffer.size());
    uint32_t entry_size = encrypted_buffer.size();

    BinaryStreamBuffer file_bsb(log_file);
    file_bsb.write(entry_size);
    log_file.write(reinterpret_cast<const char*>(encrypted_buffer.data()), entry_size);
    file_bsb.write(checksum);

    log_file.flush();
}

std::vector<LogEntry> WriteAheadLog::recover() {
    std::vector<LogEntry> recovered_entries;
    std::ifstream input_log_file(log_path, std::ios::binary);
    if (!input_log_file.is_open()) {
        return recovered_entries;
    }

    BinaryStreamBuffer bsb(input_log_file);
    const uint64_t file_size = std::filesystem::file_size(log_path);
    uint64_t intact_size = 0;  // end of the last entry that is complete and passes its checksum
    bool damaged = false;      // what follows intact_size is not such an entry

    while (input_log_file.peek() != EOF) {
        uint32_t entry_size;
        uint32_t stored_checksum;
        std::vector<uint8_t> entry_data;

        try {
            damaged = true;  // until the entry has passed its checksum
            bsb.read(entry_size);
            if (entry_size > file_size - intact_size) {
                break;
            }
            entry_data.resize(entry_size);
            input_log_file.read(reinterpret_cast<char*>(entry_data.data()), entry_size);
            if (static_cast<uint32_t>(input_log_file.gcount()) != entry_size) {
                break;
            }

            bsb.read(stored_checksum);
            if (input_log_file.fail()) {
                break;
            }

            if (stored_checksum != Common::crc32(entry_data.data(), entry_data.size())) {
                break;
            }
            damaged = false;
            intact_size += sizeof(entry_size) + entry_size + sizeof(stored_checksum);

            // Decrypt the entry data
            auto dek = wal_key();
            auto decrypted_buffer = get_kms_instance().decrypt(entry_data, dek);
            if (decrypted_buffer.empty() && !entry_data.empty()) {
                std::cerr << "WAL entry decryption failed. Recovery may be incomplete." << std::endl;
                break;
            }

            LogEntry entry;
            std::string entry_data_str(decrypted_buffer.begin(), decrypted_buffer.end());
            std::istringstream entry_stream(entry_data_str);
            BinaryStreamBuffer entry_bsb(entry_stream);
            entry_bsb.read(entry.type);
            entry_bsb.read(entry.transaction_id);
            entry.collection_name = entry_bsb.read_string();
            entry.document_id = entry_bsb.read_string();

            if (entry.type == LogEntryType::PUT) {
                // Null, date and time values used to be logged as nothing. Such a document
                // cannot be read back, but the entries after it can.
                try {
                    entry.doc = TissDB::deserialize(entry_bsb.read_bytes());
                } catch (const std::exception& e) {
                    LOG_WARNING("Recovery: skipping document '" + entry.document_id + "' in collection '" +
                                entry.collection_name + "' that cannot be read: " + e.what());
                    continue;
                }
            } else {
                entry_bsb.read_bytes(); // Consume the empty bytes
                entry.doc = Document{};
            }
            recovered_entries.push_back(entry);

        } catch (const std::exception& e) {
            break;
        }
    }
    input_log_file.close();
    if (damaged) {
        set_aside_after(intact_size);
    }
    return recovered_entries;
}

void WriteAheadLog::set_aside_after(uint64_t intact_size) {
    const std::string aside_path = log_path + ".unreadable";
    log_file.close();
    {
        std::ifstream in(log_path, std::ios::binary);
        in.seekg(static_cast<std::streamoff>(intact_size));
        std::ofstream out(aside_path, std::ios::app | std::ios::binary);
        out << in.rdbuf();
        out.flush();
        if (!in || !out) {
            throw std::runtime_error("Failed to save the unreadable end of the WAL to: " + aside_path);
        }
    }
    std::filesystem::resize_file(log_path, intact_size);
    LOG_WARNING("Recovery: the WAL is damaged after byte " + std::to_string(intact_size) +
                ". The rest was moved to: " + aside_path);
    log_file.open(log_path, std::ios::app | std::ios::binary);
    if (!log_file.is_open()) {
        throw std::runtime_error("Failed to open WAL file: " + log_path);
    }
}

void WriteAheadLog::clear() {
    if (log_file.is_open()) {
        log_file.close();
    }
    log_file.open(log_path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!log_file.is_open()) {
        throw std::runtime_error("Failed to clear WAL file: " + log_path);
    }
}

void WriteAheadLog::shutdown() {
    if (log_file.is_open()) {
        log_file.close();
    }
}

} // namespace Storage
} // namespace TissDB
