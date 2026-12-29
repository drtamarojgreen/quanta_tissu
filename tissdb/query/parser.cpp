#include "parser.h"
#include "sparql_parser.h"
#include "../common/log.h"
#include <stdexcept>
#include <cctype>
#include <algorithm>
#include <cstdio>
#include <optional>
#include <sstream>
#include <iomanip>
#include <chrono>
#include <ctime>
#include <set>

namespace TissDB {
namespace Query {

namespace {

std::string to_upper_str(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}

std::string to_lower_str(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// Helper to parse YYYY-MM-DD
std::optional<Date> parse_date_string(const std::string& s) {
    Date d;
    int year, month, day;
    if (sscanf(s.c_str(), "%d-%d-%d", &year, &month, &day) == 3) {
        d.year = static_cast<uint16_t>(year);
        d.month = static_cast<uint8_t>(month);
        d.day = static_cast<uint8_t>(day);
        return d;
    }
    return std::nullopt;
}

// Helper to parse HH:MM:SS
std::optional<Time> parse_time_string(const std::string& s) {
    Time t;
    int hour, minute, second;
    if (sscanf(s.c_str(), "%d:%d:%d", &hour, &minute, &second) == 3) {
        t.hour = static_cast<uint8_t>(hour);
        t.minute = static_cast<uint8_t>(minute);
        t.second = static_cast<uint8_t>(second);
        return t;
    }
    return std::nullopt;
}

// Helper to parse YYYY-MM-DD HH:MM:SS
std::optional<DateTime> parse_datetime_string(const std::string& s) {
    std::tm tm = {};
    std::stringstream ss(s);
    ss >> std::get_time(&tm, "%Y-%m-%d %H:%M:%S");
    if (!ss.fail()) {
        time_t time;
        #ifdef _WIN32
            time = _mkgmtime(&tm);
        #else
            time = timegm(&tm);
        #endif
        if (time == -1) return std::nullopt;
        return std::chrono::system_clock::from_time_t(time);
    }
    return std::nullopt;
}

// Helper to parse ISO 8601 timestamp strings
std::optional<Timestamp> parse_timestamp_impl(const std::string& s) {
    std::tm tm = {};
    std::stringstream ss(s);

    ss >> std::get_time(&tm, "%Y-%m-%dT%H:%M:%S");
    if (ss.fail()) {
        return std::nullopt;
    }

    double fractional_seconds = 0.0;
    if (ss.peek() == '.') {
        ss.ignore();
        ss >> fractional_seconds;
    }

    tm.tm_isdst = 0;
    time_t time;
    #ifdef _WIN32
        time = _mkgmtime(&tm);
    #else
        time = timegm(&tm);
    #endif
    if (time == -1) {
        return std::nullopt;
    }

    auto time_point = std::chrono::system_clock::from_time_t(time);
    auto micro_seconds = std::chrono::duration_cast<std::chrono::microseconds>(time_point.time_since_epoch()).count();
    micro_seconds += static_cast<int64_t>(fractional_seconds * 1e6);

    return Timestamp{micro_seconds};
}

bool is_aggregate_keyword(const std::string& upper) {
    return upper == "COUNT" || upper == "AVG" || upper == "SUM" ||
           upper == "MIN" || upper == "MAX" || upper == "STDDEV" ||
           upper == "STDDEV_POP" || upper == "STDDEV_SAMP" ||
           upper == "VARIANCE" || upper == "VAR_POP" || upper == "VAR_SAMP" ||
           upper == "STRING_AGG" || upper == "GROUP_CONCAT";
}

bool is_clause_boundary_word(const std::string& upper) {
    static const std::set<std::string> boundaries = {
        "FROM", "WHERE", "GROUP", "HAVING", "ORDER", "LIMIT", "OFFSET", "FETCH",
        "UNION", "INTERSECT", "EXCEPT", "MINUS", "JOIN", "INNER", "LEFT", "RIGHT",
        "FULL", "CROSS", "NATURAL", "OUTER", "ON", "USING", "WITH", "SET", "VALUES",
        "INTO", "RETURNING", "END", "WHEN", "THEN", "ELSE", "AND", "OR", "ASC", "DESC"
    };
    return boundaries.count(upper) > 0;
}

bool is_function_keyword(const std::string& value) {
    return value == "DATE" || value == "TIME" || value == "NOW" || value == "EXTRACT" ||
           value == "LEFT" || value == "RIGHT";
}

std::string expression_label(const Expression& expr) {
    if (const auto* id = std::get_if<Identifier>(&expr)) {
        return id->name;
    }
    if (const auto* fn = std::get_if<std::shared_ptr<FunctionExpression>>(&expr)) {
        return (*fn)->name;
    }
    if (const auto* win = std::get_if<std::shared_ptr<WindowExpression>>(&expr)) {
        return (*win)->func_name;
    }
    if (const auto* agg = std::get_if<std::shared_ptr<AggregateFunction>>(&expr)) {
        const auto& a = *agg;
        std::string name;
        switch (a->type) {
            case AggregateType::COUNT: name = "COUNT"; break;
            case AggregateType::AVG: name = "AVG"; break;
            case AggregateType::SUM: name = "SUM"; break;
            case AggregateType::MIN: name = "MIN"; break;
            case AggregateType::MAX: name = "MAX"; break;
            case AggregateType::STDDEV: return "stddev";
            case AggregateType::STDDEV_SAMP: name = "STDDEV_SAMP"; break;
            case AggregateType::VARIANCE: name = "VARIANCE"; break;
            case AggregateType::VAR_SAMP: name = "VAR_SAMP"; break;
            case AggregateType::STRING_AGG: name = "STRING_AGG"; break;
        }
        return name + "(" + a->field_name.value_or("*") + ")";
    }
    if (const auto* c = std::get_if<std::shared_ptr<CastExpression>>(&expr)) {
        return "CAST(" + expression_label((*c)->value) + " AS " + (*c)->target_type + ")";
    }
    if (std::holds_alternative<std::shared_ptr<CaseExpression>>(expr)) {
        return "CASE";
    }
    if (const auto* bin = std::get_if<std::shared_ptr<BinaryExpression>>(&expr)) {
        return expression_label((*bin)->left) + " " + (*bin)->op + " " + expression_label((*bin)->right);
    }
    if (const auto* lit = std::get_if<Literal>(&expr)) {
        if (const auto* s = std::get_if<std::string>(lit)) return *s;
        if (const auto* n = std::get_if<double>(lit)) {
            std::ostringstream oss;
            oss << *n;
            return oss.str();
        }
        if (const auto* b = std::get_if<bool>(lit)) return *b ? "true" : "false";
        if (std::holds_alternative<Null>(*lit)) return "null";
    }
    return "expr";
}

} // anonymous namespace

std::optional<Timestamp> try_parse_timestamp(const std::string& s) {
    return parse_timestamp_impl(s);
}

std::optional<Timestamp> Parser::try_parse_timestamp(const std::string& literal) {
    std::tm tm = {};
    std::stringstream ss(literal);

    ss >> std::get_time(&tm, "%Y-%m-%dT%H:%M:%S");
    if (ss.fail()) {
        return std::nullopt;
    }

    long microseconds = 0;
    if (ss.peek() == '.') {
        ss.ignore();
        std::string fractional_part;
        while (std::isdigit(ss.peek())) {
            fractional_part += static_cast<char>(ss.get());
        }
        if (!fractional_part.empty()) {
            if (fractional_part.length() < 6) {
                fractional_part.append(6 - fractional_part.length(), '0');
            } else {
                fractional_part = fractional_part.substr(0, 6);
            }
            microseconds = std::stoi(fractional_part);
        }
    }

    std::string remaining_str;
    ss >> remaining_str;

    time_t time = -1;
    #ifdef _WIN32
        time = _mkgmtime(&tm);
    #else
        time = timegm(&tm);
    #endif

    if (time == -1) {
        return std::nullopt;
    }

    long long total_seconds = time;

    if (remaining_str == "Z") {
        // UTC
    } else if (remaining_str.length() >= 6 && (remaining_str[0] == '+' || remaining_str[0] == '-')) {
        try {
            int offset_hours = std::stoi(remaining_str.substr(1, 2));
            int offset_minutes = std::stoi(remaining_str.substr(4, 2));
            int offset_seconds = (offset_hours * 3600) + (offset_minutes * 60);

            if (remaining_str[0] == '-') {
                total_seconds += offset_seconds;
            } else {
                total_seconds -= offset_seconds;
            }
        } catch (const std::exception&) {
            return std::nullopt;
        }
    } else if (!remaining_str.empty()) {
        return std::nullopt;
    }

    return Timestamp{total_seconds * 1000000 + microseconds};
}

// --- Tokenizer ---

std::vector<Token> Parser::tokenize(const std::string& query_string) {
    static const std::set<std::string> keywords = {
        "SELECT", "FROM", "WHERE", "AND", "OR", "UPDATE", "DELETE", "SET",
        "GROUP", "BY", "HAVING", "COUNT", "AVG", "SUM", "MIN", "MAX",
        "INSERT", "INTO", "VALUES", "STDDEV", "STDDEV_POP", "STDDEV_SAMP",
        "VARIANCE", "VAR_POP", "VAR_SAMP", "STRING_AGG", "GROUP_CONCAT",
        "LIKE", "ILIKE", "ORDER", "LIMIT", "OFFSET", "JOIN", "ON", "USING",
        "UNION", "INTERSECT", "EXCEPT", "MINUS", "ALL", "DISTINCT", "ASC", "DESC",
        "WITH", "DRILLDOWN", "TRUE", "FALSE", "NULL", "DATE", "TIME", "DATETIME",
        "TIMESTAMP", "AS", "INNER", "LEFT", "RIGHT", "FULL", "CROSS", "OUTER",
        "NATURAL", "BETWEEN", "NOT", "IN", "IS", "EXISTS", "CASE", "WHEN", "THEN",
        "ELSE", "END", "CAST", "INTERVAL", "EXTRACT", "NOW", "OVER", "PARTITION",
        "RETURNING", "CREATE", "DROP", "ALTER", "TRUNCATE", "SHOW", "DESCRIBE",
        "EXPLAIN", "BEGIN", "COMMIT", "ROLLBACK", "CURRENT_DATE", "CURRENT_TIME",
        "CURRENT_TIMESTAMP"
    };

    std::vector<Token> new_tokens;
    for (size_t i = 0; i < query_string.length(); ++i) {
        if (std::isspace(static_cast<unsigned char>(query_string[i]))) continue;

        // "--" line comment
        if (query_string[i] == '-' && i + 1 < query_string.length() && query_string[i + 1] == '-') {
            while (i < query_string.length() && query_string[i] != '\n') {
                i++;
            }
            continue;
        }

        // Block comment delimited by slash-star and star-slash
        if (query_string[i] == '/' && i + 1 < query_string.length() && query_string[i + 1] == '*') {
            size_t comment_start = i;
            i += 2;
            bool closed = false;
            while (i + 1 < query_string.length()) {
                if (query_string[i] == '*' && query_string[i + 1] == '/') {
                    i++; // loop increment advances past '/'
                    closed = true;
                    break;
                }
                i++;
            }
            if (!closed) {
                throw std::runtime_error("Unterminated block comment starting at position " +
                                         std::to_string(comment_start + 1));
            }
            continue;
        }

        if (std::isalpha(static_cast<unsigned char>(query_string[i])) || query_string[i] == '_') {
            size_t start = i;
            while (i + 1 < query_string.length() &&
                   (std::isalnum(static_cast<unsigned char>(query_string[i + 1])) || query_string[i + 1] == '_')) {
                i++;
            }
            std::string value = query_string.substr(start, i - start + 1);
            std::string upper_value = to_upper_str(value);

            if (keywords.count(upper_value)) {
                new_tokens.push_back(Token{Token::Type::KEYWORD, upper_value});
            } else {
                new_tokens.push_back(Token{Token::Type::IDENTIFIER, value});
            }
        } else if (std::isdigit(static_cast<unsigned char>(query_string[i]))) {
            size_t start = i;
            while (i + 1 < query_string.length() &&
                   (std::isdigit(static_cast<unsigned char>(query_string[i + 1])) || query_string[i + 1] == '.')) {
                i++;
            }
            std::string val = query_string.substr(start, i - start + 1);
            if (val.empty()) {
                throw std::runtime_error("Tokenizer created an empty numeric literal.");
            }
            new_tokens.push_back(Token{Token::Type::NUMERIC_LITERAL, val});
        } else if (query_string[i] == '\'') {
            std::string value;
            size_t string_start = i;
            bool closed = false;
            i++; // consume opening quote
            while (i < query_string.length()) {
                if (query_string[i] == '\'') {
                    if (i + 1 < query_string.length() && query_string[i + 1] == '\'') {
                        value += '\'';
                        i++;
                    } else {
                        closed = true;
                        break;
                    }
                } else {
                    value += query_string[i];
                }
                i++;
            }
            if (!closed) {
                throw std::runtime_error("Unterminated string literal starting at position " +
                                         std::to_string(string_start + 1));
            }
            new_tokens.push_back(Token{Token::Type::STRING_LITERAL, value});
        } else if (query_string[i] == '|' && i + 1 < query_string.length() && query_string[i + 1] == '|') {
            i++;
            new_tokens.push_back(Token{Token::Type::OPERATOR, "||"});
        } else if (query_string[i] == '<' && i + 1 < query_string.length() && query_string[i + 1] == '>') {
            i++;
            new_tokens.push_back(Token{Token::Type::OPERATOR, "!="});
        } else if (query_string[i] == '=' || query_string[i] == '!' || query_string[i] == '<' ||
                   query_string[i] == '>' || query_string[i] == '+' || query_string[i] == '-' ||
                   query_string[i] == '*' || query_string[i] == '/') {
            size_t start = i;
            if (i + 1 < query_string.length() && query_string[i + 1] == '=') {
                i++;
            }
            new_tokens.push_back(Token{Token::Type::OPERATOR, query_string.substr(start, i - start + 1)});
        } else if (query_string[i] == ',' || query_string[i] == '(' || query_string[i] == ')' || query_string[i] == '.') {
            new_tokens.push_back(Token{Token::Type::OPERATOR, std::string(1, query_string[i])});
        } else if (query_string[i] == '?') {
            new_tokens.push_back(Token{Token::Type::PARAM_PLACEHOLDER, "?"});
        } else if (query_string[i] == ';') {
            new_tokens.push_back(Token{Token::Type::OPERATOR, ";"});
        } else {
            throw std::runtime_error(std::string("Unexpected character '") + query_string[i] +
                                     "' at position " + std::to_string(i + 1) +
                                     (query_string[i] == '"' ? " (string literals use single quotes)" : ""));
        }
    }
    new_tokens.push_back(Token{Token::Type::EOI, ""});
    return new_tokens;
}

// --- Parser ---

Parser::Parser() = default;

AST Parser::parse(const std::string& query_string) {
    if (is_sparql_query(query_string)) {
        SparqlParser sparql_parser;
        return sparql_parser.parse(query_string);
    }

    LOG_INFO("Parsing query: " + query_string);
    tokens = tokenize(query_string);
    pos = 0;
    param_index = 0;

    AST ast = parse_statement();
    expect_end_of_statement();
    return ast;
}

AST Parser::parse_statement() {
    if (peek().type == Token::Type::KEYWORD || peek().type == Token::Type::IDENTIFIER) {
        std::string upper = to_upper_str(peek().value);
        if (upper == "SELECT" || upper == "WITH") {
            AST ast = parse_select_statement();
            LOG_DEBUG("Successfully parsed SELECT statement.");
            return ast;
        } else if (upper == "UPDATE") {
            AST ast = parse_update_statement();
            LOG_DEBUG("Successfully parsed UPDATE statement.");
            return ast;
        } else if (upper == "DELETE") {
            AST ast = parse_delete_statement();
            LOG_DEBUG("Successfully parsed DELETE statement.");
            return ast;
        } else if (upper == "INSERT") {
            AST ast = parse_insert_statement();
            LOG_DEBUG("Successfully parsed INSERT statement.");
            return ast;
        } else if (upper == "CREATE") {
            consume(); // consume CREATE
            bool is_unique = false;
            if (to_upper_str(peek().value) == "UNIQUE") {
                consume();
                is_unique = true;
            }
            std::string target = to_upper_str(peek().value);
            if (!is_unique && target == "TABLE") {
                return parse_create_table_statement();
            } else if (target == "INDEX") {
                return parse_create_index_statement(is_unique);
            }
            throw std::runtime_error("Unsupported CREATE target: " + peek().value);
        } else if (upper == "DROP") {
            return parse_drop_table_statement();
        } else if (upper == "TRUNCATE") {
            return parse_truncate_table_statement();
        } else if (upper == "ALTER") {
            return parse_alter_table_statement();
        } else if (upper == "SHOW") {
            if (to_upper_str(peek(1).value) == "COLUMNS") {
                consume(); // SHOW
                consume(); // COLUMNS
                expect(Token::Type::KEYWORD, "FROM");
                return DescribeTableStatement{parse_table_name()};
            }
            return parse_show_statement();
        } else if (upper == "DESCRIBE" || upper == "DESC") {
            return parse_describe_statement();
        } else if (upper == "EXPLAIN") {
            return parse_explain_statement();
        } else if (upper == "BEGIN" || upper == "START" || upper == "COMMIT" || upper == "ROLLBACK") {
            return parse_transaction_statement();
        }
    } else if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
        // Parenthesized SELECT / set operation: (SELECT ...) UNION (SELECT ...)
        return parse_select_statement();
    }

    LOG_ERROR("Unsupported statement type at start of query.");
    throw std::runtime_error("Unsupported statement type");
}

std::vector<CommonTableExpression> Parser::parse_with_clause() {
    std::vector<CommonTableExpression> ctes;
    expect(Token::Type::KEYWORD, "WITH");
    do {
        std::string cte_name = parse_identifier_or_keyword();
        expect(Token::Type::KEYWORD, "AS");
        expect(Token::Type::OPERATOR, "(");
        auto cte_query = std::make_shared<SelectStatement>(parse_select_statement());
        expect(Token::Type::OPERATOR, ")");
        ctes.push_back(CommonTableExpression{cte_name, std::move(cte_query)});
        if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
            consume();
        } else {
            break;
        }
    } while (true);
    return ctes;
}

SelectStatement Parser::parse_select_statement() {
    std::vector<CommonTableExpression> ctes;
    if (is_keyword("WITH")) {
        ctes = parse_with_clause();
    }

    SelectStatement left_stmt;
    if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
        consume();
        left_stmt = parse_select_statement();
        expect(Token::Type::OPERATOR, ")");
    } else {
        left_stmt = parse_select_core();
    }

    if (!ctes.empty()) {
        left_stmt.ctes = std::move(ctes);
    }

    // Handle set operations: UNION [ALL|DISTINCT], INTERSECT [ALL|DISTINCT], EXCEPT/MINUS [ALL|DISTINCT]
    while (peek().type == Token::Type::KEYWORD &&
           (peek().value == "UNION" || peek().value == "INTERSECT" ||
            peek().value == "EXCEPT" || peek().value == "MINUS")) {
        std::string op_kw = consume().value;
        SetOpType op_type = SetOpType::UNION;
        if (op_kw == "INTERSECT") op_type = SetOpType::INTERSECT;
        else if (op_kw == "EXCEPT" || op_kw == "MINUS") op_type = SetOpType::EXCEPT;

        bool all = false;
        if (is_keyword("ALL")) {
            consume();
            all = true;
        } else if (is_keyword("DISTINCT")) {
            consume();
            all = false;
        }

        SelectStatement right_stmt;
        if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
            consume();
            right_stmt = parse_select_statement();
            expect(Token::Type::OPERATOR, ")");
        } else {
            right_stmt = parse_select_core();
        }

        // Propagate CTEs to right side as well if present on left
        if (!left_stmt.ctes.empty() && right_stmt.ctes.empty()) {
            right_stmt.ctes = left_stmt.ctes;
        }

        auto left_ptr = std::make_shared<SelectStatement>(std::move(left_stmt));
        auto right_ptr = std::make_shared<SelectStatement>(std::move(right_stmt));
        UnionClause uc{std::move(left_ptr), std::move(right_ptr), all, op_type};

        SelectStatement wrapper;
        wrapper.union_clause = std::move(uc);
        left_stmt = std::move(wrapper);
    }

    // Optional ORDER BY / LIMIT / OFFSET applied to the result of a set operation
    if (left_stmt.union_clause.has_value()) {
        parse_order_by_clause(left_stmt.order_by_clause, left_stmt.order_by_items);
        parse_limit_offset_clause(left_stmt.limit_clause, left_stmt.offset_clause);
    }

    return left_stmt;
}

SelectStatement Parser::parse_select_core() {
    expect(Token::Type::KEYWORD, "SELECT");

    bool distinct = false;
    if (is_keyword("DISTINCT")) {
        consume();
        distinct = true;
    } else if (is_keyword("ALL")) {
        consume();
    }

    auto fields = parse_select_list();

    SelectStatement stmt;
    stmt.fields = std::move(fields);
    stmt.distinct = distinct;

    // FROM is optional only if the statement ends cleanly (e.g., SELECT 1 + 1, SELECT NOW())
    if (is_keyword("FROM")) {
        consume(); // consume FROM
        stmt.has_from = true;
        if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
            consume();
            stmt.from_subquery = std::make_shared<SelectStatement>(parse_select_statement());
            expect(Token::Type::OPERATOR, ")");
            stmt.from_collection = "";
            if (is_keyword("AS")) {
                consume();
                stmt.from_alias = parse_identifier_or_keyword();
            } else if (peek().type == Token::Type::IDENTIFIER && !is_clause_boundary_word(to_upper_str(peek().value))) {
                stmt.from_alias = consume().value;
            }
        } else {
            stmt.from_collection = parse_table_name();
            stmt.from_alias = stmt.from_collection;
            if (is_keyword("AS")) {
                consume();
                if (peek().type == Token::Type::IDENTIFIER) {
                    stmt.from_alias = consume().value;
                } else {
                    throw std::runtime_error("Expected alias after AS");
                }
            } else if (peek().type == Token::Type::IDENTIFIER && !is_clause_boundary_word(to_upper_str(peek().value))) {
                stmt.from_alias = consume().value;
            }
        }

        stmt.joins = parse_join_clauses();
        if (!stmt.joins.empty()) {
            stmt.join_clause = stmt.joins[0];
        }
        stmt.where_clause = parse_where_clause();
        parse_group_by_clause(stmt.group_by_clause, stmt.group_by_exprs);
        stmt.having_clause = parse_having_clause();
        parse_order_by_clause(stmt.order_by_clause, stmt.order_by_items);
        parse_limit_offset_clause(stmt.limit_clause, stmt.offset_clause);
        stmt.drilldown_clause = parse_drilldown_clause();
    } else {
        // Check if this is genuinely a FROM-less SELECT or a syntax error like "SELECT * products"
        bool valid_end = (peek().type == Token::Type::EOI) ||
                         (peek().type == Token::Type::OPERATOR && (peek().value == ";" || peek().value == ")")) ||
                         (peek().type == Token::Type::KEYWORD &&
                          (peek().value == "UNION" || peek().value == "INTERSECT" ||
                           peek().value == "EXCEPT" || peek().value == "MINUS" ||
                           peek().value == "LIMIT" || peek().value == "OFFSET"));
        if (!valid_end) {
            expect(Token::Type::KEYWORD, "FROM");
        }
        stmt.has_from = false;
        parse_limit_offset_clause(stmt.limit_clause, stmt.offset_clause);
    }

    return stmt;
}

UpdateStatement Parser::parse_update_statement() {
    expect(Token::Type::KEYWORD, "UPDATE");
    auto table = parse_table_name();
    expect(Token::Type::KEYWORD, "SET");
    auto set = parse_set_clause();
    auto where = parse_where_clause();

    UpdateStatement stmt;
    stmt.collection_name = table;
    stmt.set_clause = std::move(set);
    stmt.where_clause = std::move(where);

    std::vector<std::pair<std::string, std::string>> unused_legacy;
    parse_order_by_clause(unused_legacy, stmt.order_by_items);
    std::optional<double> unused_offset;
    parse_limit_offset_clause(stmt.limit_clause, unused_offset);
    stmt.returning_fields = parse_returning_clause();
    return stmt;
}

DeleteStatement Parser::parse_delete_statement() {
    expect(Token::Type::KEYWORD, "DELETE");
    expect(Token::Type::KEYWORD, "FROM");
    auto table = parse_table_name();
    auto where = parse_where_clause();

    DeleteStatement stmt;
    stmt.collection_name = table;
    stmt.where_clause = std::move(where);

    std::vector<std::pair<std::string, std::string>> unused_legacy;
    parse_order_by_clause(unused_legacy, stmt.order_by_items);
    std::optional<double> unused_offset;
    parse_limit_offset_clause(stmt.limit_clause, unused_offset);
    stmt.returning_fields = parse_returning_clause();
    return stmt;
}

InsertStatement Parser::parse_insert_statement() {
    expect(Token::Type::KEYWORD, "INSERT");
    expect(Token::Type::KEYWORD, "INTO");
    auto table = parse_table_name();
    std::vector<std::string> columns;
    if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
        consume();
        columns = parse_column_list();
        expect(Token::Type::OPERATOR, ")");
    }

    InsertStatement stmt;
    stmt.collection_name = table;
    stmt.columns = std::move(columns);

    if (is_keyword("SELECT") || is_keyword("WITH")) {
        stmt.select_source = std::make_shared<SelectStatement>(parse_select_statement());
    } else if (to_upper_str(peek().value) == "DEFAULT" && to_upper_str(peek(1).value) == "VALUES") {
        consume(); // DEFAULT
        consume(); // VALUES
        stmt.value_rows.push_back({});
    } else {
        expect(Token::Type::KEYWORD, "VALUES");
        do {
            expect(Token::Type::OPERATOR, "(");
            auto row = parse_value_list();
            expect(Token::Type::OPERATOR, ")");
            if (stmt.values.empty()) {
                stmt.values = row;
            }
            stmt.value_rows.push_back(std::move(row));
            if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
                consume();
            } else {
                break;
            }
        } while (true);
    }

    // Optional ON CONFLICT [(cols)] DO NOTHING | DO UPDATE SET ...
    if (is_keyword("ON") && to_upper_str(peek(1).value) == "CONFLICT") {
        consume(); // ON
        consume(); // CONFLICT
        OnConflictClause oc;
        if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
            consume();
            oc.conflict_columns = parse_column_list();
            expect(Token::Type::OPERATOR, ")");
        }
        if (to_upper_str(peek().value) != "DO") {
            throw std::runtime_error("Expected DO in ON CONFLICT clause");
        }
        consume(); // DO
        if (to_upper_str(peek().value) == "NOTHING") {
            consume();
            oc.do_nothing = true;
        } else if (is_keyword("UPDATE")) {
            consume(); // UPDATE
            expect(Token::Type::KEYWORD, "SET");
            oc.do_update_set = parse_set_clause();
        } else {
            throw std::runtime_error("Expected NOTHING or UPDATE after ON CONFLICT DO");
        }
        stmt.on_conflict = std::move(oc);
    }

    stmt.returning_fields = parse_returning_clause();
    return stmt;
}

CreateTableStatement Parser::parse_create_table_statement() {
    // CREATE already consumed; expect TABLE
    if (to_upper_str(peek().value) != "TABLE") {
        throw std::runtime_error("Expected TABLE after CREATE");
    }
    consume(); // TABLE

    CreateTableStatement stmt;
    if (to_upper_str(peek().value) == "IF" && is_keyword("NOT", 1) && is_keyword("EXISTS", 2)) {
        consume();
        consume();
        consume();
        stmt.if_not_exists = true;
    }

    stmt.table_name = parse_table_name();
    expect(Token::Type::OPERATOR, "(");

    if (!(peek().type == Token::Type::OPERATOR && peek().value == ")")) {
        do {
            std::string first_upper = to_upper_str(peek().value);
            // Optional CONSTRAINT <name>
            if (first_upper == "CONSTRAINT") {
                consume();
                consume(); // constraint name
                first_upper = to_upper_str(peek().value);
            }

            if (first_upper == "PRIMARY" && to_upper_str(peek(1).value) == "KEY") {
                consume();
                consume();
                expect(Token::Type::OPERATOR, "(");
                auto cols = parse_column_list();
                expect(Token::Type::OPERATOR, ")");
                stmt.constraints.push_back(PrimaryKeyConstraint{std::move(cols)});
            } else if (first_upper == "FOREIGN" && to_upper_str(peek(1).value) == "KEY") {
                consume();
                consume();
                expect(Token::Type::OPERATOR, "(");
                auto cols = parse_column_list();
                expect(Token::Type::OPERATOR, ")");
                if (to_upper_str(peek().value) != "REFERENCES") {
                    throw std::runtime_error("Expected REFERENCES in FOREIGN KEY constraint");
                }
                consume();
                std::string ref_table = parse_table_name();
                expect(Token::Type::OPERATOR, "(");
                auto ref_cols = parse_column_list();
                expect(Token::Type::OPERATOR, ")");
                stmt.constraints.push_back(ForeignKeyConstraint{std::move(cols), ref_table, std::move(ref_cols)});
            } else if (first_upper == "UNIQUE" && peek(1).type == Token::Type::OPERATOR && peek(1).value == "(") {
                consume();
                expect(Token::Type::OPERATOR, "(");
                auto cols = parse_column_list();
                expect(Token::Type::OPERATOR, ")");
                for (auto& col_def : stmt.columns) {
                    if (std::find(cols.begin(), cols.end(), col_def.column_name) != cols.end()) {
                        col_def.unique = true;
                    }
                }
            } else {
                ColumnDefinition col;
                col.column_name = parse_identifier_or_keyword();
                col.data_type = to_upper_str(parse_identifier_or_keyword());
                // Optional type length/precision e.g. VARCHAR(255) or DECIMAL(10, 2)
                if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
                    consume();
                    while (peek().type != Token::Type::EOI &&
                           !(peek().type == Token::Type::OPERATOR && peek().value == ")")) {
                        consume();
                    }
                    expect(Token::Type::OPERATOR, ")");
                }
                // Column-level constraints
                while (peek().type != Token::Type::EOI &&
                       !(peek().type == Token::Type::OPERATOR && (peek().value == "," || peek().value == ")"))) {
                    std::string kw = to_upper_str(peek().value);
                    if (kw == "NOT" && is_keyword("NULL", 1)) {
                        consume();
                        consume();
                        col.not_null = true;
                    } else if (kw == "NULL") {
                        consume();
                    } else if (kw == "UNIQUE") {
                        consume();
                        col.unique = true;
                    } else if (kw == "PRIMARY" && to_upper_str(peek(1).value) == "KEY") {
                        consume();
                        consume();
                        col.primary_key = true;
                        col.not_null = true;
                        col.unique = true;
                    } else if (kw == "DEFAULT") {
                        consume();
                        col.col_default_expr = parse_expression();
                    } else if (kw == "REFERENCES") {
                        consume();
                        std::string ref_table = parse_table_name();
                        expect(Token::Type::OPERATOR, "(");
                        auto ref_cols = parse_column_list();
                        expect(Token::Type::OPERATOR, ")");
                        stmt.constraints.push_back(ForeignKeyConstraint{{col.column_name}, ref_table, std::move(ref_cols)});
                    } else {
                        break;
                    }
                }
                stmt.columns.push_back(std::move(col));
            }

            if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
                consume();
            } else {
                break;
            }
        } while (true);
    }

    expect(Token::Type::OPERATOR, ")");
    return stmt;
}

CreateIndexStatement Parser::parse_create_index_statement(bool is_unique) {
    if (to_upper_str(peek().value) != "INDEX") {
        throw std::runtime_error("Expected INDEX after CREATE");
    }
    consume(); // INDEX

    CreateIndexStatement stmt;
    stmt.is_unique = is_unique;

    if (to_upper_str(peek().value) == "IF" && is_keyword("NOT", 1) && is_keyword("EXISTS", 2)) {
        consume();
        consume();
        consume();
        stmt.if_not_exists = true;
    }

    if (!is_keyword("ON")) {
        stmt.index_name = parse_identifier_or_keyword();
    }
    expect(Token::Type::KEYWORD, "ON");
    stmt.table_name = parse_table_name();
    expect(Token::Type::OPERATOR, "(");
    stmt.columns = parse_column_list();
    expect(Token::Type::OPERATOR, ")");
    return stmt;
}

DropTableStatement Parser::parse_drop_table_statement() {
    expect(Token::Type::KEYWORD, "DROP");
    if (to_upper_str(peek().value) != "TABLE") {
        throw std::runtime_error("Expected TABLE after DROP");
    }
    consume(); // TABLE

    DropTableStatement stmt;
    if (to_upper_str(peek().value) == "IF" && is_keyword("EXISTS", 1)) {
        consume();
        consume();
        stmt.if_exists = true;
    }
    stmt.table_name = parse_table_name();
    return stmt;
}

TruncateTableStatement Parser::parse_truncate_table_statement() {
    expect(Token::Type::KEYWORD, "TRUNCATE");
    if (to_upper_str(peek().value) == "TABLE") {
        consume();
    }
    return TruncateTableStatement{parse_table_name()};
}

AlterTableStatement Parser::parse_alter_table_statement() {
    expect(Token::Type::KEYWORD, "ALTER");
    if (to_upper_str(peek().value) != "TABLE") {
        throw std::runtime_error("Expected TABLE after ALTER");
    }
    consume(); // TABLE

    AlterTableStatement stmt;
    stmt.table_name = parse_table_name();

    std::string action_kw = to_upper_str(peek().value);
    if (action_kw == "ADD") {
        consume();
        if (to_upper_str(peek().value) == "COLUMN") consume();
        stmt.action = AlterTableStatement::Action::ADD_COLUMN;
        stmt.column_def.column_name = parse_identifier_or_keyword();
        stmt.column_def.data_type = to_upper_str(parse_identifier_or_keyword());
        if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
            consume();
            while (peek().type != Token::Type::EOI &&
                   !(peek().type == Token::Type::OPERATOR && peek().value == ")")) {
                consume();
            }
            expect(Token::Type::OPERATOR, ")");
        }
        while (peek().type != Token::Type::EOI &&
               !(peek().type == Token::Type::OPERATOR && peek().value == ";")) {
            std::string kw = to_upper_str(peek().value);
            if (kw == "NOT" && is_keyword("NULL", 1)) {
                consume();
                consume();
                stmt.column_def.not_null = true;
            } else if (kw == "UNIQUE") {
                consume();
                stmt.column_def.unique = true;
            } else if (kw == "DEFAULT") {
                consume();
                stmt.column_def.col_default_expr = parse_expression();
            } else {
                break;
            }
        }
    } else if (action_kw == "DROP") {
        consume();
        if (to_upper_str(peek().value) == "COLUMN") consume();
        stmt.action = AlterTableStatement::Action::DROP_COLUMN;
        stmt.column_name = parse_identifier_or_keyword();
    } else if (action_kw == "RENAME") {
        consume();
        if (to_upper_str(peek().value) == "COLUMN") {
            consume();
            stmt.action = AlterTableStatement::Action::RENAME_COLUMN;
            stmt.column_name = parse_identifier_or_keyword();
            if (to_upper_str(peek().value) != "TO") {
                throw std::runtime_error("Expected TO in RENAME COLUMN");
            }
            consume();
            stmt.new_name = parse_identifier_or_keyword();
        } else if (to_upper_str(peek().value) == "TO") {
            consume();
            stmt.action = AlterTableStatement::Action::RENAME_TABLE;
            stmt.new_name = parse_table_name();
        } else {
            throw std::runtime_error("Expected COLUMN or TO after RENAME");
        }
    } else {
        throw std::runtime_error("Unsupported ALTER TABLE action: " + peek().value);
    }

    return stmt;
}

ShowTablesStatement Parser::parse_show_statement() {
    expect(Token::Type::KEYWORD, "SHOW");
    std::string what = to_upper_str(peek().value);
    if (what == "TABLES" || what == "COLLECTIONS") {
        consume();
        return ShowTablesStatement{};
    }
    throw std::runtime_error("Unsupported SHOW target: " + peek().value);
}

DescribeTableStatement Parser::parse_describe_statement() {
    std::string kw = to_upper_str(consume().value);
    if (kw != "DESCRIBE" && kw != "DESC") {
        throw std::runtime_error("Expected DESCRIBE or DESC");
    }
    return DescribeTableStatement{parse_table_name()};
}

TransactionStatement Parser::parse_transaction_statement() {
    std::string kw = to_upper_str(consume().value);
    TransactionStatement stmt;
    if (kw == "BEGIN" || kw == "START") {
        stmt.kind = TransactionStatement::Kind::BEGIN;
        std::string next = to_upper_str(peek().value);
        if (next == "TRANSACTION" || next == "WORK") {
            consume();
        } else if (kw == "START") {
            throw std::runtime_error("Expected TRANSACTION after START");
        }
    } else if (kw == "COMMIT") {
        stmt.kind = TransactionStatement::Kind::COMMIT;
        std::string next = to_upper_str(peek().value);
        if (next == "TRANSACTION" || next == "WORK") consume();
        if (peek().type == Token::Type::NUMERIC_LITERAL) {
            stmt.transaction_id = std::stoll(consume().value);
        }
    } else if (kw == "ROLLBACK") {
        stmt.kind = TransactionStatement::Kind::ROLLBACK;
        std::string next = to_upper_str(peek().value);
        if (next == "TRANSACTION" || next == "WORK") consume();
        if (peek().type == Token::Type::NUMERIC_LITERAL) {
            stmt.transaction_id = std::stoll(consume().value);
        }
    }
    return stmt;
}

std::shared_ptr<ExplainStatement> Parser::parse_explain_statement() {
    expect(Token::Type::KEYWORD, "EXPLAIN");
    auto exp = std::make_shared<ExplainStatement>();
    exp->inner = parse_statement();
    return exp;
}

std::vector<SelectItem> Parser::parse_returning_clause() {
    if (!is_keyword("RETURNING")) {
        return {};
    }
    consume(); // RETURNING
    return parse_select_list();
}

std::vector<SelectItem> Parser::parse_select_list() {
    std::vector<SelectItem> fields;

    // Preserve historical error message for "SELECT FROM products"
    if (is_keyword("FROM")) {
        consume();
        expect(Token::Type::KEYWORD, "FROM");
    }

    do {
        // Standalone '*'
        if (peek().type == Token::Type::OPERATOR && peek().value == "*") {
            consume();
            fields.push_back(std::string("*"));
        } else if (peek().type == Token::Type::IDENTIFIER &&
                   peek(1).type == Token::Type::OPERATOR && peek(1).value == "." &&
                   peek(2).type == Token::Type::OPERATOR && peek(2).value == "*") {
            // Qualified wildcard: table.*
            std::string tbl = consume().value;
            consume(); // '.'
            consume(); // '*'
            fields.push_back(tbl + ".*");
        } else {
            // Parse full expression (handles identifiers, aggregates, window functions, arithmetic, CASE, CAST, subqueries)
            size_t start_pos = pos;
            Expression expr = parse_expression();

            // Optional alias: [AS] alias
            std::string alias;
            if (is_keyword("AS")) {
                consume();
                alias = parse_identifier_or_keyword();
            } else if (peek().type == Token::Type::IDENTIFIER &&
                       !is_clause_boundary_word(to_upper_str(peek().value))) {
                alias = consume().value;
            }

            // Preserve legacy SelectItem representations when unaliased simple identifier or aggregate
            if (alias.empty()) {
                if (const auto* id = std::get_if<Identifier>(&expr)) {
                    fields.push_back(id->name);
                } else if (const auto* agg_ptr = std::get_if<std::shared_ptr<AggregateFunction>>(&expr)) {
                    fields.push_back(**agg_ptr);
                } else {
                    fields.push_back(SelectExpression{expr, "", expression_label(expr)});
                }
            } else {
                if (const auto* agg_ptr = std::get_if<std::shared_ptr<AggregateFunction>>(&expr)) {
                    AggregateFunction agg = **agg_ptr;
                    agg.alias = alias;
                    fields.push_back(std::move(agg));
                } else {
                    fields.push_back(SelectExpression{expr, alias, expression_label(expr)});
                }
            }
            (void)start_pos;
        }

        if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
            consume();
        } else {
            break;
        }
    } while (true);

    return fields;
}

AggregateFunction Parser::parse_aggregate_function() {
    auto func_token = consume();
    std::string func_name = to_upper_str(func_token.value);

    AggregateType type;
    if (func_name == "COUNT") type = AggregateType::COUNT;
    else if (func_name == "AVG") type = AggregateType::AVG;
    else if (func_name == "SUM") type = AggregateType::SUM;
    else if (func_name == "MIN") type = AggregateType::MIN;
    else if (func_name == "MAX") type = AggregateType::MAX;
    else if (func_name == "STDDEV" || func_name == "STDDEV_POP") type = AggregateType::STDDEV;
    else if (func_name == "STDDEV_SAMP") type = AggregateType::STDDEV_SAMP;
    else if (func_name == "VARIANCE" || func_name == "VAR_POP") type = AggregateType::VARIANCE;
    else if (func_name == "VAR_SAMP") type = AggregateType::VAR_SAMP;
    else if (func_name == "STRING_AGG" || func_name == "GROUP_CONCAT") type = AggregateType::STRING_AGG;
    else {
        throw std::runtime_error("Unknown aggregate function: " + func_name);
    }

    expect(Token::Type::OPERATOR, "(");

    AggregateFunction agg;
    agg.type = type;

    if (is_keyword("DISTINCT")) {
        consume();
        agg.distinct = true;
    } else if (is_keyword("ALL")) {
        consume();
    }

    if (peek().type == Token::Type::OPERATOR && peek().value == "*") {
        consume();
        if (type != AggregateType::COUNT) {
            throw std::runtime_error("'*' argument is only valid for COUNT");
        }
        expect(Token::Type::OPERATOR, ")");
        agg.field_name = std::nullopt;
        return agg;
    }

    Expression arg_expr = parse_expression();
    if (const auto* id = std::get_if<Identifier>(&arg_expr)) {
        agg.field_name = id->name;
    } else {
        agg.field_name = expression_label(arg_expr);
        agg.expr = std::move(arg_expr);
    }

    // Optional second delimiter argument for STRING_AGG(col, ', ')
    if (type == AggregateType::STRING_AGG && peek().type == Token::Type::OPERATOR && peek().value == ",") {
        consume();
        auto delim_tok = consume();
        if (delim_tok.type != Token::Type::STRING_LITERAL) {
            throw std::runtime_error("Expected string delimiter for STRING_AGG");
        }
        agg.delimiter = delim_tok.value;
    }

    expect(Token::Type::OPERATOR, ")");
    return agg;
}

WindowExpression Parser::parse_window_clause(const std::string& func_name, std::vector<Expression> args, bool star_arg) {
    expect(Token::Type::KEYWORD, "OVER");
    expect(Token::Type::OPERATOR, "(");

    WindowExpression win;
    win.func_name = func_name;
    win.args = std::move(args);
    win.star_arg = star_arg;

    if (is_keyword("PARTITION")) {
        consume();
        expect(Token::Type::KEYWORD, "BY");
        do {
            win.partition_by.push_back(parse_expression());
            if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
                consume();
            } else {
                break;
            }
        } while (true);
    }

    if (is_keyword("ORDER")) {
        std::vector<std::pair<std::string, std::string>> unused_legacy;
        parse_order_by_clause(unused_legacy, win.order_by);
    }

    expect(Token::Type::OPERATOR, ")");
    return win;
}

std::string Parser::parse_table_name() {
    auto tok = consume();
    if (tok.type != Token::Type::IDENTIFIER && tok.type != Token::Type::KEYWORD) {
        throw std::runtime_error("Expected table name but got " + tok.value);
    }
    return tok.value;
}

std::string Parser::parse_identifier_or_keyword() {
    auto tok = consume();
    if (tok.type != Token::Type::IDENTIFIER && tok.type != Token::Type::KEYWORD) {
        throw std::runtime_error("Expected identifier but got " + tok.value);
    }
    return tok.value;
}

std::vector<std::string> Parser::parse_column_list() {
    std::vector<std::string> columns;
    do {
        std::string col = parse_identifier_or_keyword();
        if (peek().type == Token::Type::OPERATOR && peek().value == ".") {
            consume();
            col += "." + parse_identifier_or_keyword();
        }
        columns.push_back(col);
        if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
            consume();
        } else {
            break;
        }
    } while (true);
    return columns;
}

std::vector<Expression> Parser::parse_value_list() {
    std::vector<Expression> values;
    do {
        values.push_back(parse_expression());
        if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
            consume();
        } else {
            break;
        }
    } while (true);
    return values;
}

std::optional<Expression> Parser::parse_where_clause() {
    if (is_keyword("WHERE")) {
        consume();
        return parse_expression();
    }
    return std::nullopt;
}

std::vector<std::pair<std::string, Expression>> Parser::parse_set_clause() {
    std::vector<std::pair<std::string, Expression>> set_clause;
    do {
        auto identifier = parse_identifier_or_keyword();
        expect(Token::Type::OPERATOR, "=");
        auto value_expr = parse_expression();
        set_clause.push_back({identifier, std::move(value_expr)});
        if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
            consume();
        } else {
            break;
        }
    } while (true);
    return set_clause;
}

void Parser::parse_group_by_clause(std::vector<std::string>& group_by_fields, std::vector<Expression>& group_by_exprs) {
    if (is_keyword("GROUP")) {
        consume();
        expect(Token::Type::KEYWORD, "BY");
        do {
            Expression expr = parse_expression();
            if (const auto* id = std::get_if<Identifier>(&expr)) {
                group_by_fields.push_back(id->name);
            } else {
                group_by_fields.push_back(expression_label(expr));
            }
            group_by_exprs.push_back(std::move(expr));
            if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
                consume();
            } else {
                break;
            }
        } while (true);
    }
}

std::optional<Expression> Parser::parse_having_clause() {
    if (is_keyword("HAVING")) {
        consume();
        return parse_expression();
    }
    return std::nullopt;
}

void Parser::parse_order_by_clause(std::vector<std::pair<std::string, std::string>>& legacy_order_by,
                                   std::vector<OrderByItem>& order_by_items) {
    if (is_keyword("ORDER")) {
        consume();
        expect(Token::Type::KEYWORD, "BY");
        do {
            Expression expr = parse_expression();
            bool descending = false;
            std::string direction = "ASC";
            if (is_keyword("ASC")) {
                consume();
                descending = false;
                direction = "ASC";
            } else if (is_keyword("DESC")) {
                consume();
                descending = true;
                direction = "DESC";
            }

            std::optional<bool> nulls_first;
            if (to_upper_str(peek().value) == "NULLS") {
                consume();
                std::string nf = to_upper_str(consume().value);
                if (nf == "FIRST") nulls_first = true;
                else if (nf == "LAST") nulls_first = false;
                else throw std::runtime_error("Expected FIRST or LAST after NULLS");
            }

            std::string field_label = expression_label(expr);
            legacy_order_by.push_back({field_label, direction});
            order_by_items.push_back(OrderByItem{std::move(expr), descending, nulls_first});

            if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
                consume();
            } else {
                break;
            }
        } while (true);
    }
}

void Parser::parse_limit_offset_clause(std::optional<double>& limit_clause, std::optional<double>& offset_clause) {
    // Allow LIMIT N [OFFSET M], LIMIT M, N, OFFSET M [LIMIT N], or OFFSET M ROWS FETCH FIRST/NEXT N ROWS ONLY
    for (int pass = 0; pass < 2; ++pass) {
        if (is_keyword("LIMIT") && !limit_clause.has_value()) {
            consume();
            auto token = consume();
            if (token.type != Token::Type::NUMERIC_LITERAL) {
                throw std::runtime_error("Expected numeric literal for LIMIT clause.");
            }
            double first_num = std::stod(token.value);
            if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
                // MySQL-style LIMIT offset, count
                consume();
                auto count_tok = consume();
                if (count_tok.type != Token::Type::NUMERIC_LITERAL) {
                    throw std::runtime_error("Expected numeric literal for LIMIT count.");
                }
                offset_clause = first_num;
                limit_clause = std::stod(count_tok.value);
            } else {
                limit_clause = first_num;
            }
        } else if (is_keyword("OFFSET") && !offset_clause.has_value()) {
            consume();
            auto token = consume();
            if (token.type != Token::Type::NUMERIC_LITERAL) {
                throw std::runtime_error("Expected numeric literal for OFFSET clause.");
            }
            offset_clause = std::stod(token.value);
            if (to_upper_str(peek().value) == "ROW" || to_upper_str(peek().value) == "ROWS") {
                consume();
            }
        } else if (to_upper_str(peek().value) == "FETCH" && !limit_clause.has_value()) {
            consume(); // FETCH
            std::string fn = to_upper_str(peek().value);
            if (fn == "FIRST" || fn == "NEXT") consume();
            auto token = consume();
            if (token.type != Token::Type::NUMERIC_LITERAL) {
                throw std::runtime_error("Expected numeric literal in FETCH clause.");
            }
            limit_clause = std::stod(token.value);
            if (to_upper_str(peek().value) == "ROW" || to_upper_str(peek().value) == "ROWS") consume();
            if (to_upper_str(peek().value) == "ONLY") consume();
        } else {
            break;
        }
    }
}

std::vector<JoinClause> Parser::parse_join_clauses() {
    std::vector<JoinClause> joins;
    while (auto jc = parse_join_clause()) {
        joins.push_back(std::move(*jc));
    }
    return joins;
}

std::optional<JoinClause> Parser::parse_join_clause() {
    // Implicit comma join: FROM a, b
    if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
        consume();
        JoinClause jc;
        jc.type = JoinType::CROSS;
        if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
            consume();
            jc.subquery = std::make_shared<SelectStatement>(parse_select_statement());
            expect(Token::Type::OPERATOR, ")");
            if (is_keyword("AS")) {
                consume();
                jc.join_alias = parse_identifier_or_keyword();
            } else if (peek().type == Token::Type::IDENTIFIER && !is_clause_boundary_word(to_upper_str(peek().value))) {
                jc.join_alias = consume().value;
            }
        } else {
            jc.collection_name = parse_table_name();
            jc.join_alias = jc.collection_name;
            if (is_keyword("AS")) {
                consume();
                jc.join_alias = parse_identifier_or_keyword();
            } else if (peek().type == Token::Type::IDENTIFIER && !is_clause_boundary_word(to_upper_str(peek().value))) {
                jc.join_alias = consume().value;
            }
        }
        return jc;
    }

    JoinType type = JoinType::INNER;
    bool is_join = false;
    bool is_natural = false;

    if (is_keyword("NATURAL")) {
        consume();
        is_natural = true;
        is_join = true;
    }

    if (peek().type == Token::Type::KEYWORD) {
        if (peek().value == "INNER" || peek().value == "LEFT" || peek().value == "RIGHT" ||
            peek().value == "FULL" || peek().value == "CROSS") {
            std::string join_kw = consume().value;
            if (join_kw == "INNER") type = JoinType::INNER;
            else if (join_kw == "LEFT") type = JoinType::LEFT;
            else if (join_kw == "RIGHT") type = JoinType::RIGHT;
            else if (join_kw == "FULL") type = JoinType::FULL;
            else if (join_kw == "CROSS") type = JoinType::CROSS;
            is_join = true;
            // Support optional OUTER keyword (LEFT OUTER JOIN, RIGHT OUTER JOIN, FULL OUTER JOIN)
            if (is_keyword("OUTER")) {
                consume();
            }
        }
    }

    if (is_keyword("JOIN")) {
        consume();
        is_join = true;
    } else if (is_join) {
        throw std::runtime_error("Expected JOIN keyword");
    }

    if (!is_join) {
        return std::nullopt;
    }

    JoinClause jc;
    jc.type = is_natural && type == JoinType::INNER ? JoinType::NATURAL : type;

    if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
        consume();
        jc.subquery = std::make_shared<SelectStatement>(parse_select_statement());
        expect(Token::Type::OPERATOR, ")");
        if (is_keyword("AS")) {
            consume();
            jc.join_alias = parse_identifier_or_keyword();
        } else if (peek().type == Token::Type::IDENTIFIER && !is_clause_boundary_word(to_upper_str(peek().value))) {
            jc.join_alias = consume().value;
        }
    } else {
        jc.collection_name = parse_table_name();
        jc.join_alias = jc.collection_name;
        if (is_keyword("AS")) {
            consume();
            if (peek().type == Token::Type::IDENTIFIER) {
                jc.join_alias = consume().value;
            } else {
                throw std::runtime_error("Expected alias after AS");
            }
        } else if (peek().type == Token::Type::IDENTIFIER && !is_clause_boundary_word(to_upper_str(peek().value))) {
            jc.join_alias = consume().value;
        }
    }

    if (jc.type == JoinType::CROSS || is_natural) {
        return jc;
    }

    if (is_keyword("USING")) {
        consume();
        expect(Token::Type::OPERATOR, "(");
        jc.using_columns = parse_column_list();
        expect(Token::Type::OPERATOR, ")");
        return jc;
    }

    expect(Token::Type::KEYWORD, "ON");
    jc.on_condition = parse_expression();
    return jc;
}

std::optional<UnionClause> Parser::parse_union_clause() {
    return std::nullopt;
}

std::optional<DrilldownClause> Parser::parse_drilldown_clause() {
    if (is_keyword("WITH")) {
        consume();
        expect(Token::Type::KEYWORD, "DRILLDOWN");
        expect(Token::Type::OPERATOR, "(");
        DrilldownClause clause;
        clause.fields = parse_column_list();
        expect(Token::Type::OPERATOR, ")");
        return clause;
    }
    return std::nullopt;
}

Expression Parser::parse_case_expression() {
    expect(Token::Type::KEYWORD, "CASE");
    CaseExpression c;

    // Simple CASE: CASE <operand> WHEN ...
    if (!is_keyword("WHEN")) {
        c.operand = parse_expression();
    }

    while (is_keyword("WHEN")) {
        consume(); // WHEN
        Expression when_expr = parse_expression();
        expect(Token::Type::KEYWORD, "THEN");
        Expression then_expr = parse_expression();
        c.when_clauses.push_back({std::move(when_expr), std::move(then_expr)});
    }

    if (c.when_clauses.empty()) {
        throw std::runtime_error("CASE expression requires at least one WHEN clause");
    }

    if (is_keyword("ELSE")) {
        consume();
        c.else_clause = parse_expression();
    }

    expect(Token::Type::KEYWORD, "END");
    return std::make_shared<CaseExpression>(std::move(c));
}

Expression Parser::parse_cast_expression() {
    expect(Token::Type::KEYWORD, "CAST");
    expect(Token::Type::OPERATOR, "(");
    Expression val = parse_expression();
    expect(Token::Type::KEYWORD, "AS");
    std::string target_type = to_upper_str(parse_identifier_or_keyword());
    // Optional length e.g. CAST(x AS VARCHAR(20))
    if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
        consume();
        while (peek().type != Token::Type::EOI &&
               !(peek().type == Token::Type::OPERATOR && peek().value == ")")) {
            consume();
        }
        expect(Token::Type::OPERATOR, ")");
    }
    expect(Token::Type::OPERATOR, ")");
    return std::make_shared<CastExpression>(CastExpression{std::move(val), target_type});
}

Expression Parser::parse_expression(int precedence) {
    Expression left;

    // Prefix unary NOT (precedence 3: tighter than AND/OR, looser than comparisons)
    if (is_keyword("NOT")) {
        consume();
        if (is_keyword("EXISTS")) {
            consume();
            expect(Token::Type::OPERATOR, "(");
            auto sub = std::make_shared<SelectStatement>(parse_select_statement());
            expect(Token::Type::OPERATOR, ")");
            left = std::make_shared<ExistsExpression>(ExistsExpression{std::move(sub), true});
        } else {
            auto operand = parse_expression(3);
            left = std::make_shared<UnaryExpression>(UnaryExpression{"NOT", std::move(operand)});
        }
    } else if (is_keyword("EXISTS")) {
        consume();
        expect(Token::Type::OPERATOR, "(");
        auto sub = std::make_shared<SelectStatement>(parse_select_statement());
        expect(Token::Type::OPERATOR, ")");
        left = std::make_shared<ExistsExpression>(ExistsExpression{std::move(sub), false});
    } else {
        left = parse_primary_expression();
    }

    while (true) {
        // IS [NOT] NULL (precedence 4)
        if (is_keyword("IS") && 4 > precedence) {
            consume();
            bool negated = false;
            if (is_keyword("NOT")) {
                consume();
                negated = true;
            }
            expect(Token::Type::KEYWORD, "NULL");
            left = std::make_shared<IsNullExpression>(IsNullExpression{std::move(left), negated});
            continue;
        }

        // [NOT] BETWEEN low AND high (precedence 4)
        if ((is_keyword("BETWEEN") || (is_keyword("NOT") && is_keyword("BETWEEN", 1))) && 4 > precedence) {
            bool negated = false;
            if (is_keyword("NOT")) {
                consume();
                negated = true;
            }
            expect(Token::Type::KEYWORD, "BETWEEN");
            auto lower = parse_expression(5);
            expect(Token::Type::KEYWORD, "AND");
            auto upper = parse_expression(5);
            left = std::make_shared<BetweenExpression>(BetweenExpression{std::move(left), std::move(lower), std::move(upper), negated});
            continue;
        }

        // [NOT] IN (list | subquery) (precedence 4)
        if ((is_keyword("IN") || (is_keyword("NOT") && is_keyword("IN", 1))) && 4 > precedence) {
            bool negated = false;
            if (is_keyword("NOT")) {
                consume();
                negated = true;
            }
            expect(Token::Type::KEYWORD, "IN");
            expect(Token::Type::OPERATOR, "(");
            InExpression in_expr;
            in_expr.value = std::move(left);
            in_expr.negated = negated;
            if (is_keyword("SELECT") || is_keyword("WITH")) {
                in_expr.subquery = std::make_shared<SelectStatement>(parse_select_statement());
            } else if (!(peek().type == Token::Type::OPERATOR && peek().value == ")")) {
                do {
                    in_expr.list.push_back(parse_expression());
                    if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
                        consume();
                    } else {
                        break;
                    }
                } while (true);
            }
            expect(Token::Type::OPERATOR, ")");
            left = std::make_shared<InExpression>(std::move(in_expr));
            continue;
        }

        // NOT LIKE / NOT ILIKE (precedence 4)
        if (is_keyword("NOT") && (is_keyword("LIKE", 1) || is_keyword("ILIKE", 1)) && 4 > precedence) {
            consume(); // NOT
            std::string like_op = consume().value;
            auto right = parse_expression(4);
            auto bin = std::make_shared<BinaryExpression>(BinaryExpression{std::move(left), like_op, std::move(right)});
            left = std::make_shared<UnaryExpression>(UnaryExpression{"NOT", std::move(bin)});
            continue;
        }

        auto op = peek().value;
        int new_precedence = 0;
        if (peek().type == Token::Type::KEYWORD && op == "OR") new_precedence = 1;
        else if (peek().type == Token::Type::KEYWORD && op == "AND") new_precedence = 2;
        else if (op == "=" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=" ||
                 (peek().type == Token::Type::KEYWORD && (op == "LIKE" || op == "ILIKE"))) new_precedence = 4;
        else if (op == "+" || op == "-" || op == "||") new_precedence = 5;
        else if (op == "*" || op == "/") new_precedence = 6;

        if (new_precedence == 0 || new_precedence <= precedence) break;

        consume();
        auto right = parse_expression(new_precedence);
        if (op == "AND" || op == "OR") {
            left = std::make_shared<LogicalExpression>(LogicalExpression{std::move(left), op, std::move(right)});
        } else {
            left = std::make_shared<BinaryExpression>(BinaryExpression{std::move(left), op, std::move(right)});
        }
    }

    return left;
}

Expression Parser::parse_primary_expression() {
    // CASE ... END
    if (is_keyword("CASE")) {
        return parse_case_expression();
    }

    // CAST(expr AS type)
    if (is_keyword("CAST")) {
        return parse_cast_expression();
    }

    // CURRENT_DATE / CURRENT_TIME / CURRENT_TIMESTAMP (niladic SQL functions)
    if (is_keyword("CURRENT_DATE") || is_keyword("CURRENT_TIME") || is_keyword("CURRENT_TIMESTAMP")) {
        std::string fn_name = consume().value;
        if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
            consume();
            expect(Token::Type::OPERATOR, ")");
        }
        return std::make_shared<FunctionExpression>(FunctionExpression{fn_name, {}});
    }

    // INTERVAL N unit
    if (is_keyword("INTERVAL")) {
        consume();
        auto amount = consume();
        if (amount.type != Token::Type::NUMERIC_LITERAL) {
            throw std::runtime_error("Expected numeric literal after INTERVAL");
        }
        auto unit = consume();
        if (unit.type != Token::Type::IDENTIFIER && unit.type != Token::Type::KEYWORD) {
            throw std::runtime_error("Expected unit after INTERVAL value");
        }
        return IntervalLiteral{std::stod(amount.value), to_lower_str(unit.value)};
    }

    // Aggregate functions (and windowed aggregates when followed by OVER)
    if (peek().type == Token::Type::KEYWORD && is_aggregate_keyword(peek().value) &&
        peek(1).type == Token::Type::OPERATOR && peek(1).value == "(") {
        AggregateFunction agg = parse_aggregate_function();
        if (is_keyword("OVER")) {
            std::string fn_name;
            switch (agg.type) {
                case AggregateType::COUNT: fn_name = "COUNT"; break;
                case AggregateType::SUM: fn_name = "SUM"; break;
                case AggregateType::AVG: fn_name = "AVG"; break;
                case AggregateType::MIN: fn_name = "MIN"; break;
                case AggregateType::MAX: fn_name = "MAX"; break;
                case AggregateType::STDDEV: fn_name = "STDDEV"; break;
                case AggregateType::STDDEV_SAMP: fn_name = "STDDEV_SAMP"; break;
                case AggregateType::VARIANCE: fn_name = "VARIANCE"; break;
                case AggregateType::VAR_SAMP: fn_name = "VAR_SAMP"; break;
                case AggregateType::STRING_AGG: fn_name = "STRING_AGG"; break;
            }
            std::vector<Expression> win_args;
            bool star = !agg.field_name.has_value() && !agg.expr.has_value();
            if (agg.expr.has_value()) {
                win_args.push_back(*agg.expr);
            } else if (agg.field_name.has_value()) {
                win_args.push_back(Identifier{*agg.field_name});
            }
            return std::make_shared<WindowExpression>(parse_window_clause(fn_name, std::move(win_args), star));
        }
        return std::make_shared<AggregateFunction>(std::move(agg));
    }

    // Keyword functions: NOW(), EXTRACT(part FROM expr), DATE/TIME literals & functions, LEFT()/RIGHT()
    if (peek().type == Token::Type::KEYWORD && is_function_keyword(peek().value)) {
        std::string fn_name = consume().value;

        if (fn_name == "NOW") {
            expect(Token::Type::OPERATOR, "(");
            expect(Token::Type::OPERATOR, ")");
            return std::make_shared<FunctionExpression>(FunctionExpression{fn_name, {}});
        }

        if (fn_name == "EXTRACT") {
            expect(Token::Type::OPERATOR, "(");
            auto part_tok = consume();
            if (part_tok.type != Token::Type::IDENTIFIER && part_tok.type != Token::Type::KEYWORD) {
                throw std::runtime_error("Expected date part in EXTRACT");
            }
            std::string part = to_lower_str(part_tok.value);
            expect(Token::Type::KEYWORD, "FROM");
            auto value_expr = parse_expression();
            expect(Token::Type::OPERATOR, ")");
            std::vector<Expression> args;
            args.push_back(Literal{part});
            args.push_back(std::move(value_expr));
            return std::make_shared<FunctionExpression>(FunctionExpression{fn_name, std::move(args)});
        }

        if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
            consume();
            std::vector<Expression> args;
            if (!(peek().type == Token::Type::OPERATOR && peek().value == ")")) {
                do {
                    args.push_back(parse_expression());
                    if (peek().type == Token::Type::OPERATOR && peek().value == ",") consume();
                    else break;
                } while (true);
            }
            expect(Token::Type::OPERATOR, ")");
            return std::make_shared<FunctionExpression>(FunctionExpression{fn_name, std::move(args)});
        }

        auto token = consume();
        if (token.type != Token::Type::STRING_LITERAL) {
            throw std::runtime_error("Expected a string literal after " + fn_name);
        }
        if (fn_name == "DATE") {
            if (auto date = parse_date_string(token.value)) return Literal{*date};
            throw std::runtime_error("Invalid DATE format: " + token.value);
        }
        if (fn_name == "TIME") {
            if (auto time = parse_time_string(token.value)) return Literal{*time};
            throw std::runtime_error("Invalid TIME format: " + token.value);
        }
        throw std::runtime_error("Unsupported function keyword in literal form: " + fn_name);
    }

    if (peek().type == Token::Type::KEYWORD && (peek().value == "DATETIME" || peek().value == "TIMESTAMP")) {
        std::string keyword = consume().value;
        auto token = consume();
        if (token.type != Token::Type::STRING_LITERAL) {
            throw std::runtime_error("Expected a string literal after " + keyword);
        }
        if (keyword == "DATETIME") {
            if (auto dt = parse_datetime_string(token.value)) return Literal{*dt};
            throw std::runtime_error("Invalid DATETIME format: " + token.value);
        } else {
            if (auto ts = try_parse_timestamp(token.value)) return Literal{*ts};
            throw std::runtime_error("Invalid TIMESTAMP format: " + token.value);
        }
    }

    // Unary minus
    if (peek().type == Token::Type::OPERATOR && peek().value == "-") {
        consume();
        if (peek().type == Token::Type::NUMERIC_LITERAL) {
            return Literal{-std::stod(consume().value)};
        }
        return std::make_shared<UnaryExpression>(UnaryExpression{"-", parse_expression(7)});
    }

    // Unary plus
    if (peek().type == Token::Type::OPERATOR && peek().value == "+") {
        consume();
        if (peek().type == Token::Type::NUMERIC_LITERAL) {
            return Literal{std::stod(consume().value)};
        }
        return std::make_shared<UnaryExpression>(UnaryExpression{"+", parse_expression(7)});
    }

    auto token = consume();
    if (token.type == Token::Type::IDENTIFIER) {
        // General scalar or window function call: FUNC(args...) [OVER (...)]
        if (peek().type == Token::Type::OPERATOR && peek().value == "(") {
            std::string fn_upper = to_upper_str(token.value);
            consume(); // '('
            std::vector<Expression> args;
            if (fn_upper == "POSITION") {
                // Standard SQL: POSITION(substr IN str)
                Expression sub = parse_expression();
                expect(Token::Type::KEYWORD, "IN");
                Expression str = parse_expression();
                args.push_back(std::move(sub));
                args.push_back(std::move(str));
            } else if (!(peek().type == Token::Type::OPERATOR && peek().value == ")")) {
                do {
                    args.push_back(parse_expression());
                    if (peek().type == Token::Type::OPERATOR && peek().value == ",") {
                        consume();
                    } else {
                        break;
                    }
                } while (true);
            }
            expect(Token::Type::OPERATOR, ")");

            if (is_keyword("OVER")) {
                return std::make_shared<WindowExpression>(parse_window_clause(fn_upper, std::move(args), false));
            }
            return std::make_shared<FunctionExpression>(FunctionExpression{fn_upper, std::move(args)});
        }

        if (peek().type == Token::Type::OPERATOR && peek().value == ".") {
            consume();
            auto next_token = consume();
            if (next_token.type != Token::Type::IDENTIFIER && next_token.type != Token::Type::KEYWORD) {
                throw std::runtime_error("Expected identifier after '.'");
            }
            return Identifier{token.value + "." + next_token.value};
        }
        return Identifier{token.value};
    } else if (token.type == Token::Type::NUMERIC_LITERAL) {
        return Literal{std::stod(token.value)};
    } else if (token.type == Token::Type::STRING_LITERAL) {
        // A quoted text stays a text. TIMESTAMP '...' makes a time, and comparisons with a
        // time column still read the text as one (executor_common).
        return Literal{token.value};
    } else if (token.type == Token::Type::KEYWORD && token.value == "TRUE") {
        return Literal{true};
    } else if (token.type == Token::Type::KEYWORD && token.value == "FALSE") {
        return Literal{false};
    } else if (token.type == Token::Type::KEYWORD && token.value == "NULL") {
        return Literal{Null{}};
    } else if (token.type == Token::Type::PARAM_PLACEHOLDER) {
        return ParameterExpression{param_index++};
    } else if (token.type == Token::Type::OPERATOR && token.value == "(") {
        // Scalar subquery: (SELECT ...)
        if (is_keyword("SELECT") || is_keyword("WITH")) {
            auto sub = std::make_shared<SelectStatement>(parse_select_statement());
            expect(Token::Type::OPERATOR, ")");
            return std::make_shared<SubqueryExpression>(SubqueryExpression{std::move(sub)});
        }
        auto expr = parse_expression();
        expect(Token::Type::OPERATOR, ")");
        return expr;
    }

    LOG_ERROR("Parse error: Unexpected token in expression: " + token.value);
    throw std::runtime_error("Unexpected token in expression");
}

// --- Helper methods ---

void Parser::expect_end_of_statement() {
    while (peek().type == Token::Type::OPERATOR && peek().value == ";") {
        consume();
    }
    if (peek().type != Token::Type::EOI) {
        throw std::runtime_error("Unexpected '" + peek().value +
                                 "' after the end of the statement; send one statement per query");
    }
}

Token Parser::peek(size_t offset) {
    if (pos + offset >= tokens.size()) {
        return Token{Token::Type::EOI, ""};
    }
    return tokens[pos + offset];
}

Token Parser::consume() {
    if (pos >= tokens.size()) {
        return Token{Token::Type::EOI, ""};
    }
    return tokens[pos++];
}

bool Parser::is_keyword(const std::string& kw, size_t offset) {
    Token t = peek(offset);
    return t.type == Token::Type::KEYWORD && t.value == kw;
}

bool Parser::match_keyword(const std::string& kw) {
    if (is_keyword(kw)) {
        consume();
        return true;
    }
    return false;
}

void Parser::expect(Token::Type type, const std::string& value) {
    auto token = consume();
    if (token.type != type || (!value.empty() && token.value != value)) {
        std::string error_msg = "Expected token " + value + " but got " + token.value;
        LOG_ERROR("Parse error: " + error_msg);
        throw std::runtime_error(error_msg);
    }
}

} // namespace Query
} // namespace TissDB
