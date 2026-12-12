#include "executor_update.h"
#include "executor_common.h"
#include <algorithm>
#include <stdexcept>

namespace TissDB {
namespace Query {

QueryResult execute_update_statement(Storage::LSMTree& storage_engine, const UpdateStatement& update_stmt, const std::vector<Literal>& params) {
    for (const auto& set_pair : update_stmt.set_clause) {
        if (set_pair.first == "_id") {
            throw std::runtime_error("_id cannot be changed with UPDATE; insert a new document instead.");
        }
    }

    EvalContext eval_ctx{&storage_engine, nullptr, nullptr, "", ""};
    auto all_docs = storage_engine.scan(update_stmt.collection_name);

    // Filter matching documents
    std::vector<Document> matched_docs;
    for (const auto& doc : all_docs) {
        if (!update_stmt.where_clause || evaluate_expression(*update_stmt.where_clause, doc, params, &eval_ctx)) {
            matched_docs.push_back(doc);
        }
    }

    // Optional ORDER BY and LIMIT
    if (!update_stmt.order_by_items.empty()) {
        sort_documents(matched_docs, update_stmt.order_by_items, params, &eval_ctx, nullptr);
    }
    if (update_stmt.limit_clause.has_value()) {
        if (*update_stmt.limit_clause < 0) throw std::runtime_error("LIMIT must not be negative.");
        size_t max_rows = static_cast<size_t>(*update_stmt.limit_clause);
        if (matched_docs.size() > max_rows) matched_docs.resize(max_rows);
    }

    int updated_count = 0;
    std::vector<Document> returned_docs;

    for (auto& doc : matched_docs) {
        Document original_doc = doc;
        for (const auto& set_pair : update_stmt.set_clause) {
            const std::string& field_to_update = set_pair.first;
            const Expression& value_expr = set_pair.second;

            Literal new_literal = evaluate_update_expression(value_expr, original_doc, params, &eval_ctx);
            Value new_val = literal_to_value(new_literal);

            auto it = std::find_if(doc.elements.begin(), doc.elements.end(),
                                   [&](const Element& elem) { return elem.key == field_to_update; });

            if (it != doc.elements.end()) {
                it->value = std::move(new_val);
            } else {
                doc.elements.push_back({field_to_update, std::move(new_val)});
            }
        }
        storage_engine.put(update_stmt.collection_name, doc.id, doc);
        updated_count++;
        if (!update_stmt.returning_fields.empty()) {
            returned_docs.push_back(project_document(doc, update_stmt.returning_fields, params, &eval_ctx));
        }
    }

    if (!update_stmt.returning_fields.empty()) {
        return returned_docs;
    }

    Document result_doc;
    result_doc.id = "summary";
    result_doc.elements.push_back({"updated_count", static_cast<double>(updated_count)});
    return {result_doc};
}

} // namespace Query
} // namespace TissDB
