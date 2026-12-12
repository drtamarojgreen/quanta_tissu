#pragma once

#include <string>
#include <vector>
#include <variant>
#include <optional>
#include <memory>
#include <map>
#include "../common/document.h"
#include "../common/rdf.h"

namespace TissDB {
namespace Query {

// Represents a literal value in a query
struct Null {};
using Literal = std::variant<std::string, double, bool, Null, Date, Time, DateTime, TissDB::Timestamp>;

// Forward-declare recursive types
struct BinaryExpression;
struct LogicalExpression;
struct FunctionExpression;
struct BetweenExpression;
struct UnaryExpression;
struct IsNullExpression;
struct InExpression;
struct CaseExpression;
struct CastExpression;
struct SubqueryExpression;
struct ExistsExpression;
struct AggregateFunction;
struct WindowExpression;
struct SelectStatement;

struct IntervalLiteral {
    double value;
    std::string unit;
};

// Represents a column identifier
struct Identifier {
    std::string name;
};

// Represents a parameter placeholder '?' in a query.
struct ParameterExpression {
    // The zero-based index of the parameter in the parameter list.
    size_t index;
};

// The Expression variant represents any kind of expression in SQL clauses
using Expression = std::variant<
    Identifier,
    Literal,
    IntervalLiteral,
    ParameterExpression,
    std::shared_ptr<BinaryExpression>,
    std::shared_ptr<LogicalExpression>,
    std::shared_ptr<FunctionExpression>,
    std::shared_ptr<BetweenExpression>,
    std::shared_ptr<UnaryExpression>,
    std::shared_ptr<IsNullExpression>,
    std::shared_ptr<InExpression>,
    std::shared_ptr<CaseExpression>,
    std::shared_ptr<CastExpression>,
    std::shared_ptr<SubqueryExpression>,
    std::shared_ptr<ExistsExpression>,
    std::shared_ptr<AggregateFunction>,
    std::shared_ptr<WindowExpression>
>;

// Represents a binary expression (e.g., field = 'value', price > 100, a + b, s1 || s2)
struct BinaryExpression {
    Expression left;
    std::string op;
    Expression right;
};

// Represents a logical expression (e.g., ... AND ..., ... OR ...)
struct LogicalExpression {
    Expression left;
    std::string op;
    Expression right;
};

// Represents a unary expression (e.g., NOT expr, -expr, +expr)
struct UnaryExpression {
    std::string op;
    Expression operand;
};

struct FunctionExpression {
    std::string name;
    std::vector<Expression> args;
};

struct BetweenExpression {
    Expression value;
    Expression lower;
    Expression upper;
    bool negated = false;
};

struct IsNullExpression {
    Expression value;
    bool negated = false; // true for IS NOT NULL
};

struct InExpression {
    Expression value;
    std::vector<Expression> list;
    std::shared_ptr<SelectStatement> subquery;
    bool negated = false; // true for NOT IN
};

struct CaseExpression {
    std::optional<Expression> operand; // present for simple CASE expr WHEN ...
    std::vector<std::pair<Expression, Expression>> when_clauses;
    std::optional<Expression> else_clause;
};

struct CastExpression {
    Expression value;
    std::string target_type;
};

struct SubqueryExpression {
    std::shared_ptr<SelectStatement> subquery;
};

struct ExistsExpression {
    std::shared_ptr<SelectStatement> subquery;
    bool negated = false;
};

struct OrderByItem {
    Expression expr;
    bool descending = false;
    std::optional<bool> nulls_first; // nullopt = default ordering
};

// Represents the type of an aggregate function
enum class AggregateType {
    COUNT,
    AVG,
    SUM,
    MIN,
    MAX,
    STDDEV,
    STDDEV_SAMP,
    VARIANCE,
    VAR_SAMP,
    STRING_AGG
};

// Represents an aggregate function call
struct AggregateFunction {
    AggregateType type;
    // The field to aggregate on. nullopt represents '*' for COUNT(*).
    std::optional<std::string> field_name;
    bool distinct = false;
    std::optional<Expression> expr; // optional complex argument e.g. SUM(price * stock)
    std::string alias;
    std::string delimiter = ","; // for STRING_AGG / GROUP_CONCAT
};

// Represents a window function call: FUNC(...) OVER ([PARTITION BY ...] [ORDER BY ...])
struct WindowExpression {
    std::string func_name;
    std::vector<Expression> args;
    bool star_arg = false;
    std::vector<Expression> partition_by;
    std::vector<OrderByItem> order_by;
};

// Represents an arbitrary expression (or aliased column) in a SELECT list
struct SelectExpression {
    Expression expr;
    std::string alias;
    std::string raw_label;
};

using SelectItem = std::variant<std::string, AggregateFunction, SelectExpression>;

// Represents a join type
enum class JoinType {
    INNER,
    LEFT,
    RIGHT,
    FULL,
    CROSS,
    NATURAL
};

// Represents a join clause
struct JoinClause {
    std::string collection_name; // The right-hand side collection to join with
    std::string join_alias;
    JoinType type = JoinType::INNER;
    Expression on_condition; // The ON clause expression
    std::vector<std::string> using_columns; // Optional USING (col1, col2)
    std::shared_ptr<SelectStatement> subquery; // Optional derived table in JOIN
};

enum class SetOpType {
    UNION,
    INTERSECT,
    EXCEPT
};

// Represents a set operation clause (UNION, INTERSECT, EXCEPT)
struct UnionClause {
    std::shared_ptr<SelectStatement> left_select;
    std::shared_ptr<SelectStatement> right_select;
    bool all = false; // true for ALL, false for DISTINCT
    SetOpType op = SetOpType::UNION;
};

// Represents a drilldown clause
struct DrilldownClause {
    std::vector<std::string> fields;
};

// Represents a Common Table Expression: WITH name AS (SELECT ...)
struct CommonTableExpression {
    std::string name;
    std::shared_ptr<SelectStatement> query;
};

// Represents a TissQL SELECT statement.
struct SelectStatement {
    std::vector<SelectItem> fields;
    std::string from_collection;
    std::string from_alias;
    std::optional<Expression> where_clause;
    std::vector<std::string> group_by_clause;
    std::vector<std::pair<std::string, std::string>> order_by_clause;
    std::optional<double> limit_clause;

    // Optional JOIN, set operation, and DRILLDOWN clauses
    std::optional<JoinClause> join_clause;
    std::optional<UnionClause> union_clause;
    std::optional<DrilldownClause> drilldown_clause;

    // Extended standard SQL clauses
    bool distinct = false;
    bool has_from = true;
    std::shared_ptr<SelectStatement> from_subquery;
    std::vector<JoinClause> joins;
    std::optional<Expression> having_clause;
    std::vector<Expression> group_by_exprs;
    std::vector<OrderByItem> order_by_items;
    std::optional<double> offset_clause;
    std::vector<CommonTableExpression> ctes;
};

// Represents an ON CONFLICT clause in INSERT (UPSERT)
struct OnConflictClause {
    std::vector<std::string> conflict_columns;
    bool do_nothing = false;
    std::vector<std::pair<std::string, Expression>> do_update_set;
};

// Represents a TissQL UPDATE statement.
struct UpdateStatement {
    std::string collection_name;
    std::vector<std::pair<std::string, Expression>> set_clause;
    std::optional<Expression> where_clause;
    std::vector<OrderByItem> order_by_items;
    std::optional<double> limit_clause;
    std::vector<SelectItem> returning_fields;
};

// Represents a TissQL DELETE statement.
struct DeleteStatement {
    std::string collection_name;
    std::optional<Expression> where_clause;
    std::vector<OrderByItem> order_by_items;
    std::optional<double> limit_clause;
    std::vector<SelectItem> returning_fields;
};

// Represents a TissQL INSERT statement.
struct InsertStatement {
    std::string collection_name;
    std::vector<std::string> columns;
    std::vector<Expression> values;
    std::vector<std::vector<Expression>> value_rows; // multi-row VALUES (...), (...)
    std::shared_ptr<SelectStatement> select_source;  // INSERT INTO ... SELECT ...
    std::optional<OnConflictClause> on_conflict;
    std::vector<SelectItem> returning_fields;
};

// Represents a column definition in a CREATE TABLE / ALTER TABLE statement
struct ColumnDefinition {
    std::string column_name;
    std::string data_type;
    bool not_null = false;
    bool unique = false;
    bool primary_key = false;
    std::optional<Expression> col_default_expr;
};

// Represents a primary key constraint
struct PrimaryKeyConstraint {
    std::vector<std::string> columns;
};

// Represents a foreign key constraint
struct ForeignKeyConstraint {
    std::vector<std::string> columns;
    std::string foreign_table;
    std::vector<std::string> foreign_columns;
};

// Represents a constraint in a CREATE TABLE statement
using Constraint = std::variant<PrimaryKeyConstraint, ForeignKeyConstraint>;

// Represents a TissQL CREATE TABLE statement
struct CreateTableStatement {
    std::string table_name;
    std::vector<ColumnDefinition> columns;
    std::vector<Constraint> constraints;
    bool if_not_exists = false;
};

struct DropTableStatement {
    std::string table_name;
    bool if_exists = false;
};

struct TruncateTableStatement {
    std::string table_name;
};

struct AlterTableStatement {
    enum class Action {
        ADD_COLUMN,
        DROP_COLUMN,
        RENAME_COLUMN,
        RENAME_TABLE
    };
    std::string table_name;
    Action action = Action::ADD_COLUMN;
    ColumnDefinition column_def;
    std::string column_name;
    std::string new_name;
};

struct CreateIndexStatement {
    std::string index_name;
    std::string table_name;
    std::vector<std::string> columns;
    bool is_unique = false;
    bool if_not_exists = false;
};

struct ShowTablesStatement {};

struct DescribeTableStatement {
    std::string table_name;
};

struct TransactionStatement {
    enum class Kind {
        BEGIN,
        COMMIT,
        ROLLBACK
    };
    Kind kind = Kind::BEGIN;
    std::optional<int64_t> transaction_id;
};

struct ExplainStatement;

// --- SPARQL ---

// A SPARQL variable (?name or $name), stored without the sigil. Blank nodes in a
// query pattern act as variables and are stored as "_:label", which cannot clash
// with variable names and is never projected by SELECT *.
struct SparqlVariable {
    std::string name;
};

// A position in a triple pattern: either a variable or a concrete RDF term.
using SparqlPatternTerm = std::variant<SparqlVariable, Rdf::Term>;

struct SparqlTriplePattern {
    SparqlPatternTerm subject;
    SparqlPatternTerm predicate;
    SparqlPatternTerm object;
};

// An expression inside FILTER(...).
struct SparqlExpression {
    enum class Kind {
        TERM,      // a constant RDF term
        VARIABLE,  // a variable reference
        UNARY,     // op applied to args[0] ("!")
        BINARY,    // args[0] op args[1] ("||", "&&", "=", "!=", "<", ">", "<=", ">=")
        FUNCTION   // built-in call; op holds the upper-cased function name
    };
    Kind kind = Kind::TERM;
    std::string op;
    Rdf::Term term;
    std::string variable;
    std::vector<std::shared_ptr<SparqlExpression>> args;
};

struct SparqlGroupPattern;

// One element of a group graph pattern. Elements are evaluated left to right:
// a TRIPLES element is joined with the solutions so far, and an OPTIONAL element
// is left-joined (solutions it cannot extend are kept unchanged).
struct SparqlGroupElement {
    enum class Kind { TRIPLES, OPTIONAL };
    Kind kind = Kind::TRIPLES;
    std::vector<SparqlTriplePattern> triples;  // TRIPLES: a basic graph pattern
    std::shared_ptr<SparqlGroupPattern> group; // OPTIONAL: the optional group
};

// A { ... } group. Its filters restrict the whole group's solutions; for an
// OPTIONAL group they instead decide whether the optional part matches.
struct SparqlGroupPattern {
    std::vector<SparqlGroupElement> elements;
    std::vector<std::shared_ptr<SparqlExpression>> filters;
};

struct SparqlOrderCondition {
    std::string variable;
    bool descending = false;
};

// Represents a SPARQL SELECT query over the database's RDF triples.
struct SparqlSelectStatement {
    std::map<std::string, std::string> prefixes; // prefix label (without ':') -> namespace IRI
    std::string base;
    bool distinct = false;
    bool select_all = false;            // SELECT *
    std::vector<std::string> variables; // projected variables when !select_all
    SparqlGroupPattern where;
    std::vector<SparqlOrderCondition> order_by;
    std::optional<size_t> limit;
    std::optional<size_t> offset;
};

// The Abstract Syntax Tree (AST) for a query.
using AST = std::variant<
    SelectStatement,
    UpdateStatement,
    DeleteStatement,
    InsertStatement,
    CreateTableStatement,
    DropTableStatement,
    TruncateTableStatement,
    AlterTableStatement,
    CreateIndexStatement,
    ShowTablesStatement,
    DescribeTableStatement,
    TransactionStatement,
    std::shared_ptr<ExplainStatement>,
    SparqlSelectStatement
>;

struct ExplainStatement {
    AST inner;
};

} // namespace Query
} // namespace TissDB
