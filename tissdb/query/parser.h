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

    // Top-level dispatch
    AST parse_statement();

    // Parser methods
    SelectStatement parse_select_statement();
    SelectStatement parse_select_core();
    std::vector<CommonTableExpression> parse_with_clause();
    UpdateStatement parse_update_statement();
    DeleteStatement parse_delete_statement();
    InsertStatement parse_insert_statement();
    CreateTableStatement parse_create_table_statement();
    CreateIndexStatement parse_create_index_statement(bool is_unique);
    DropTableStatement parse_drop_table_statement();
    TruncateTableStatement parse_truncate_table_statement();
    AlterTableStatement parse_alter_table_statement();
    ShowTablesStatement parse_show_statement();
    DescribeTableStatement parse_describe_statement();
    TransactionStatement parse_transaction_statement();
    std::shared_ptr<ExplainStatement> parse_explain_statement();

    std::vector<SelectItem> parse_select_list();
    std::string parse_table_name();
    std::string parse_identifier_or_keyword();
    std::vector<std::string> parse_column_list();
    std::vector<Expression> parse_value_list();
    std::optional<Expression> parse_where_clause();
    std::vector<std::pair<std::string, Expression>> parse_set_clause();
    void parse_group_by_clause(std::vector<std::string>& group_by_fields, std::vector<Expression>& group_by_exprs);
    std::optional<Expression> parse_having_clause();
    void parse_order_by_clause(std::vector<std::pair<std::string, std::string>>& legacy_order_by,
                               std::vector<OrderByItem>& order_by_items);
    void parse_limit_offset_clause(std::optional<double>& limit_clause, std::optional<double>& offset_clause);
    std::vector<JoinClause> parse_join_clauses();
    std::optional<JoinClause> parse_join_clause();
    std::optional<UnionClause> parse_union_clause();
    std::optional<DrilldownClause> parse_drilldown_clause();
    std::vector<SelectItem> parse_returning_clause();
    AggregateFunction parse_aggregate_function();
    WindowExpression parse_window_clause(const std::string& func_name, std::vector<Expression> args, bool star_arg);

    Expression parse_expression(int precedence = 0);
    Expression parse_primary_expression();
    Expression parse_case_expression();
    Expression parse_cast_expression();

    // Helper methods
    Token peek(size_t offset = 0);
    Token consume();
    bool match_keyword(const std::string& kw);
    bool is_keyword(const std::string& kw, size_t offset = 0);
    void expect(Token::Type type, const std::string& value = "");
    void expect_end_of_statement();
};

} // namespace Query
} // namespace TissDB
