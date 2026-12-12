#include "audit_logger.h"
#include "../json/json.h"
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace TissDB {
namespace Audit {

namespace {

EventType string_to_event_type(const std::string& s) {
    if (s == "AuthSuccess") return EventType::AuthSuccess;
    if (s == "AuthFailure") return EventType::AuthFailure;
    if (s == "RequestBegin") return EventType::RequestBegin;
    if (s == "RequestEnd") return EventType::RequestEnd;
    if (s == "DbCreate") return EventType::DbCreate;
    if (s == "DbDelete") return EventType::DbDelete;
    if (s == "CollectionCreate") return EventType::CollectionCreate;
    if (s == "CollectionDelete") return EventType::CollectionDelete;
    if (s == "DocRead") return EventType::DocRead;
    if (s == "DocWrite") return EventType::DocWrite;
    if (s == "DocDelete") return EventType::DocDelete;
    if (s == "PermissionCheckFailure") return EventType::PermissionCheckFailure;
    return EventType::RequestBegin;
}

bool parse_utc_timestamp(const std::string& ts_str, std::chrono::system_clock::time_point& out) {
    std::tm tm{};
    std::istringstream ss(ts_str);
    ss >> std::get_time(&tm, "%Y-%m-%dT%H:%M:%SZ");
    if (ss.fail()) return false;
#ifdef _WIN32
    std::time_t tt = _mkgmtime(&tm);
#else
    std::time_t tt = timegm(&tm);
#endif
    if (tt == -1) return false;
    out = std::chrono::system_clock::from_time_t(tt);
    return true;
}

} // namespace

// Helper to convert EventType to string
std::string event_type_to_string(EventType type) {
    switch (type) {
        case EventType::AuthSuccess: return "AuthSuccess";
        case EventType::AuthFailure: return "AuthFailure";
        case EventType::RequestBegin: return "RequestBegin";
        case EventType::RequestEnd: return "RequestEnd";
        case EventType::DbCreate: return "DbCreate";
        case EventType::DbDelete: return "DbDelete";
        case EventType::CollectionCreate: return "CollectionCreate";
        case EventType::CollectionDelete: return "CollectionDelete";
        case EventType::DocRead: return "DocRead";
        case EventType::DocWrite: return "DocWrite";
        case EventType::DocDelete: return "DocDelete";
        case EventType::PermissionCheckFailure: return "PermissionCheckFailure";
        default: return "Unknown";
    }
}

AuditLogger::AuditLogger(const std::string& log_file_path) : log_path_(log_file_path) {}

AuditLogger::~AuditLogger() {}

void AuditLogger::log(const AuditLogEntry& entry) {
    // In a real system, this should be thread-safe.
    // For now, we open, append, and close on each call.
    std::ofstream log_file(log_path_, std::ios::app);
    if (!log_file.is_open()) {
        std::cerr << "CRITICAL: Could not open audit log file: " << log_path_ << std::endl;
        return;
    }

    // Format as JSON for structured logging
    std::time_t time = std::chrono::system_clock::to_time_t(entry.timestamp);
    std::tm tm = *std::gmtime(&time); // Using gmtime for UTC

    log_file << "{";
    log_file << "\"timestamp\":\"" << std::put_time(&tm, "%Y-%m-%dT%H:%M:%SZ") << "\",";
    log_file << "\"user\":\"" << entry.user_token_id << "\",";
    log_file << "\"source_ip\":\"" << entry.source_ip << "\",";
    log_file << "\"event_type\":\"" << event_type_to_string(entry.event_type) << "\",";
    log_file << "\"resource\":\"" << entry.resource_accessed << "\",";
    log_file << "\"success\":" << (entry.success ? "true" : "false") << ",";
    log_file << "\"description\":\"" << entry.description << "\"";
    log_file << "}" << std::endl; // newline for each entry
}

std::vector<AuditLogEntry> AuditLogger::get_logs(
    std::chrono::system_clock::time_point start,
    std::chrono::system_clock::time_point end) {
    // Placeholder: A real implementation would need to parse the JSON log file
    // and filter by the time range. This is non-trivial and left for a future
    // developer with a test environment.
    std::vector<AuditLogEntry> entries;
    std::ifstream log_file(log_path_);
    if (!log_file.is_open()) {
        return entries;
    }

    std::string line;
    while (std::getline(log_file, line)) {
        if (line.empty()) continue;
        try {
            Json::JsonValue parsed = Json::JsonValue::parse(line);
            if (!parsed.is_object()) continue;
            const auto& obj = parsed.as_object();

            AuditLogEntry entry{};
            auto ts_it = obj.find("timestamp");
            if (ts_it == obj.end() || !ts_it->second.is_string()) continue;
            if (!parse_utc_timestamp(ts_it->second.as_string(), entry.timestamp)) continue;

            if (entry.timestamp < start || entry.timestamp > end) continue;

            if (auto it = obj.find("user"); it != obj.end() && it->second.is_string()) {
                entry.user_token_id = it->second.as_string();
            }
            if (auto it = obj.find("source_ip"); it != obj.end() && it->second.is_string()) {
                entry.source_ip = it->second.as_string();
            }
            if (auto it = obj.find("event_type"); it != obj.end() && it->second.is_string()) {
                entry.event_type = string_to_event_type(it->second.as_string());
            }
            if (auto it = obj.find("resource"); it != obj.end() && it->second.is_string()) {
                entry.resource_accessed = it->second.as_string();
            }
            if (auto it = obj.find("success"); it != obj.end() && it->second.is_bool()) {
                entry.success = it->second.as_bool();
            }
            if (auto it = obj.find("description"); it != obj.end() && it->second.is_string()) {
                entry.description = it->second.as_string();
            }
            entries.push_back(std::move(entry));
        } catch (const std::exception& e) {
            std::cerr << "AuditLogger: skipping malformed log line: " << e.what() << std::endl;
        }
    }
    return entries;
}

} // namespace Audit
} // namespace TissDB
