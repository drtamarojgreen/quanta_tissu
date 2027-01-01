#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <optional>
#include "ast.h"
#include "../common/document.h"

namespace TissDB {
namespace Storage { class LSMTree; }
namespace Query {

struct EvalContext {
    Storage::LSMTree* storage = nullptr;
    const std::map<std::string, std::vector<Document>>* ctes = nullptr;
    const Document* outer_doc = nullptr;
    std::string current_alias;
    std::string outer_alias;
};

// --- Aggregation Helper ---
struct AggregateResult {
    double sum = 0;
    int64_t count = 0;     // For COUNT aggregate
    int64_t avg_count = 0; // For AVG / STDDEV / VARIANCE (counts numeric values)
    double sum_sq = 0;
    std::vector<double> numeric_values;
    std::vector<std::string> string_values;
    std::set<std::string> distinct_keys;
    std::optional<double> min;
    std::optional<double> max;
    std::optional<std::string> min_str;
    std::optional<std::string> max_str;
    std::optional<Value> min_val;
    std::optional<Value> max_val;
};

// --- Helper function declarations ---

// Resolves an expression node to a final Value, using document fields and query parameters.
Value resolve_expression_to_value(const Expression& expr, const Document& doc,
                                  const std::vector<Literal>& params,
                                  const EvalContext* ctx = nullptr);

bool like_match(const std::string& text, const std::string& pattern, bool ignore_case);
bool evaluate_expression(const Expression& expr, const Document& doc,
                         const std::vector<Literal>& params,
                         const EvalContext* ctx = nullptr);
Literal evaluate_update_expression(const Expression& expr, const Document& doc,
                                   const std::vector<Literal>& params,
                                   const EvalContext* ctx = nullptr);
void process_aggregation(std::map<std::string, AggregateResult>& results_map,
                         const std::string& result_key,
                         const Document& doc,
                         const AggregateFunction& agg_func,
                         const std::vector<Literal>& params = {},
                         const EvalContext* ctx = nullptr);
Value finalize_aggregation(const AggregateResult& result, const AggregateFunction& agg_func);
std::string get_aggregate_result_key(const AggregateFunction& agg_func);
std::string get_aggregate_output_key(const AggregateFunction& agg_func);

Document combine_documents(const Document& doc1, const std::string& alias1, const Document& doc2, const std::string& alias2);
void extract_equality_conditions(const Expression& expr, std::map<std::string, std::string>& conditions);
const Value* get_value_from_doc(const Document& doc, const std::string& key);
std::string value_to_string(const Value& value);
std::string value_to_canonical_key(const Value& value);
int compare_values(const Value& a, const Value& b);
bool values_equal(const Value& a, const Value& b);
Value literal_to_value(const Literal& lit);
Literal value_to_literal(const Value& val);
std::optional<double> get_as_numeric(const Value& val);
std::optional<std::string> get_as_string(const Value& val);

// Projection & sorting helpers shared across SELECT / RETURNING / DML
Document project_document(const Document& doc,
                          const std::vector<SelectItem>& fields,
                          const std::vector<Literal>& params,
                          const EvalContext* ctx = nullptr);
void sort_documents(std::vector<Document>& docs,
                    const std::vector<OrderByItem>& order_by_items,
                    const std::vector<Literal>& params,
                    const EvalContext* ctx = nullptr,
                    const std::vector<SelectItem>* select_fields = nullptr);

} // namespace Query
} // namespace TissDB
