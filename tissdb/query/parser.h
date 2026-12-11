#pragma once

#include <cstddef>
#include <string>
#include <vector>
#include <variant>
#include <optional>

#include "ast.h"

namespace TissDB {
namespace Query {

// Represents a token from the query string
struct Token {
    enum class Type { IDENTIFIER, KEYWORD, NUMERIC_LITERAL, STRING_LITERAL, OPERATOR, PARAM_PLACEHOLDER, EOI };
    Type type;
    std::string value;
};

class Parser {
public:
    Parser();
    AST parse(const std::string& query_string);

    // Parses an ISO 8601 timestamp (e.g. 2026-12-11T10:28:17Z, with optional
    // fraction and +HH:MM offset). Used for literals and for comparing string
    // values with timestamps.
    static std::optional<Timestamp> try_parse_timestamp(const std::string& literal);

private:
    std::vector<Token> tokens;
    size_t pos = 0;
    size_t param_index = 0;

    // Tokenizer
    std::vector<Token> tokenize(const std::string& query_string);

    // Parser methods
    SelectStatement parse_select_statement();
    UpdateStatement parse_update_statement();
    DeleteStatement parse_delete_statement();
    InsertStatement parse_insert_statement();
    std::vector<std::variant<std::string, AggregateFunction>> parse_select_list();
    std::string parse_table_name();
    std::vector<std::string> parse_column_list();
    std::vector<Expression> parse_value_list();
    std::optional<Expression> parse_where_clause();
    std::vector<std::pair<std::string, Expression>> parse_set_clause();
    std::vector<std::string> parse_group_by_clause();
    std::vector<std::pair<std::string, std::string>> parse_order_by_clause(); // Added for ORDER BY: ORDER BY field [ASC|DESC]
    std::optional<double> parse_limit_clause(); // Added for LIMIT: LIMIT N
    std::optional<JoinClause> parse_join_clause(); // Added for JOIN: JOIN collection ON condition
    std::optional<UnionClause> parse_union_clause(); // Added for UNION: SELECT ... UNION [ALL] SELECT ...
    std::optional<DrilldownClause> parse_drilldown_clause(); // Added for WITH DRILLDOWN
    AggregateFunction parse_aggregate_function();

    Expression parse_expression(int precedence = 0);
    Expression parse_primary_expression();

    // Helper methods
    Token peek();
    Token consume();
    void expect(Token::Type type, const std::string& value = "");
    void expect_end_of_statement();
};

} // namespace Query
} // namespace TissDB
