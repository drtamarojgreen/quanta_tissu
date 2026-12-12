#include "executor_delete.h"
#include "executor_common.h"
#include <stdexcept>

namespace TissDB {
namespace Query {

QueryResult execute_delete_statement(Storage::LSMTree& storage_engine, const DeleteStatement& delete_stmt, const std::vector<Literal>& params) {
    EvalContext eval_ctx{&storage_engine, nullptr, nullptr, "", ""};
    auto all_docs = storage_engine.scan(delete_stmt.collection_name);

    std::vector<Document> matched_docs;
    for (const auto& doc : all_docs) {
        if (!delete_stmt.where_clause || evaluate_expression(*delete_stmt.where_clause, doc, params, &eval_ctx)) {
            matched_docs.push_back(doc);
        }
    }

    if (!delete_stmt.order_by_items.empty()) {
        sort_documents(matched_docs, delete_stmt.order_by_items, params, &eval_ctx, nullptr);
    }
    if (delete_stmt.limit_clause.has_value()) {
        if (*delete_stmt.limit_clause < 0) throw std::runtime_error("LIMIT must not be negative.");
        size_t max_rows = static_cast<size_t>(*delete_stmt.limit_clause);
        if (matched_docs.size() > max_rows) matched_docs.resize(max_rows);
    }

    int deleted_count = 0;
    std::vector<Document> returned_docs;

    for (const auto& doc : matched_docs) {
        if (!delete_stmt.returning_fields.empty()) {
            returned_docs.push_back(project_document(doc, delete_stmt.returning_fields, params, &eval_ctx));
        }
        storage_engine.del(delete_stmt.collection_name, doc.id);
        deleted_count++;
    }

    if (!delete_stmt.returning_fields.empty()) {
        return returned_docs;
    }

    Document result_doc;
    result_doc.id = "summary";
    result_doc.elements.push_back({"deleted_count", static_cast<double>(deleted_count)});
    return {result_doc};
}

} // namespace Query
} // namespace TissDB
