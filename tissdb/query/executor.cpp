#include "executor.h"
#include "executor_select.h"
#include "executor_insert.h"
#include "executor_update.h"
#include "executor_delete.h"
#include "executor_sparql.h"
#include "executor_common.h"
#include "../storage/lsm_tree.h"
#include "../common/schema.h"
#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

namespace TissDB {
namespace Query {

namespace {

FieldType sql_type_to_field_type(const std::string& data_type) {
    if (data_type == "INT" || data_type == "INTEGER" || data_type == "BIGINT" ||
        data_type == "SMALLINT" || data_type == "TINYINT" || data_type == "FLOAT" ||
        data_type == "DOUBLE" || data_type == "REAL" || data_type == "NUMERIC" ||
        data_type == "DECIMAL" || data_type == "NUMBER") {
        return FieldType::Number;
    }
    if (data_type == "BOOL" || data_type == "BOOLEAN") {
        return FieldType::Boolean;
    }
    if (data_type == "DATE") return FieldType::Date;
    if (data_type == "TIME") return FieldType::Time;
    if (data_type == "DATETIME") return FieldType::DateTime;
    if (data_type == "TIMESTAMP") return FieldType::Timestamp;
    if (data_type == "BLOB" || data_type == "BINARY" || data_type == "VARBINARY") return FieldType::Binary;
    if (data_type == "JSON" || data_type == "OBJECT") return FieldType::Object;
    if (data_type == "ARRAY") return FieldType::Array;
    return FieldType::String; // VARCHAR, CHAR, TEXT, STRING, etc.
}

std::string value_type_name(const Value& v) {
    if (std::holds_alternative<std::nullptr_t>(v)) return "NULL";
    if (std::holds_alternative<std::string>(v)) return "STRING";
    if (std::holds_alternative<Number>(v)) return "NUMBER";
    if (std::holds_alternative<Boolean>(v)) return "BOOLEAN";
    if (std::holds_alternative<Date>(v)) return "DATE";
    if (std::holds_alternative<Time>(v)) return "TIME";
    if (std::holds_alternative<DateTime>(v)) return "DATETIME";
    if (std::holds_alternative<Timestamp>(v)) return "TIMESTAMP";
    if (std::holds_alternative<BinaryData>(v)) return "BINARY";
    if (std::holds_alternative<std::shared_ptr<Array>>(v)) return "ARRAY";
    if (std::holds_alternative<std::shared_ptr<Object>>(v)) return "OBJECT";
    return "UNKNOWN";
}

bool collection_exists(const Storage::LSMTree& storage, const std::string& name) {
    auto names = storage.list_collections();
    return std::find(names.begin(), names.end(), name) != names.end();
}

QueryResult execute_create_table(Storage::LSMTree& storage, const CreateTableStatement& stmt) {
    if (collection_exists(storage, stmt.table_name)) {
        if (stmt.if_not_exists) {
            Document doc;
            doc.id = "summary";
            doc.elements.push_back({"table", stmt.table_name});
            doc.elements.push_back({"created", false});
            return {doc};
        }
        throw std::runtime_error("Table '" + stmt.table_name + "' already exists.");
    }

    Schema schema;
    std::vector<std::string> unique_cols;
    for (const auto& col : stmt.columns) {
        schema.add_field(col.column_name, sql_type_to_field_type(col.data_type), col.not_null, col.unique);
        if (col.primary_key) {
            schema.set_primary_key(col.column_name);
        }
        if (col.unique || col.primary_key) {
            unique_cols.push_back(col.column_name);
        }
    }

    for (const auto& constraint : stmt.constraints) {
        if (const auto* pk = std::get_if<PrimaryKeyConstraint>(&constraint)) {
            if (!pk->columns.empty()) {
                schema.set_primary_key(pk->columns[0]);
                unique_cols.push_back(pk->columns[0]);
            }
        } else if (const auto* fk = std::get_if<ForeignKeyConstraint>(&constraint)) {
            if (!fk->columns.empty() && !fk->foreign_columns.empty()) {
                schema.add_foreign_key(fk->columns[0], fk->foreign_table, fk->foreign_columns[0]);
            }
        }
    }

    storage.create_collection(stmt.table_name, schema);

    for (const auto& col : unique_cols) {
        if (!storage.has_index(stmt.table_name, {col})) {
            storage.create_index(stmt.table_name, {col}, true);
        }
    }

    Document doc;
    doc.id = "summary";
    doc.elements.push_back({"table", stmt.table_name});
    doc.elements.push_back({"created", true});
    return {doc};
}

QueryResult execute_drop_table(Storage::LSMTree& storage, const DropTableStatement& stmt) {
    if (!collection_exists(storage, stmt.table_name)) {
        if (stmt.if_exists) {
            Document doc;
            doc.id = "summary";
            doc.elements.push_back({"table", stmt.table_name});
            doc.elements.push_back({"dropped", false});
            return {doc};
        }
        throw std::runtime_error("Table '" + stmt.table_name + "' does not exist.");
    }

    storage.delete_collection(stmt.table_name);
    Document doc;
    doc.id = "summary";
    doc.elements.push_back({"table", stmt.table_name});
    doc.elements.push_back({"dropped", true});
    return {doc};
}

QueryResult execute_truncate_table(Storage::LSMTree& storage, const TruncateTableStatement& stmt) {
    if (!collection_exists(storage, stmt.table_name)) {
        throw std::runtime_error("Table '" + stmt.table_name + "' does not exist.");
    }
    auto docs = storage.scan(stmt.table_name);
    for (const auto& d : docs) {
        storage.del(stmt.table_name, d.id);
    }
    Document doc;
    doc.id = "summary";
    doc.elements.push_back({"table", stmt.table_name});
    doc.elements.push_back({"truncated_count", static_cast<double>(docs.size())});
    return {doc};
}

QueryResult execute_alter_table(Storage::LSMTree& storage, const AlterTableStatement& stmt, const std::vector<Literal>& params) {
    if (!collection_exists(storage, stmt.table_name)) {
        throw std::runtime_error("Table '" + stmt.table_name + "' does not exist.");
    }

    EvalContext eval_ctx{&storage, nullptr, nullptr, "", ""};
    auto docs = storage.scan(stmt.table_name);

    if (stmt.action == AlterTableStatement::Action::ADD_COLUMN) {
        Value default_val{std::nullptr_t{}};
        if (stmt.column_def.col_default_expr.has_value()) {
            Document empty_doc;
            default_val = resolve_expression_to_value(*stmt.column_def.col_default_expr, empty_doc, params, &eval_ctx);
        }
        for (auto& d : docs) {
            if (!get_value_from_doc(d, stmt.column_def.column_name)) {
                d.elements.push_back({stmt.column_def.column_name, default_val});
                storage.put(stmt.table_name, d.id, d);
            }
        }
        if (stmt.column_def.unique && !storage.has_index(stmt.table_name, {stmt.column_def.column_name})) {
            storage.create_index(stmt.table_name, {stmt.column_def.column_name}, true);
        }
    } else if (stmt.action == AlterTableStatement::Action::DROP_COLUMN) {
        for (auto& d : docs) {
            auto old_size = d.elements.size();
            d.elements.erase(std::remove_if(d.elements.begin(), d.elements.end(),
                                            [&](const Element& e) { return e.key == stmt.column_name; }),
                             d.elements.end());
            if (d.elements.size() != old_size) {
                storage.put(stmt.table_name, d.id, d);
            }
        }
    } else if (stmt.action == AlterTableStatement::Action::RENAME_COLUMN) {
        for (auto& d : docs) {
            bool changed = false;
            for (auto& e : d.elements) {
                if (e.key == stmt.column_name) {
                    e.key = stmt.new_name;
                    changed = true;
                }
            }
            if (changed) {
                storage.put(stmt.table_name, d.id, d);
            }
        }
    } else if (stmt.action == AlterTableStatement::Action::RENAME_TABLE) {
        if (collection_exists(storage, stmt.new_name)) {
            throw std::runtime_error("Table '" + stmt.new_name + "' already exists.");
        }
        storage.create_collection(stmt.new_name, Schema{});
        for (const auto& d : docs) {
            storage.put(stmt.new_name, d.id, d);
        }
        storage.delete_collection(stmt.table_name);
    }

    Document doc;
    doc.id = "summary";
    doc.elements.push_back({"table", stmt.action == AlterTableStatement::Action::RENAME_TABLE ? stmt.new_name : stmt.table_name});
    doc.elements.push_back({"altered", true});
    return {doc};
}

QueryResult execute_create_index(Storage::LSMTree& storage, const CreateIndexStatement& stmt) {
    if (!collection_exists(storage, stmt.table_name)) {
        throw std::runtime_error("Table '" + stmt.table_name + "' does not exist.");
    }
    bool already = storage.has_index(stmt.table_name, stmt.columns);
    if (already && stmt.if_not_exists) {
        Document doc;
        doc.id = "summary";
        doc.elements.push_back({"table", stmt.table_name});
        doc.elements.push_back({"created", false});
        return {doc};
    }
    storage.create_index(stmt.table_name, stmt.columns, stmt.is_unique);
    Document doc;
    doc.id = "summary";
    doc.elements.push_back({"table", stmt.table_name});
    doc.elements.push_back({"index", stmt.index_name});
    doc.elements.push_back({"created", true});
    return {doc};
}

QueryResult execute_show_tables(Storage::LSMTree& storage) {
    auto names = storage.list_collections();
    std::sort(names.begin(), names.end());
    QueryResult res;
    for (size_t i = 0; i < names.size(); ++i) {
        Document d;
        d.id = std::to_string(i);
        d.elements.push_back({"table_name", names[i]});
        res.push_back(std::move(d));
    }
    return res;
}

QueryResult execute_describe_table(Storage::LSMTree& storage, const DescribeTableStatement& stmt) {
    if (!collection_exists(storage, stmt.table_name)) {
        throw std::runtime_error("Table '" + stmt.table_name + "' does not exist.");
    }
    auto docs = storage.scan(stmt.table_name);
    std::map<std::string, std::string> field_types;
    field_types["_id"] = "STRING";
    for (const auto& doc : docs) {
        for (const auto& elem : doc.elements) {
            if (!field_types.count(elem.key) || field_types[elem.key] == "NULL") {
                field_types[elem.key] = value_type_name(elem.value);
            }
        }
    }
    QueryResult res;
    size_t idx = 0;
    for (const auto& [col, type] : field_types) {
        Document d;
        d.id = std::to_string(idx++);
        d.elements.push_back({"field", col});
        d.elements.push_back({"type", type});
        res.push_back(std::move(d));
    }
    return res;
}

QueryResult execute_transaction(Storage::LSMTree& storage, const TransactionStatement& stmt) {
    Document doc;
    doc.id = "summary";
    if (stmt.kind == TransactionStatement::Kind::BEGIN) {
        auto tid = storage.begin_transaction();
        doc.elements.push_back({"status", std::string("BEGIN")});
        doc.elements.push_back({"transaction_id", static_cast<double>(tid)});
    } else if (stmt.kind == TransactionStatement::Kind::COMMIT) {
        bool ok = stmt.transaction_id.has_value()
                      ? storage.commit_transaction(static_cast<Transactions::TransactionID>(*stmt.transaction_id))
                      : true;
        doc.elements.push_back({"status", std::string("COMMIT")});
        doc.elements.push_back({"success", ok});
    } else if (stmt.kind == TransactionStatement::Kind::ROLLBACK) {
        bool ok = stmt.transaction_id.has_value()
                      ? storage.rollback_transaction(static_cast<Transactions::TransactionID>(*stmt.transaction_id))
                      : true;
        doc.elements.push_back({"status", std::string("ROLLBACK")});
        doc.elements.push_back({"success", ok});
    }
    return {doc};
}

QueryResult execute_explain(Storage::LSMTree& storage, const ExplainStatement& stmt) {
    Document plan;
    plan.id = "plan";
    if (const auto* sel = std::get_if<SelectStatement>(&stmt.inner)) {
        plan.elements.push_back({"statement", std::string("SELECT")});
        if (sel->union_clause) {
            std::string op_name = sel->union_clause->op == SetOpType::INTERSECT ? "INTERSECT"
                                  : (sel->union_clause->op == SetOpType::EXCEPT ? "EXCEPT" : "UNION");
            plan.elements.push_back({"operation", op_name + (sel->union_clause->all ? " ALL" : "")});
        } else {
            plan.elements.push_back({"source", sel->from_subquery ? std::string("SUBQUERY") : sel->from_collection});
            std::string scan_type = sel->has_from ? "FULL SCAN" : "CONSTANT";
            if (sel->has_from && !sel->from_subquery && sel->where_clause && sel->joins.empty()) {
                std::map<std::string, std::string> conds;
                extract_equality_conditions(*sel->where_clause, conds);
                for (const auto& idx_fields : storage.get_available_indexes(sel->from_collection)) {
                    bool all_match = true;
                    for (const auto& f : idx_fields) {
                        if (!conds.count(f)) { all_match = false; break; }
                    }
                    if (all_match) { scan_type = "INDEX LOOKUP"; break; }
                }
            }
            plan.elements.push_back({"access", scan_type});
            plan.elements.push_back({"joins", static_cast<double>(sel->joins.size())});
            plan.elements.push_back({"filter", sel->where_clause.has_value()});
            plan.elements.push_back({"group_by", !sel->group_by_clause.empty()});
            plan.elements.push_back({"having", sel->having_clause.has_value()});
            plan.elements.push_back({"distinct", sel->distinct});
            plan.elements.push_back({"sort", !sel->order_by_items.empty()});
            if (sel->limit_clause) plan.elements.push_back({"limit", *sel->limit_clause});
            if (sel->offset_clause) plan.elements.push_back({"offset", *sel->offset_clause});
        }
    } else if (std::holds_alternative<InsertStatement>(stmt.inner)) {
        plan.elements.push_back({"statement", std::string("INSERT")});
    } else if (std::holds_alternative<UpdateStatement>(stmt.inner)) {
        plan.elements.push_back({"statement", std::string("UPDATE")});
    } else if (std::holds_alternative<DeleteStatement>(stmt.inner)) {
        plan.elements.push_back({"statement", std::string("DELETE")});
    } else {
        plan.elements.push_back({"statement", std::string("DDL/UTILITY")});
    }
    return {plan};
}

} // anonymous namespace

Executor::Executor(Storage::LSMTree& storage) : storage_engine(storage) {}

QueryResult Executor::execute(const AST& ast, const std::vector<Literal>& params) {
    if (auto* select_stmt = std::get_if<SelectStatement>(&ast)) {
        return execute_select_statement(storage_engine, *select_stmt, params);
    } else if (auto* insert_stmt = std::get_if<InsertStatement>(&ast)) {
        return execute_insert_statement(storage_engine, *insert_stmt, params);
    } else if (auto* update_stmt = std::get_if<UpdateStatement>(&ast)) {
        return execute_update_statement(storage_engine, *update_stmt, params);
    } else if (auto* delete_stmt = std::get_if<DeleteStatement>(&ast)) {
        return execute_delete_statement(storage_engine, *delete_stmt, params);
    } else if (auto* create_table_stmt = std::get_if<CreateTableStatement>(&ast)) {
        return execute_create_table(storage_engine, *create_table_stmt);
    } else if (auto* drop_table_stmt = std::get_if<DropTableStatement>(&ast)) {
        return execute_drop_table(storage_engine, *drop_table_stmt);
    } else if (auto* truncate_stmt = std::get_if<TruncateTableStatement>(&ast)) {
        return execute_truncate_table(storage_engine, *truncate_stmt);
    } else if (auto* alter_stmt = std::get_if<AlterTableStatement>(&ast)) {
        return execute_alter_table(storage_engine, *alter_stmt, params);
    } else if (auto* create_index_stmt = std::get_if<CreateIndexStatement>(&ast)) {
        return execute_create_index(storage_engine, *create_index_stmt);
    } else if (std::holds_alternative<ShowTablesStatement>(ast)) {
        return execute_show_tables(storage_engine);
    } else if (auto* desc_stmt = std::get_if<DescribeTableStatement>(&ast)) {
        return execute_describe_table(storage_engine, *desc_stmt);
    } else if (auto* txn_stmt = std::get_if<TransactionStatement>(&ast)) {
        return execute_transaction(storage_engine, *txn_stmt);
    } else if (auto* explain_ptr = std::get_if<std::shared_ptr<ExplainStatement>>(&ast)) {
        return execute_explain(storage_engine, **explain_ptr);
    } else if (auto* sparql_stmt = std::get_if<SparqlSelectStatement>(&ast)) {
        return execute_sparql_select_statement(storage_engine, *sparql_stmt);
    }
    return {};
}

} // namespace Query
} // namespace TissDB
