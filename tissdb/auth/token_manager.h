#ifndef TISSDB_TOKEN_MANAGER_H
#define TISSDB_TOKEN_MANAGER_H

#include <map>
#include <string>
#include "rbac.h"

namespace TissDB {
namespace Auth {

class TokenManager {
public:
    TokenManager();
    ~TokenManager();

    // Generates a new API token.
    std::string generate_token();

    // Registers a token with an associated RBAC role.
    void register_token(const std::string& token, Role role);

    // Retrieves the RBAC role associated with a token.
    Role get_role(const std::string& token) const;

    // Validates an API token.
    bool validate_token(const std::string& token) const;

private:
    std::map<std::string, Role> token_roles_;
};

} // namespace Auth
} // namespace TissDB

#endif // TISSDB_TOKEN_MANAGER_H
