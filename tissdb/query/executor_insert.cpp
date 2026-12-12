#include "executor_insert.h"
#include "executor_common.h"
#include "executor_select.h"
#include <stdexcept>
#include <chrono>
#include <random>
#include <algorithm>

namespace TissDB {
namespace Query {

namespace {

std::string generate_random_id() {
    static thread_local std::mt19937_64 gen(
        static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count()));
    std::uniform_int_distribution<long long> distrib(1, 9000000000000000000LL);
    return std::to_string(distrib(gen));
}

std::string literal_to_doc_id(const Literal& id_literal) {
    if (const auto* id_str = std::get_if<std::string>(&id_literal)) {
        return *id_str;
    }
    if (const auto* id_num = std::get_if<double>(&id_literal)) {
        std::string text = std::to_string(*id_num);
        text.erase(text.find_last_not_of('0') + 1);
        if (!text.empty() && text.back() == '.') text.pop_back();
        return text;
    }
    throw std::runtime_error("_id must be a string or a number.");
}

} // anonymous namespace

QueryResult execute_insert_statement(Storage::LSMTree& storage_engine, InsertStatement insert_stmt, const std::vector<Literal>& params) {
    EvalContext eval_ctx{&storage_engine, nullptr, nullptr, "", ""};

    // Build rows to insert as vectors of (key, value) pairs
    struct PendingDoc {
        Document doc;
        bool explicit_id = false;
    };
    std::vector<PendingDoc> pending_docs;

    if (insert_stmt.select_source) {
        auto selected_rows = execute_select_statement_with_context(storage_engine, *insert_stmt.select_source, params, &eval_ctx);
        for (const auto& src_doc : selected_rows) {
            PendingDoc pd;
            pd.doc.id = generate_random_id();
            if (insert_stmt.columns.empty()) {
                pd.doc.elements = src_doc.elements;
            } else {
                if (insert_stmt.columns.size() != src_doc.elements.size()) {
                    throw std::runtime_error("Column count does not match SELECT column count.");
                }
                for (size_t i = 0; i < insert_stmt.columns.size(); ++i) {
                    const auto& col_name = insert_stmt.columns[i];
                    const Value& val = src_doc.elements[i].value;
                    if (col_name == "_id") {
                        pd.doc.id = literal_to_doc_id(value_to_literal(val));
                        if (pd.doc.id.empty()) throw std::runtime_error("_id must not be empty.");
                        pd.explicit_id = true;
                    } else {
                        pd.doc.elements.push_back({col_name, val});
                    }
                }
            }
            pending_docs.push_back(std::move(pd));
        }
    } else {
        std::vector<std::vector<Expression>> rows = insert_stmt.value_rows;
        if (rows.empty()) {
            rows.push_back(insert_stmt.values);
        }

        for (const auto& val_row : rows) {
            PendingDoc pd;
            pd.doc.id = generate_random_id();

            std::vector<std::string> col_names = insert_stmt.columns;
            if (col_names.empty() && !val_row.empty()) {
                // Omitted column list: assign positional column names col_0, col_1, ...
                for (size_t i = 0; i < val_row.size(); ++i) {
                    col_names.push_back("col_" + std::to_string(i));
                }
            }

            if (col_names.size() != val_row.size()) {
                throw std::runtime_error("Column count does not match value count.");
            }

            for (size_t i = 0; i < col_names.size(); ++i) {
                const auto& col_name = col_names[i];
                const Expression& value_expr = val_row[i];

                if (col_name == "_id") {
                    if (pd.explicit_id) {
                        throw std::runtime_error("Column _id is given more than once.");
                    }
                    Literal id_literal = evaluate_update_expression(value_expr, pd.doc, params, &eval_ctx);
                    pd.doc.id = literal_to_doc_id(id_literal);
                    if (pd.doc.id.empty()) {
                        throw std::runtime_error("_id must not be empty.");
                    }
                    pd.explicit_id = true;
                    continue;
                }

                Literal resolved_literal = evaluate_update_expression(value_expr, pd.doc, params, &eval_ctx);
                pd.doc.elements.push_back({col_name, literal_to_value(resolved_literal)});
            }

            pending_docs.push_back(std::move(pd));
        }
    }

    int inserted_count = 0;
    std::string last_inserted_id;
    std::vector<Document> returned_docs;

    for (auto& pd : pending_docs) {
        bool conflict_found = false;
        Document existing_doc;

        if (pd.explicit_id) {
            auto existing = storage_engine.get(insert_stmt.collection_name, pd.doc.id);
            if (existing && *existing) {
                conflict_found = true;
                existing_doc = **existing;
            }
        }

        if (conflict_found) {
            if (!insert_stmt.on_conflict.has_value()) {
                throw std::runtime_error("A document with _id '" + pd.doc.id + "' already exists in '" +
                                         insert_stmt.collection_name + "'; use UPDATE to change it.");
            }
            const auto& oc = *insert_stmt.on_conflict;
            if (oc.do_nothing) {
                continue;
            }
            // ON CONFLICT DO UPDATE SET ...
            Document updated_doc = existing_doc;
            for (const auto& [field_name, value_expr] : oc.do_update_set) {
                if (field_name == "_id") {
                    throw std::runtime_error("_id cannot be changed in ON CONFLICT DO UPDATE.");
                }
                Value new_val = literal_to_value(evaluate_update_expression(value_expr, existing_doc, params, &eval_ctx));
                auto it = std::find_if(updated_doc.elements.begin(), updated_doc.elements.end(),
                                       [&](const Element& e) { return e.key == field_name; });
                if (it != updated_doc.elements.end()) {
                    it->value = std::move(new_val);
                } else {
                    updated_doc.elements.push_back({field_name, std::move(new_val)});
                }
            }
            storage_engine.put(insert_stmt.collection_name, updated_doc.id, updated_doc);
            inserted_count++;
            last_inserted_id = updated_doc.id;
            if (!insert_stmt.returning_fields.empty()) {
                returned_docs.push_back(project_document(updated_doc, insert_stmt.returning_fields, params, &eval_ctx));
            }
            continue;
        }

        storage_engine.put(insert_stmt.collection_name, pd.doc.id, pd.doc);
        inserted_count++;
        last_inserted_id = pd.doc.id;
        if (!insert_stmt.returning_fields.empty()) {
            returned_docs.push_back(project_document(pd.doc, insert_stmt.returning_fields, params, &eval_ctx));
        }
    }

    if (!insert_stmt.returning_fields.empty()) {
        return returned_docs;
    }

    Document result_doc;
    result_doc.id = "summary";
    result_doc.elements.push_back({"inserted_count", static_cast<double>(inserted_count)});
    result_doc.elements.push_back({"inserted_id", last_inserted_id});
    return {result_doc};
}

} // namespace Query
} // namespace TissDB
