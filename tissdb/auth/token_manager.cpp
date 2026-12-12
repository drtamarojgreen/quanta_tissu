#include "token_manager.h"
#include <iostream>

namespace TissDB {
namespace Auth {

TokenManager::TokenManager() {
    token_roles_["static_test_token"] = Role::Admin;
    token_roles_["read_only_token"] = Role::ReadOnly;
}

TokenManager::~TokenManager() {
    // Destructor
}

std::string TokenManager::generate_token() {
    // In a real implementation, this would generate a secure, random token.
    // For now, we'll return a fixed string for predictable testing.
    return "static_test_token";
}

void TokenManager::register_token(const std::string& token, Role role) {
    if (!token.empty()) {
        token_roles_[token] = role;
    }
}

Role TokenManager::get_role(const std::string& token) const {
    auto it = token_roles_.find(token);
    if (it != token_roles_.end()) {
        return it->second;
    }
    return Role::NoAccess;
}

bool TokenManager::validate_token(const std::string& token) const {
    // In a real implementation, this would check against a secure store of tokens.
    // For now, we'll accept a few static tokens for predictable testing.
    return token_roles_.find(token) != token_roles_.end();
}

} // namespace Auth
} // namespace TissDB
