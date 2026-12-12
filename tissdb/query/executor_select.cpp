#include "executor_select.h"
#include "executor_common.h"
#include "join_algorithms.h"
#include "../common/checksum.h"
#include <iostream>
#include <sstream>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <iomanip>
#include <map>
#include <set>
#include <unordered_map>

namespace TissDB {
namespace Query {

namespace {

// Visitor for creating a string representation of a Value variant for group by keys.
struct GroupKeyVisitor {
    std::stringstream& ss;
    void operator()(const std::string& s) const { ss << s; }
    void operator()(const Number& n) const { ss << n; }
    void operator()(const Boolean& b) const { ss << (b ? "true" : "false"); }
    void operator()(const Date& d) const {
        ss << std::setfill('0') << std::setw(4) << d.year << "-"
           << std::setw(2) << static_cast<int>(d.month) << "-"
           << std::setw(2) << static_cast<int>(d.day);
    }
    void operator()(const Time& t) const {
        ss << std::setfill('0') << std::setw(2) << static_cast<int>(t.hour) << ":"
           << std::setw(2) << static_cast<int>(t.minute) << ":"
           << std::setw(2) << static_cast<int>(t.second);
    }
    void operator()(const DateTime& dt) const {
        ss << std::chrono::duration_cast<std::chrono::milliseconds>(dt.time_since_epoch()).count();
    }
    void operator()(const TissDB::Timestamp& ts) const {
        ss << ts.microseconds_since_epoch_utc;
    }
    void operator()(const BinaryData& bd) const {
        ss << "hash:" << TissDB::Common::crc32(bd.data(), bd.size());
    }
    void operator()(const std::vector<TissDB::Element>&) const {
        ss << "[sub_document]";
    }
    void operator()(std::nullptr_t) const { ss << "NULL"; }
    void operator()(const std::shared_ptr<TissDB::Array>&) const { ss << "[array]"; }
    void operator()(const std::shared_ptr<TissDB::Object>&) const { ss << "[object]"; }
};

std::string document_values_key(const Document& doc) {
    std::string key;
    for (size_t i = 0; i < doc.elements.size(); ++i) {
        if (i > 0) key += "\x1F";
        key += value_to_canonical_key(doc.elements[i].value);
    }
    return key;
}

// Recursively collect all AggregateFunction nodes inside an Expression
void collect_aggregates_from_expr(const Expression& expr, std::map<std::string, AggregateFunction>& out) {
    if (const auto* agg = std::get_if<std::shared_ptr<AggregateFunction>>(&expr)) {
        out[get_aggregate_result_key(**agg)] = **agg;
    } else if (const auto* bin = std::get_if<std::shared_ptr<BinaryExpression>>(&expr)) {
        collect_aggregates_from_expr((*bin)->left, out);
        collect_aggregates_from_expr((*bin)->right, out);
    } else if (const auto* log = std::get_if<std::shared_ptr<LogicalExpression>>(&expr)) {
        collect_aggregates_from_expr((*log)->left, out);
        collect_aggregates_from_expr((*log)->right, out);
    } else if (const auto* un = std::get_if<std::shared_ptr<UnaryExpression>>(&expr)) {
        collect_aggregates_from_expr((*un)->operand, out);
    } else if (const auto* fn = std::get_if<std::shared_ptr<FunctionExpression>>(&expr)) {
        for (const auto& a : (*fn)->args) collect_aggregates_from_expr(a, out);
    } else if (const auto* btw = std::get_if<std::shared_ptr<BetweenExpression>>(&expr)) {
        collect_aggregates_from_expr((*btw)->value, out);
        collect_aggregates_from_expr((*btw)->lower, out);
        collect_aggregates_from_expr((*btw)->upper, out);
    } else if (const auto* isnull = std::get_if<std::shared_ptr<IsNullExpression>>(&expr)) {
        collect_aggregates_from_expr((*isnull)->value, out);
    } else if (const auto* in_e = std::get_if<std::shared_ptr<InExpression>>(&expr)) {
        collect_aggregates_from_expr((*in_e)->value, out);
        for (const auto& item : (*in_e)->list) collect_aggregates_from_expr(item, out);
    } else if (const auto* ce = std::get_if<std::shared_ptr<CaseExpression>>(&expr)) {
        if ((*ce)->operand) collect_aggregates_from_expr(*(*ce)->operand, out);
        for (const auto& [w, t] : (*ce)->when_clauses) {
            collect_aggregates_from_expr(w, out);
            collect_aggregates_from_expr(t, out);
        }
        if ((*ce)->else_clause) collect_aggregates_from_expr(*(*ce)->else_clause, out);
    } else if (const auto* cast_e = std::get_if<std::shared_ptr<CastExpression>>(&expr)) {
        collect_aggregates_from_expr((*cast_e)->value, out);
    }
}

Document qualify_single_doc(const Document& doc, const std::string& alias) {
    bool already_qualified = false;
    for (const auto& elem : doc.elements) {
        if (elem.key.find('.') != std::string::npos) {
            already_qualified = true;
            break;
        }
    }
    if (already_qualified || alias.empty()) {
        return doc;
    }
    Document qdoc;
    qdoc.id = doc.id;
    qdoc.elements.push_back({alias + "._id", doc.id});
    for (const auto& elem : doc.elements) {
        qdoc.elements.push_back({alias + "." + elem.key, elem.value});
    }
    return qdoc;
}

void compute_window_functions(std::vector<Document>& rows,
                              const std::vector<SelectItem>& fields,
                              const std::vector<Literal>& params,
                              const EvalContext* ctx) {
    if (rows.empty()) return;

    for (const auto& item : fields) {
        const auto* sel_expr = std::get_if<SelectExpression>(&item);
        if (!sel_expr) continue;
        const auto* win_ptr = std::get_if<std::shared_ptr<WindowExpression>>(&sel_expr->expr);
        if (!win_ptr) continue;

        const WindowExpression& win = **win_ptr;
        std::string out_key = !sel_expr->alias.empty() ? sel_expr->alias : sel_expr->raw_label;

        // Group row indices by partition key
        std::map<std::string, std::vector<size_t>> partitions;
        for (size_t i = 0; i < rows.size(); ++i) {
            std::string pkey;
            for (size_t p = 0; p < win.partition_by.size(); ++p) {
                if (p > 0) pkey += "\x1F";
                Value pv = resolve_expression_to_value(win.partition_by[p], rows[i], params, ctx);
                pkey += value_to_canonical_key(pv);
            }
            partitions[pkey].push_back(i);
        }

        auto order_compare = [&](size_t idx_a, size_t idx_b) -> int {
            for (const auto& ob : win.order_by) {
                Value va = resolve_expression_to_value(ob.expr, rows[idx_a], params, ctx);
                Value vb = resolve_expression_to_value(ob.expr, rows[idx_b], params, ctx);
                bool a_null = std::holds_alternative<std::nullptr_t>(va);
                bool b_null = std::holds_alternative<std::nullptr_t>(vb);
                if (a_null && b_null) continue;
                if (a_null || b_null) {
                    bool nf = ob.nulls_first.has_value() ? *ob.nulls_first : ob.descending;
                    if (a_null) return nf ? -1 : 1;
                    return nf ? 1 : -1;
                }
                int cmp = compare_values(va, vb);
                if (cmp != 0) return ob.descending ? -cmp : cmp;
            }
            return 0;
        };

        std::vector<Value> computed(rows.size(), Value{std::nullptr_t{}});

        for (auto& [pkey, indices] : partitions) {
            if (!win.order_by.empty()) {
                std::stable_sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
                    return order_compare(a, b) < 0;
                });
            }

            const size_t n = indices.size();
            const std::string& fn = win.func_name;

            if (fn == "ROW_NUMBER") {
                for (size_t pos = 0; pos < n; ++pos) {
                    computed[indices[pos]] = Value{static_cast<double>(pos + 1)};
                }
            } else if (fn == "RANK") {
                size_t rank = 1;
                for (size_t pos = 0; pos < n; ++pos) {
                    if (pos > 0 && order_compare(indices[pos - 1], indices[pos]) != 0) {
                        rank = pos + 1;
                    }
                    computed[indices[pos]] = Value{static_cast<double>(rank)};
                }
            } else if (fn == "DENSE_RANK") {
                size_t rank = 1;
                for (size_t pos = 0; pos < n; ++pos) {
                    if (pos > 0 && order_compare(indices[pos - 1], indices[pos]) != 0) {
                        rank++;
                    }
                    computed[indices[pos]] = Value{static_cast<double>(rank)};
                }
            } else if (fn == "LAG" || fn == "LEAD") {
                if (win.args.empty()) throw std::runtime_error(fn + " requires at least 1 argument.");
                int offset = 1;
                if (win.args.size() >= 2) {
                    auto off_opt = get_as_numeric(resolve_expression_to_value(win.args[1], rows[indices[0]], params, ctx));
                    if (off_opt) offset = static_cast<int>(*off_opt);
                }
                for (size_t pos = 0; pos < n; ++pos) {
                    int target_pos = (fn == "LAG") ? static_cast<int>(pos) - offset : static_cast<int>(pos) + offset;
                    if (target_pos >= 0 && target_pos < static_cast<int>(n)) {
                        computed[indices[pos]] = resolve_expression_to_value(win.args[0], rows[indices[target_pos]], params, ctx);
                    } else if (win.args.size() >= 3) {
                        computed[indices[pos]] = resolve_expression_to_value(win.args[2], rows[indices[pos]], params, ctx);
                    } else {
                        computed[indices[pos]] = std::nullptr_t{};
                    }
                }
            } else if (fn == "FIRST_VALUE" || fn == "LAST_VALUE") {
                if (win.args.empty()) throw std::runtime_error(fn + " requires 1 argument.");
                for (size_t pos = 0; pos < n; ++pos) {
                    size_t target_idx = (fn == "FIRST_VALUE") ? indices[0] : (win.order_by.empty() ? indices[n - 1] : indices[pos]);
                    computed[indices[pos]] = resolve_expression_to_value(win.args[0], rows[target_idx], params, ctx);
                }
            } else if (fn == "COUNT" || fn == "SUM" || fn == "AVG" || fn == "MIN" || fn == "MAX") {
                auto compute_slice = [&](size_t end_exclusive) -> Value {
                    double sum = 0.0;
                    int64_t count = 0;
                    int64_t num_count = 0;
                    std::optional<Value> min_v, max_v;
                    for (size_t k = 0; k < end_exclusive; ++k) {
                        if (fn == "COUNT" && (win.star_arg || win.args.empty())) {
                            count++;
                            continue;
                        }
                        Value v = resolve_expression_to_value(win.args[0], rows[indices[k]], params, ctx);
                        if (std::holds_alternative<std::nullptr_t>(v)) continue;
                        count++;
                        if (auto num = get_as_numeric(v)) {
                            sum += *num;
                            num_count++;
                        }
                        if (!min_v || compare_values(v, *min_v) < 0) min_v = v;
                        if (!max_v || compare_values(v, *max_v) > 0) max_v = v;
                    }
                    if (fn == "COUNT") return Value{static_cast<double>(count)};
                    if (fn == "SUM") return Value{sum};
                    if (fn == "AVG") return Value{num_count > 0 ? sum / static_cast<double>(num_count) : 0.0};
                    if (fn == "MIN") return min_v.value_or(Value{std::nullptr_t{}});
                    if (fn == "MAX") return max_v.value_or(Value{std::nullptr_t{}});
                    return std::nullptr_t{};
                };

                if (win.order_by.empty()) {
                    Value whole = compute_slice(n);
                    for (size_t pos = 0; pos < n; ++pos) computed[indices[pos]] = whole;
                } else {
                    // Running frame (RANGE UNBOUNDED PRECEDING TO CURRENT ROW)
                    for (size_t pos = 0; pos < n; ++pos) {
                        size_t peer_end = pos + 1;
                        while (peer_end < n && order_compare(indices[pos], indices[peer_end]) == 0) {
                            peer_end++;
                        }
                        computed[indices[pos]] = compute_slice(peer_end);
                    }
                }
            } else {
                throw std::runtime_error("Unsupported window function: " + fn);
            }
        }

        for (size_t i = 0; i < rows.size(); ++i) {
            rows[i].elements.push_back({out_key, computed[i]});
        }
    }
}

void apply_offset_limit(std::vector<Document>& docs,
                        const std::optional<double>& offset_clause,
                        const std::optional<double>& limit_clause) {
    if (offset_clause.has_value()) {
        double offset = *offset_clause;
        if (offset < 0) throw std::runtime_error("OFFSET must not be negative.");
        size_t skip = static_cast<size_t>(offset);
        if (skip >= docs.size()) {
            docs.clear();
        } else if (skip > 0) {
            docs.erase(docs.begin(), docs.begin() + static_cast<std::ptrdiff_t>(skip));
        }
    }
    if (limit_clause.has_value()) {
        double limit = *limit_clause;
        if (limit < 0) throw std::runtime_error("LIMIT must not be negative.");
        size_t max_rows = static_cast<size_t>(limit);
        if (docs.size() > max_rows) {
            docs.resize(max_rows);
        }
    }
}

} // anonymous namespace

QueryResult execute_select_statement(Storage::LSMTree& storage_engine, const SelectStatement& select_stmt, const std::vector<Literal>& params) {
    EvalContext root_ctx{&storage_engine, nullptr, nullptr, "", ""};
    return execute_select_statement_with_context(storage_engine, select_stmt, params, &root_ctx);
}

QueryResult execute_select_statement_with_context(Storage::LSMTree& storage_engine,
                                                  const SelectStatement& select_stmt,
                                                  const std::vector<Literal>& params,
                                                  const EvalContext* parent_ctx) {
    // --- Materialize CTEs (WITH ... AS (...)) ---
    std::map<std::string, std::vector<Document>> local_ctes;
    if (parent_ctx && parent_ctx->ctes) {
        local_ctes = *parent_ctx->ctes;
    }
    EvalContext eval_ctx{
        &storage_engine,
        &local_ctes,
        parent_ctx ? parent_ctx->outer_doc : nullptr,
        select_stmt.from_alias.empty() ? select_stmt.from_collection : select_stmt.from_alias,
        parent_ctx ? parent_ctx->outer_alias : ""
    };

    for (const auto& cte : select_stmt.ctes) {
        auto cte_rows = execute_select_statement_with_context(storage_engine, *cte.query, params, &eval_ctx);
        local_ctes[cte.name] = std::move(cte_rows);
    }

    // --- Set Operations: UNION, INTERSECT, EXCEPT ---
    if (select_stmt.union_clause) {
        const auto& uc = *select_stmt.union_clause;
        auto left_result = execute_select_statement_with_context(storage_engine, *uc.left_select, params, &eval_ctx);
        auto right_result = execute_select_statement_with_context(storage_engine, *uc.right_select, params, &eval_ctx);

        std::vector<Document> combined_docs;

        if (uc.op == SetOpType::UNION) {
            combined_docs = left_result;
            combined_docs.insert(combined_docs.end(), right_result.begin(), right_result.end());

            if (!uc.all) {
                // Sort by document id first for deterministic ordering, then deduplicate by projected values
                std::sort(combined_docs.begin(), combined_docs.end(), [](const Document& a, const Document& b) {
                    return a.id < b.id;
                });
                std::vector<Document> deduped;
                std::set<std::string> seen;
                for (auto& doc : combined_docs) {
                    std::string k = document_values_key(doc);
                    if (seen.insert(k).second) {
                        deduped.push_back(std::move(doc));
                    }
                }
                combined_docs = std::move(deduped);
            }
        } else if (uc.op == SetOpType::INTERSECT) {
            std::unordered_map<std::string, size_t> right_counts;
            for (const auto& doc : right_result) {
                right_counts[document_values_key(doc)]++;
            }
            std::set<std::string> seen;
            for (auto& doc : left_result) {
                std::string k = document_values_key(doc);
                auto it = right_counts.find(k);
                if (it != right_counts.end() && it->second > 0) {
                    if (uc.all) {
                        it->second--;
                        combined_docs.push_back(std::move(doc));
                    } else if (seen.insert(k).second) {
                        combined_docs.push_back(std::move(doc));
                    }
                }
            }
        } else if (uc.op == SetOpType::EXCEPT) {
            std::unordered_map<std::string, size_t> right_counts;
            for (const auto& doc : right_result) {
                right_counts[document_values_key(doc)]++;
            }
            std::set<std::string> seen;
            for (auto& doc : left_result) {
                std::string k = document_values_key(doc);
                auto it = right_counts.find(k);
                if (it != right_counts.end() && it->second > 0) {
                    if (uc.all) it->second--;
                    continue;
                }
                if (uc.all || seen.insert(k).second) {
                    combined_docs.push_back(std::move(doc));
                }
            }
        }

        if (!select_stmt.order_by_items.empty()) {
            sort_documents(combined_docs, select_stmt.order_by_items, params, &eval_ctx, nullptr);
        }
        apply_offset_limit(combined_docs, select_stmt.offset_clause, select_stmt.limit_clause);
        return combined_docs;
    }

    // --- Data Retrieval (FROM / CTE / Derived Table / FROM-less) ---
    std::vector<Document> all_docs;

    if (!select_stmt.has_from) {
        Document synthetic;
        synthetic.id = "0";
        all_docs.push_back(std::move(synthetic));
    } else if (select_stmt.from_subquery) {
        all_docs = execute_select_statement_with_context(storage_engine, *select_stmt.from_subquery, params, &eval_ctx);
    } else if (local_ctes.count(select_stmt.from_collection)) {
        all_docs = local_ctes.at(select_stmt.from_collection);
    } else {
        std::vector<std::string> doc_ids_from_index;
        bool index_used = false;

        if (select_stmt.where_clause && select_stmt.joins.empty() && !select_stmt.join_clause.has_value()) {
            std::map<std::string, std::string> conditions;
            extract_equality_conditions(*select_stmt.where_clause, conditions);

            if (!conditions.empty()) {
                auto available_indexes = storage_engine.get_available_indexes(select_stmt.from_collection);
                std::vector<std::string> best_index_fields;
                for (const auto& index_fields : available_indexes) {
                    bool all_fields_present = true;
                    for (const auto& field : index_fields) {
                        if (conditions.find(field) == conditions.end()) {
                            all_fields_present = false;
                            break;
                        }
                    }
                    if (all_fields_present && index_fields.size() > best_index_fields.size()) {
                        best_index_fields = index_fields;
                    }
                }

                if (!best_index_fields.empty()) {
                    std::vector<std::string> values;
                    for (const auto& field : best_index_fields) {
                        values.push_back(conditions.at(field));
                    }
                    doc_ids_from_index = storage_engine.find_by_index(select_stmt.from_collection, best_index_fields, values);
                    index_used = true;
                }
            }
        }

        if (index_used) {
            for (const auto& doc_id : doc_ids_from_index) {
                auto doc = storage_engine.get(select_stmt.from_collection, doc_id);
                if (doc && *doc) {
                    all_docs.push_back(**doc);
                }
            }
        } else {
            all_docs = storage_engine.scan(select_stmt.from_collection);
        }
    }

    // --- Join Operations (supports chained/multi-table joins, OUTER, NATURAL, USING, derived tables) ---
    std::vector<JoinClause> active_joins = select_stmt.joins;
    if (active_joins.empty() && select_stmt.join_clause.has_value()) {
        active_joins.push_back(*select_stmt.join_clause);
    }

    std::string left_alias = select_stmt.from_alias.empty() ? select_stmt.from_collection : select_stmt.from_alias;

    for (const auto& join_clause : active_joins) {
        std::vector<Document> joined_docs;
        std::string right_alias = join_clause.join_alias.empty() ? join_clause.collection_name : join_clause.join_alias;

        auto fetch_right_all = [&]() -> std::vector<Document> {
            if (join_clause.subquery) {
                return execute_select_statement_with_context(storage_engine, *join_clause.subquery, params, &eval_ctx);
            }
            if (local_ctes.count(join_clause.collection_name)) {
                return local_ctes.at(join_clause.collection_name);
            }
            return storage_engine.scan(join_clause.collection_name);
        };

        if (join_clause.type == JoinType::CROSS) {
            std::vector<Document> right_docs = fetch_right_all();
            for (const auto& left_doc : all_docs) {
                for (const auto& right_doc : right_docs) {
                    joined_docs.push_back(combine_documents(left_doc, left_alias, right_doc, right_alias));
                }
            }
        } else {
            auto match_docs = [&](const Document& left_doc, const Document& right_doc, const Document& combined) -> bool {
                if (join_clause.type == JoinType::NATURAL) {
                    // Match on all common field names
                    bool had_common = false;
                    for (const auto& re : right_doc.elements) {
                        const Value* lv = get_value_from_doc(left_doc, re.key);
                        if (!lv && !left_alias.empty()) {
                            lv = get_value_from_doc(left_doc, left_alias + "." + re.key);
                        }
                        if (lv) {
                            had_common = true;
                            if (!values_equal(*lv, re.value)) return false;
                        }
                    }
                    return had_common;
                }
                if (!join_clause.using_columns.empty()) {
                    for (const auto& col : join_clause.using_columns) {
                        const Value* lv = get_value_from_doc(left_doc, col);
                        if (!lv && !left_alias.empty()) lv = get_value_from_doc(left_doc, left_alias + "." + col);
                        const Value* rv = get_value_from_doc(right_doc, col);
                        if (!lv || !rv || !values_equal(*lv, *rv)) return false;
                    }
                    return true;
                }
                return evaluate_expression(join_clause.on_condition, combined, params, &eval_ctx);
            };

            // Index lookup optimization for simple equality join on a physical collection
            bool can_use_index = false;
            std::string left_key, right_key, unqualified_right_key;
            auto get_unqualified = [](const std::string& s) {
                if (auto dot_pos = s.find('.'); dot_pos != std::string::npos) return s.substr(dot_pos + 1);
                return s;
            };

            if (!join_clause.subquery && !local_ctes.count(join_clause.collection_name) &&
                join_clause.type != JoinType::NATURAL && join_clause.using_columns.empty()) {
                const auto* on_cond = std::get_if<std::shared_ptr<BinaryExpression>>(&join_clause.on_condition);
                if (on_cond && (*on_cond)->op == "=") {
                    if (const auto* li = std::get_if<Identifier>(&(*on_cond)->left)) left_key = li->name;
                    if (const auto* ri = std::get_if<Identifier>(&(*on_cond)->right)) right_key = ri->name;
                    unqualified_right_key = get_unqualified(right_key);
                    can_use_index = !left_key.empty() && !right_key.empty() &&
                                    storage_engine.has_index(join_clause.collection_name, {unqualified_right_key});
                }
            }

            std::vector<Document> cached_right_docs;
            if (!can_use_index) {
                cached_right_docs = fetch_right_all();
            }

            for (const auto& left_doc : all_docs) {
                bool left_doc_matched = false;
                std::vector<Document> right_candidates;

                if (can_use_index) {
                    const Value* lv = get_value_from_doc(left_doc, left_key);
                    if (!lv) lv = get_value_from_doc(left_doc, get_unqualified(left_key));
                    if (lv) {
                        std::string val_str = value_to_string(*lv);
                        auto doc_ids = storage_engine.find_by_index(join_clause.collection_name, {unqualified_right_key}, {val_str});
                        right_candidates = storage_engine.get_many(join_clause.collection_name, doc_ids);
                    }
                } else {
                    right_candidates = cached_right_docs;
                }

                for (const auto& right_doc : right_candidates) {
                    Document combined = combine_documents(left_doc, left_alias, right_doc, right_alias);
                    if (match_docs(left_doc, right_doc, combined)) {
                        joined_docs.push_back(std::move(combined));
                        left_doc_matched = true;
                    }
                }

                if (!left_doc_matched && (join_clause.type == JoinType::LEFT || join_clause.type == JoinType::FULL)) {
                    joined_docs.push_back(qualify_single_doc(left_doc, left_alias));
                }
            }

            if (join_clause.type == JoinType::RIGHT || join_clause.type == JoinType::FULL) {
                std::vector<Document> right_docs = can_use_index ? fetch_right_all() : cached_right_docs;
                for (const auto& right_doc : right_docs) {
                    bool right_doc_matched = false;
                    for (const auto& left_doc : all_docs) {
                        Document combined = combine_documents(left_doc, left_alias, right_doc, right_alias);
                        if (match_docs(left_doc, right_doc, combined)) {
                            right_doc_matched = true;
                            break;
                        }
                    }
                    if (!right_doc_matched) {
                        joined_docs.push_back(qualify_single_doc(right_doc, right_alias));
                    }
                }
            }
        }
        all_docs = std::move(joined_docs);
    }

    // --- WHERE Filtering ---
    std::vector<Document> result_docs;
    if (select_stmt.where_clause) {
        for (const auto& doc : all_docs) {
            if (evaluate_expression(*select_stmt.where_clause, doc, params, &eval_ctx)) {
                result_docs.push_back(doc);
            }
        }
    } else {
        result_docs = std::move(all_docs);
    }

    // --- Aggregation, GROUP BY, and HAVING ---
    std::map<std::string, AggregateFunction> all_aggregates;
    for (const auto& field : select_stmt.fields) {
        if (const auto* agg = std::get_if<AggregateFunction>(&field)) {
            all_aggregates[get_aggregate_result_key(*agg)] = *agg;
        } else if (const auto* sel_expr = std::get_if<SelectExpression>(&field)) {
            collect_aggregates_from_expr(sel_expr->expr, all_aggregates);
        }
    }
    if (select_stmt.having_clause) {
        collect_aggregates_from_expr(*select_stmt.having_clause, all_aggregates);
    }
    for (const auto& ob : select_stmt.order_by_items) {
        collect_aggregates_from_expr(ob.expr, all_aggregates);
    }

    bool has_aggregate = !all_aggregates.empty();
    bool has_group_by = !select_stmt.group_by_clause.empty() || !select_stmt.group_by_exprs.empty();

    if (has_aggregate || has_group_by) {
        std::vector<Document> aggregated_docs;

        if (has_group_by) {
            // Resolve GROUP BY expressions (supporting ordinals like GROUP BY 1 and table.col)
            std::vector<Expression> group_exprs = select_stmt.group_by_exprs;
            if (group_exprs.empty()) {
                for (const auto& f : select_stmt.group_by_clause) {
                    group_exprs.push_back(Identifier{f});
                }
            }
            for (auto& gexpr : group_exprs) {
                if (const auto* lit = std::get_if<Literal>(&gexpr)) {
                    if (const auto* ord_num = std::get_if<double>(lit)) {
                        size_t ord = static_cast<size_t>(*ord_num);
                        if (ord >= 1 && ord <= select_stmt.fields.size()) {
                            const auto& sf = select_stmt.fields[ord - 1];
                            if (const auto* s = std::get_if<std::string>(&sf)) gexpr = Identifier{*s};
                            else if (const auto* se = std::get_if<SelectExpression>(&sf)) gexpr = se->expr;
                        }
                    }
                }
            }

            std::map<std::string, std::vector<Document>> grouped_docs;
            for (const auto& doc : result_docs) {
                std::stringstream group_key_ss;
                for (size_t i = 0; i < group_exprs.size(); ++i) {
                    Value gv = resolve_expression_to_value(group_exprs[i], doc, params, &eval_ctx);
                    std::visit(GroupKeyVisitor{group_key_ss}, gv);
                    if (i + 1 < group_exprs.size()) group_key_ss << "::";
                }
                grouped_docs[group_key_ss.str()].push_back(doc);
            }

            for (const auto& [group_key, docs] : grouped_docs) {
                Document aggregated_doc;
                aggregated_doc.id = group_key;
                std::map<std::string, AggregateResult> group_results;

                // Seed representative non-aggregate fields from the first doc in the group
                if (!docs.empty()) {
                    const auto& first_doc = docs.front();
                    for (size_t i = 0; i < group_exprs.size(); ++i) {
                        std::string gname = (i < select_stmt.group_by_clause.size())
                                                ? select_stmt.group_by_clause[i]
                                                : "group_" + std::to_string(i);
                        Value gv = resolve_expression_to_value(group_exprs[i], first_doc, params, &eval_ctx);
                        if (!std::holds_alternative<std::nullptr_t>(gv)) {
                            aggregated_doc.elements.push_back({gname, gv});
                        }
                    }
                    // Preserve any other group-by or doc elements needed by select expressions
                    for (const auto& elem : first_doc.elements) {
                        if (!get_value_from_doc(aggregated_doc, elem.key)) {
                            aggregated_doc.elements.push_back(elem);
                        }
                    }
                }

                for (const auto& [result_key, agg_func] : all_aggregates) {
                    group_results[result_key] = AggregateResult{};
                    for (const auto& doc : docs) {
                        process_aggregation(group_results, result_key, doc, agg_func, params, &eval_ctx);
                    }
                }

                for (const auto& [result_key, agg_func] : all_aggregates) {
                    Value val = finalize_aggregation(group_results.at(result_key), agg_func);
                    aggregated_doc.elements.push_back({result_key, val});
                    if (!agg_func.alias.empty() && agg_func.alias != result_key) {
                        aggregated_doc.elements.push_back({agg_func.alias, val});
                    }
                }

                // Apply HAVING filter on the group
                if (select_stmt.having_clause) {
                    if (!evaluate_expression(*select_stmt.having_clause, aggregated_doc, params, &eval_ctx)) {
                        continue;
                    }
                }
                aggregated_docs.push_back(std::move(aggregated_doc));
            }
        } else {
            // Aggregation without GROUP BY -> single summary row
            Document aggregated_doc;
            aggregated_doc.id = "aggregate";
            std::map<std::string, AggregateResult> group_results;

            for (const auto& [result_key, agg_func] : all_aggregates) {
                group_results[result_key] = AggregateResult{};
            }
            for (const auto& doc : result_docs) {
                for (const auto& [result_key, agg_func] : all_aggregates) {
                    process_aggregation(group_results, result_key, doc, agg_func, params, &eval_ctx);
                }
            }
            for (const auto& [result_key, agg_func] : all_aggregates) {
                Value val = finalize_aggregation(group_results.at(result_key), agg_func);
                aggregated_doc.elements.push_back({result_key, val});
                if (!agg_func.alias.empty() && agg_func.alias != result_key) {
                    aggregated_doc.elements.push_back({agg_func.alias, val});
                }
            }

            bool keep = true;
            if (select_stmt.having_clause) {
                keep = evaluate_expression(*select_stmt.having_clause, aggregated_doc, params, &eval_ctx);
            }
            if (keep) {
                aggregated_docs.push_back(std::move(aggregated_doc));
            }
        }
        result_docs = std::move(aggregated_docs);
    }

    // --- Window Functions (OVER (...)) ---
    compute_window_functions(result_docs, select_stmt.fields, params, &eval_ctx);

    // --- Pre-attach aliased SelectExpression values so ORDER BY alias works ---
    if (!select_stmt.order_by_items.empty()) {
        for (auto& doc : result_docs) {
            for (const auto& field : select_stmt.fields) {
                if (const auto* se = std::get_if<SelectExpression>(&field)) {
                    if (!se->alias.empty() &&
                        !std::holds_alternative<std::shared_ptr<WindowExpression>>(se->expr) &&
                        !get_value_from_doc(doc, se->alias)) {
                        doc.elements.push_back({se->alias, resolve_expression_to_value(se->expr, doc, params, &eval_ctx)});
                    }
                }
            }
        }
    }

    // --- Sorting (ORDER BY) ---
    if (!select_stmt.order_by_items.empty()) {
        sort_documents(result_docs, select_stmt.order_by_items, params, &eval_ctx, &select_stmt.fields);
    } else if (!select_stmt.order_by_clause.empty()) {
        std::vector<OrderByItem> fallback_items;
        for (const auto& [field, dir] : select_stmt.order_by_clause) {
            fallback_items.push_back(OrderByItem{Identifier{field}, dir == "DESC", std::nullopt});
        }
        sort_documents(result_docs, fallback_items, params, &eval_ctx, &select_stmt.fields);
    }

    // --- Projection ---
    bool select_all = select_stmt.fields.size() == 1 &&
                      std::holds_alternative<std::string>(select_stmt.fields[0]) &&
                      std::get<std::string>(select_stmt.fields[0]) == "*";

    if (!select_all) {
        std::vector<Document> projected_docs;
        projected_docs.reserve(result_docs.size());
        for (const auto& doc : result_docs) {
            projected_docs.push_back(project_document(doc, select_stmt.fields, params, &eval_ctx));
        }
        result_docs = std::move(projected_docs);
    }

    // --- DISTINCT ---
    if (select_stmt.distinct) {
        std::vector<Document> unique_docs;
        std::set<std::string> seen;
        for (auto& doc : result_docs) {
            std::string key = document_values_key(doc);
            if (seen.insert(key).second) {
                unique_docs.push_back(std::move(doc));
            }
        }
        result_docs = std::move(unique_docs);
    }

    // --- OFFSET and LIMIT ---
    apply_offset_limit(result_docs, select_stmt.offset_clause, select_stmt.limit_clause);

    return result_docs;
}

} // namespace Query
} // namespace TissDB
