#include "executor_common.h"
#include "executor_select.h"
#include "parser.h"
#include <stdexcept>
#include <iostream>
#include <sstream>
#include <functional>
#include <cmath>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <cctype>
#include <cstdio>
#include <iomanip>

namespace TissDB {
namespace Query {

// --- LIKE / ILIKE ---
// '%' matches any text, also across line breaks, '_' any single byte. Works in place: a regular expression
// does not match line breaks with '.', and std::regex overflows the stack on long text.
bool like_match(const std::string& text, const std::string& pattern, bool ignore_case) {
    auto same = [ignore_case](char a, char b) {
        return a == b || (ignore_case && std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)));
    };
    size_t t = 0, p = 0;
    size_t after_percent = std::string::npos; // pattern position after the last '%'
    size_t retry = 0;                         // where the text after that '%' may start next
    while (t < text.size()) {
        if (p < pattern.size() && pattern[p] == '%') {
            after_percent = ++p;
            retry = t;
        } else if (p < pattern.size() && (pattern[p] == '_' || same(text[t], pattern[p]))) {
            ++t;
            ++p;
        } else if (after_percent != std::string::npos) {
            p = after_percent;
            t = ++retry;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '%') ++p;
    return p == pattern.size();
}

// --- Conversion helpers ---
std::optional<double> get_as_numeric(const Value& val) {
    if (const auto* num_val = std::get_if<double>(&val)) {
        return *num_val;
    }
    if (const auto* str_val = std::get_if<std::string>(&val)) {
        try {
            size_t consumed = 0;
            double number = std::stod(*str_val, &consumed);
            while (consumed < str_val->size() && std::isspace(static_cast<unsigned char>((*str_val)[consumed]))) {
                consumed++;
            }
            if (consumed != str_val->size()) {
                return std::nullopt;
            }
            return number;
        } catch (const std::invalid_argument&) {
            return std::nullopt;
        } catch (const std::out_of_range&) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::optional<std::string> get_as_string(const Value& val) {
    if (const auto* str_val = std::get_if<std::string>(&val)) {
        return *str_val;
    }
    if (const auto* num_val = std::get_if<double>(&val)) {
        return std::to_string(*num_val);
    }
    if (const auto* bool_val = std::get_if<bool>(&val)) {
        return *bool_val ? "true" : "false";
    }
    if (std::holds_alternative<std::nullptr_t>(val)) {
        return "null";
    }
    if (const auto* ts_val = std::get_if<Timestamp>(&val)) {
        return std::to_string(ts_val->microseconds_since_epoch_utc);
    }
    return std::nullopt;
}

Value literal_to_value(const Literal& lit) {
    if (const auto* s = std::get_if<std::string>(&lit)) return *s;
    if (const auto* n = std::get_if<double>(&lit)) return *n;
    if (const auto* b = std::get_if<bool>(&lit)) return *b;
    if (const auto* d = std::get_if<Date>(&lit)) return *d;
    if (const auto* t = std::get_if<Time>(&lit)) return *t;
    if (const auto* dt = std::get_if<DateTime>(&lit)) return *dt;
    if (const auto* ts = std::get_if<Timestamp>(&lit)) return *ts;
    return std::nullptr_t{};
}

Literal value_to_literal(const Value& val) {
    if (const auto* s = std::get_if<std::string>(&val)) return *s;
    if (const auto* n = std::get_if<double>(&val)) return *n;
    if (const auto* b = std::get_if<bool>(&val)) return *b;
    if (const auto* d = std::get_if<Date>(&val)) return *d;
    if (const auto* t = std::get_if<Time>(&val)) return *t;
    if (const auto* dt = std::get_if<DateTime>(&val)) return *dt;
    if (const auto* ts = std::get_if<Timestamp>(&val)) return *ts;
    if (std::holds_alternative<std::nullptr_t>(val)) return Null{};
    throw std::runtime_error("Could not convert resolved value to Literal.");
}

namespace {

int64_t interval_to_microseconds(const IntervalLiteral& interval) {
    std::string unit = interval.unit;
    std::transform(unit.begin(), unit.end(), unit.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (unit == "microsecond" || unit == "microseconds") return static_cast<int64_t>(interval.value);
    if (unit == "millisecond" || unit == "milliseconds") return static_cast<int64_t>(interval.value * 1000.0);
    if (unit == "second" || unit == "seconds") return static_cast<int64_t>(interval.value * 1000000.0);
    if (unit == "minute" || unit == "minutes") return static_cast<int64_t>(interval.value * 60.0 * 1000000.0);
    if (unit == "hour" || unit == "hours") return static_cast<int64_t>(interval.value * 3600.0 * 1000000.0);
    if (unit == "day" || unit == "days") return static_cast<int64_t>(interval.value * 86400.0 * 1000000.0);
    if (unit == "week" || unit == "weeks") return static_cast<int64_t>(interval.value * 7.0 * 86400.0 * 1000000.0);
    return static_cast<int64_t>(interval.value * 1000000.0);
}

Timestamp now_timestamp() {
    auto now = std::chrono::system_clock::now();
    auto micros = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count();
    return Timestamp{micros};
}

std::tm timestamp_to_tm(const Timestamp& ts) {
    std::time_t tt = static_cast<std::time_t>(ts.microseconds_since_epoch_utc / 1000000);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &tt);
#else
    gmtime_r(&tt, &tm);
#endif
    return tm;
}

Date timestamp_to_date(const Timestamp& ts) {
    std::tm tm = timestamp_to_tm(ts);
    return Date{static_cast<uint16_t>(tm.tm_year + 1900), static_cast<uint8_t>(tm.tm_mon + 1), static_cast<uint8_t>(tm.tm_mday)};
}

Time timestamp_to_time(const Timestamp& ts) {
    std::tm tm = timestamp_to_tm(ts);
    return Time{static_cast<uint8_t>(tm.tm_hour), static_cast<uint8_t>(tm.tm_min), static_cast<uint8_t>(tm.tm_sec)};
}

int64_t date_to_epoch_days(const Date& d) {
    std::tm tm{};
    tm.tm_year = d.year - 1900;
    tm.tm_mon = d.month - 1;
    tm.tm_mday = d.day;
#ifdef _WIN32
    std::time_t t = _mkgmtime(&tm);
#else
    std::time_t t = timegm(&tm);
#endif
    return static_cast<int64_t>(t) / 86400;
}

double extract_part_from_timestamp(const std::string& part, const Timestamp& ts) {
    std::tm tm = timestamp_to_tm(ts);
    if (part == "year") return tm.tm_year + 1900;
    if (part == "month") return tm.tm_mon + 1;
    if (part == "day") return tm.tm_mday;
    if (part == "hour") return tm.tm_hour;
    if (part == "minute") return tm.tm_min;
    if (part == "second") return tm.tm_sec;
    if (part == "dow" || part == "dayofweek") return tm.tm_wday;
    if (part == "doy" || part == "dayofyear") return tm.tm_yday + 1;
    if (part == "epoch") return static_cast<double>(ts.microseconds_since_epoch_utc) / 1000000.0;
    return 0.0;
}

std::string format_number_clean(double d) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.15g", d);
    return std::string(buf);
}

std::string format_value_for_display(const Value& value) {
    if (const auto* s = std::get_if<std::string>(&value)) return *s;
    if (const auto* n = std::get_if<double>(&value)) return format_number_clean(*n);
    if (const auto* b = std::get_if<bool>(&value)) return *b ? "true" : "false";
    if (std::holds_alternative<std::nullptr_t>(value)) return "";
    if (const auto* d = std::get_if<Date>(&value)) {
        std::ostringstream ss;
        ss << std::setfill('0') << std::setw(4) << d->year << "-"
           << std::setw(2) << static_cast<int>(d->month) << "-"
           << std::setw(2) << static_cast<int>(d->day);
        return ss.str();
    }
    if (const auto* t = std::get_if<Time>(&value)) {
        std::ostringstream ss;
        ss << std::setfill('0') << std::setw(2) << static_cast<int>(t->hour) << ":"
           << std::setw(2) << static_cast<int>(t->minute) << ":"
           << std::setw(2) << static_cast<int>(t->second);
        return ss.str();
    }
    if (const auto* dt = std::get_if<DateTime>(&value)) {
        std::time_t tt = std::chrono::system_clock::to_time_t(*dt);
        std::tm tm{};
#ifdef _WIN32
        gmtime_s(&tm, &tt);
#else
        gmtime_r(&tt, &tm);
#endif
        std::ostringstream ss;
        ss << std::put_time(&tm, "%Y-%m-%d %H:%M:%S");
        return ss.str();
    }
    if (const auto* ts = std::get_if<Timestamp>(&value)) {
        std::tm tm = timestamp_to_tm(*ts);
        std::ostringstream ss;
        ss << std::put_time(&tm, "%Y-%m-%dT%H:%M:%S") << "Z";
        return ss.str();
    }
    return value_to_string(value);
}

bool is_truthy(const Value& v) {
    if (std::holds_alternative<std::nullptr_t>(v)) return false;
    if (const auto* b = std::get_if<bool>(&v)) return *b;
    if (const auto* n = std::get_if<double>(&v)) return *n != 0.0;
    if (const auto* s = std::get_if<std::string>(&v)) return !s->empty() && *s != "false" && *s != "0";
    return true;
}

} // anonymous namespace

int compare_values(const Value& a, const Value& b) {
    bool a_null = std::holds_alternative<std::nullptr_t>(a);
    bool b_null = std::holds_alternative<std::nullptr_t>(b);
    if (a_null && b_null) return 0;
    if (a_null) return -1;
    if (b_null) return 1;

    if (const auto* da = std::get_if<Date>(&a)) {
        if (const auto* db = std::get_if<Date>(&b)) {
            if (*da == *db) return 0;
            return (*da < *db) ? -1 : 1;
        }
    }
    if (const auto* ta = std::get_if<Time>(&a)) {
        if (const auto* tb = std::get_if<Time>(&b)) {
            if (*ta == *tb) return 0;
            return (*ta < *tb) ? -1 : 1;
        }
    }
    if (const auto* dta = std::get_if<DateTime>(&a)) {
        if (const auto* dtb = std::get_if<DateTime>(&b)) {
            if (*dta == *dtb) return 0;
            return (*dta < *dtb) ? -1 : 1;
        }
    }
    if (std::holds_alternative<Timestamp>(a) || std::holds_alternative<Timestamp>(b)) {
        auto as_ts = [](const Value& v) -> std::optional<Timestamp> {
            if (const auto* ts = std::get_if<Timestamp>(&v)) return *ts;
            if (const auto* s = std::get_if<std::string>(&v)) return Parser::try_parse_timestamp(*s);
            return std::nullopt;
        };
        auto tsa = as_ts(a);
        auto tsb = as_ts(b);
        if (tsa && tsb) {
            if (*tsa == *tsb) return 0;
            return (*tsa < *tsb) ? -1 : 1;
        }
    }
    if (const auto* ba = std::get_if<bool>(&a)) {
        if (const auto* bb = std::get_if<bool>(&b)) {
            if (*ba == *bb) return 0;
            return (*ba < *bb) ? -1 : 1;
        }
    }

    auto na = get_as_numeric(a);
    auto nb = get_as_numeric(b);
    if (na && nb) {
        if (*na < *nb) return -1;
        if (*na > *nb) return 1;
        return 0;
    }

    auto sa = get_as_string(a);
    auto sb = get_as_string(b);
    if (sa && sb) {
        int c = sa->compare(*sb);
        return (c < 0) ? -1 : (c > 0 ? 1 : 0);
    }

    if (a.index() != b.index()) {
        return a.index() < b.index() ? -1 : 1;
    }
    return 0;
}

bool values_equal(const Value& a, const Value& b) {
    if (std::holds_alternative<std::nullptr_t>(a) || std::holds_alternative<std::nullptr_t>(b)) {
        return std::holds_alternative<std::nullptr_t>(a) && std::holds_alternative<std::nullptr_t>(b);
    }
    if (std::holds_alternative<Timestamp>(a) || std::holds_alternative<Timestamp>(b)) {
        auto as_ts = [](const Value& v) -> std::optional<Timestamp> {
            if (const auto* ts = std::get_if<Timestamp>(&v)) return *ts;
            if (const auto* s = std::get_if<std::string>(&v)) return Parser::try_parse_timestamp(*s);
            return std::nullopt;
        };
        auto tsa = as_ts(a);
        auto tsb = as_ts(b);
        if (!tsa || !tsb) return false;
        return *tsa == *tsb;
    }
    return compare_values(a, b) == 0;
}

std::string value_to_canonical_key(const Value& value) {
    if (std::holds_alternative<std::nullptr_t>(value)) return "N:";
    if (const auto* s = std::get_if<std::string>(&value)) return "S:" + *s;
    if (const auto* n = std::get_if<double>(&value)) return "D:" + format_number_clean(*n);
    if (const auto* b = std::get_if<bool>(&value)) return *b ? "B:1" : "B:0";
    if (const auto* d = std::get_if<Date>(&value)) {
        return "DT:" + std::to_string(d->year) + "-" + std::to_string(d->month) + "-" + std::to_string(d->day);
    }
    if (const auto* t = std::get_if<Time>(&value)) {
        return "TM:" + std::to_string(t->hour) + ":" + std::to_string(t->minute) + ":" + std::to_string(t->second);
    }
    if (const auto* ts = std::get_if<Timestamp>(&value)) {
        return "TS:" + std::to_string(ts->microseconds_since_epoch_utc);
    }
    return "O:" + value_to_string(value);
}

// --- Expression Resolution ---

Value resolve_expression_to_value(const Expression& expr, const Document& doc,
                                  const std::vector<Literal>& params,
                                  const EvalContext* ctx) {
    if (const auto* ident_ptr = std::get_if<Identifier>(&expr)) {
        const std::string& key = ident_ptr->name;
        const Value* val = get_value_from_doc(doc, key);
        if (!val) {
            if (auto dot_pos = key.find('.'); dot_pos != std::string::npos) {
                std::string prefix = key.substr(0, dot_pos);
                std::string col = key.substr(dot_pos + 1);
                // If prefix explicitly names the outer query's table/alias, check outer_doc first
                if (ctx && ctx->outer_doc && !ctx->outer_alias.empty() && prefix == ctx->outer_alias) {
                    val = get_value_from_doc(*ctx->outer_doc, key);
                    if (!val) val = get_value_from_doc(*ctx->outer_doc, col);
                }
                // Otherwise check current doc if prefix matches current_alias (or no current_alias)
                if (!val && (!ctx || ctx->current_alias.empty() || prefix == ctx->current_alias)) {
                    val = get_value_from_doc(doc, col);
                }
                // Final lookup in outer_doc for correlated references
                if (!val && ctx && ctx->outer_doc) {
                    val = get_value_from_doc(*ctx->outer_doc, key);
                    if (!val) val = get_value_from_doc(*ctx->outer_doc, col);
                }
            } else if (ctx && ctx->outer_doc) {
                val = get_value_from_doc(*ctx->outer_doc, key);
            }
        }
        return val ? *val : Value{std::nullptr_t{}};
    }

    if (const auto* lit_ptr = std::get_if<Literal>(&expr)) {
        return literal_to_value(*lit_ptr);
    }

    if (const auto* interval_ptr = std::get_if<IntervalLiteral>(&expr)) {
        return Timestamp{interval_to_microseconds(*interval_ptr)};
    }

    if (const auto* param_ptr = std::get_if<ParameterExpression>(&expr)) {
        if (param_ptr->index >= params.size()) {
            throw std::runtime_error("Parameter index out of bounds.");
        }
        return literal_to_value(params[param_ptr->index]);
    }

    if (const auto* agg_ptr = std::get_if<std::shared_ptr<AggregateFunction>>(&expr)) {
        // After aggregation, the aggregate value is stored in doc under its key
        std::string key = get_aggregate_result_key(**agg_ptr);
        const Value* val = get_value_from_doc(doc, key);
        if (!val && !(*agg_ptr)->alias.empty()) {
            val = get_value_from_doc(doc, (*agg_ptr)->alias);
        }
        return val ? *val : Value{std::nullptr_t{}};
    }

    if (const auto* win_ptr = std::get_if<std::shared_ptr<WindowExpression>>(&expr)) {
        // Window values are pre-computed onto the document before projection
        const Value* val = get_value_from_doc(doc, (*win_ptr)->func_name);
        return val ? *val : Value{std::nullptr_t{}};
    }

    if (const auto* unary_ptr = std::get_if<std::shared_ptr<UnaryExpression>>(&expr)) {
        const auto& u = *unary_ptr;
        if (u->op == "NOT") {
            return Value{!evaluate_expression(u->operand, doc, params, ctx)};
        }
        Value v = resolve_expression_to_value(u->operand, doc, params, ctx);
        if (std::holds_alternative<std::nullptr_t>(v)) return std::nullptr_t{};
        auto num = get_as_numeric(v);
        if (!num) throw std::runtime_error("Unary '" + u->op + "' requires a numeric operand.");
        if (u->op == "-") return Value{-(*num)};
        if (u->op == "+") return Value{*num};
        throw std::runtime_error("Unsupported unary operator: " + u->op);
    }

    if (std::holds_alternative<std::shared_ptr<IsNullExpression>>(expr) ||
        std::holds_alternative<std::shared_ptr<InExpression>>(expr) ||
        std::holds_alternative<std::shared_ptr<ExistsExpression>>(expr) ||
        std::holds_alternative<std::shared_ptr<BetweenExpression>>(expr) ||
        std::holds_alternative<std::shared_ptr<LogicalExpression>>(expr)) {
        return Value{evaluate_expression(expr, doc, params, ctx)};
    }

    if (const auto* case_ptr = std::get_if<std::shared_ptr<CaseExpression>>(&expr)) {
        const auto& c = *case_ptr;
        if (c->operand.has_value()) {
            Value base_val = resolve_expression_to_value(*c->operand, doc, params, ctx);
            for (const auto& [when_expr, then_expr] : c->when_clauses) {
                Value when_val = resolve_expression_to_value(when_expr, doc, params, ctx);
                if (!std::holds_alternative<std::nullptr_t>(base_val) && values_equal(base_val, when_val)) {
                    return resolve_expression_to_value(then_expr, doc, params, ctx);
                }
            }
        } else {
            for (const auto& [when_expr, then_expr] : c->when_clauses) {
                if (evaluate_expression(when_expr, doc, params, ctx)) {
                    return resolve_expression_to_value(then_expr, doc, params, ctx);
                }
            }
        }
        if (c->else_clause.has_value()) {
            return resolve_expression_to_value(*c->else_clause, doc, params, ctx);
        }
        return std::nullptr_t{};
    }

    if (const auto* cast_ptr = std::get_if<std::shared_ptr<CastExpression>>(&expr)) {
        const auto& c = *cast_ptr;
        Value v = resolve_expression_to_value(c->value, doc, params, ctx);
        if (std::holds_alternative<std::nullptr_t>(v)) return std::nullptr_t{};
        const std::string& t = c->target_type;
        if (t == "INT" || t == "INTEGER" || t == "BIGINT" || t == "SMALLINT") {
            if (const auto* b = std::get_if<bool>(&v)) return Value{*b ? 1.0 : 0.0};
            auto num = get_as_numeric(v);
            if (!num) throw std::runtime_error("Cannot CAST value to " + t);
            return Value{std::trunc(*num)};
        }
        if (t == "FLOAT" || t == "DOUBLE" || t == "REAL" || t == "NUMERIC" || t == "DECIMAL" || t == "NUMBER") {
            if (const auto* b = std::get_if<bool>(&v)) return Value{*b ? 1.0 : 0.0};
            auto num = get_as_numeric(v);
            if (!num) throw std::runtime_error("Cannot CAST value to " + t);
            return Value{*num};
        }
        if (t == "TEXT" || t == "VARCHAR" || t == "CHAR" || t == "STRING") {
            return Value{format_value_for_display(v)};
        }
        if (t == "BOOL" || t == "BOOLEAN") {
            return Value{is_truthy(v)};
        }
        if (t == "DATE") {
            if (const auto* d = std::get_if<Date>(&v)) return *d;
            if (const auto* ts = std::get_if<Timestamp>(&v)) return timestamp_to_date(*ts);
            if (const auto* s = std::get_if<std::string>(&v)) {
                int y, m, d;
                if (std::sscanf(s->c_str(), "%d-%d-%d", &y, &m, &d) == 3) {
                    return Date{static_cast<uint16_t>(y), static_cast<uint8_t>(m), static_cast<uint8_t>(d)};
                }
            }
            throw std::runtime_error("Cannot CAST value to DATE");
        }
        if (t == "TIME") {
            if (const auto* tm = std::get_if<Time>(&v)) return *tm;
            if (const auto* ts = std::get_if<Timestamp>(&v)) return timestamp_to_time(*ts);
            if (const auto* s = std::get_if<std::string>(&v)) {
                int h, m, sec;
                if (std::sscanf(s->c_str(), "%d:%d:%d", &h, &m, &sec) == 3) {
                    return Time{static_cast<uint8_t>(h), static_cast<uint8_t>(m), static_cast<uint8_t>(sec)};
                }
            }
            throw std::runtime_error("Cannot CAST value to TIME");
        }
        if (t == "TIMESTAMP") {
            if (const auto* ts = std::get_if<Timestamp>(&v)) return *ts;
            if (const auto* s = std::get_if<std::string>(&v)) {
                if (auto ts = Parser::try_parse_timestamp(*s)) return *ts;
            }
            throw std::runtime_error("Cannot CAST value to TIMESTAMP");
        }
        throw std::runtime_error("Unsupported CAST target type: " + t);
    }

    if (const auto* sub_ptr = std::get_if<std::shared_ptr<SubqueryExpression>>(&expr)) {
        if (!ctx || !ctx->storage) {
            throw std::runtime_error("Subquery execution requires storage context.");
        }
        EvalContext sub_ctx{ctx->storage, ctx->ctes, &doc, "", ctx->current_alias};
        auto rows = execute_select_statement_with_context(*ctx->storage, *(*sub_ptr)->subquery, params, &sub_ctx);
        if (rows.empty()) return std::nullptr_t{};
        if (rows.size() > 1) {
            throw std::runtime_error("Scalar subquery returned more than one row.");
        }
        if (rows[0].elements.empty()) return rows[0].id;
        return rows[0].elements[0].value;
    }

    if (const auto* fn_ptr = std::get_if<std::shared_ptr<FunctionExpression>>(&expr)) {
        const auto& fn = *fn_ptr;
        const std::string& name = fn->name;

        // --- Temporal Functions ---
        if (name == "NOW" || name == "CURRENT_TIMESTAMP") {
            return now_timestamp();
        }
        if (name == "CURRENT_DATE") {
            return timestamp_to_date(now_timestamp());
        }
        if (name == "CURRENT_TIME") {
            return timestamp_to_time(now_timestamp());
        }
        if (name == "DATE") {
            if (fn->args.empty()) throw std::runtime_error("DATE() requires an argument.");
            Value arg = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(arg)) return std::nullptr_t{};
            if (const auto* ts = std::get_if<Timestamp>(&arg)) return timestamp_to_date(*ts);
            if (const auto* str = std::get_if<std::string>(&arg)) {
                int y, m, d;
                if (std::sscanf(str->c_str(), "%d-%d-%d", &y, &m, &d) == 3) {
                    return Date{static_cast<uint16_t>(y), static_cast<uint8_t>(m), static_cast<uint8_t>(d)};
                }
            }
            if (const auto* d = std::get_if<Date>(&arg)) return *d;
            throw std::runtime_error("DATE() argument must be DATE, TIMESTAMP, or date string.");
        }
        if (name == "TIME") {
            if (fn->args.empty()) throw std::runtime_error("TIME() requires an argument.");
            Value arg = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(arg)) return std::nullptr_t{};
            if (const auto* ts = std::get_if<Timestamp>(&arg)) return timestamp_to_time(*ts);
            if (const auto* str = std::get_if<std::string>(&arg)) {
                int h, m, sec;
                if (std::sscanf(str->c_str(), "%d:%d:%d", &h, &m, &sec) == 3) {
                    return Time{static_cast<uint8_t>(h), static_cast<uint8_t>(m), static_cast<uint8_t>(sec)};
                }
            }
            if (const auto* t = std::get_if<Time>(&arg)) return *t;
            throw std::runtime_error("TIME() argument must be TIME, TIMESTAMP, or time string.");
        }
        if (name == "EXTRACT") {
            if (fn->args.size() != 2) throw std::runtime_error("EXTRACT requires 2 arguments.");
            auto* part_lit = std::get_if<Literal>(&fn->args[0]);
            if (!part_lit || !std::holds_alternative<std::string>(*part_lit)) {
                throw std::runtime_error("EXTRACT part must be string literal.");
            }
            std::string part = std::get<std::string>(*part_lit);
            Value target = resolve_expression_to_value(fn->args[1], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(target)) return std::nullptr_t{};
            if (const auto* ts = std::get_if<Timestamp>(&target)) {
                return extract_part_from_timestamp(part, *ts);
            }
            if (const auto* d = std::get_if<Date>(&target)) {
                if (part == "year") return static_cast<double>(d->year);
                if (part == "month") return static_cast<double>(d->month);
                if (part == "day") return static_cast<double>(d->day);
                return 0.0;
            }
            if (const auto* s = std::get_if<std::string>(&target)) {
                if (auto ts = Parser::try_parse_timestamp(*s)) {
                    return extract_part_from_timestamp(part, *ts);
                }
            }
            throw std::runtime_error("EXTRACT target must be TIMESTAMP or DATE.");
        }
        if (name == "DATE_TRUNC") {
            if (fn->args.size() != 2) throw std::runtime_error("DATE_TRUNC requires 2 arguments.");
            Value unit_v = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            Value target = resolve_expression_to_value(fn->args[1], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(target)) return std::nullptr_t{};
            std::string unit = format_value_for_display(unit_v);
            std::transform(unit.begin(), unit.end(), unit.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            std::optional<Timestamp> ts;
            if (const auto* t = std::get_if<Timestamp>(&target)) ts = *t;
            else if (const auto* s = std::get_if<std::string>(&target)) ts = Parser::try_parse_timestamp(*s);
            if (!ts) throw std::runtime_error("DATE_TRUNC requires a TIMESTAMP argument.");
            std::tm tm = timestamp_to_tm(*ts);
            if (unit == "year") { tm.tm_mon = 0; tm.tm_mday = 1; tm.tm_hour = 0; tm.tm_min = 0; tm.tm_sec = 0; }
            else if (unit == "month") { tm.tm_mday = 1; tm.tm_hour = 0; tm.tm_min = 0; tm.tm_sec = 0; }
            else if (unit == "day") { tm.tm_hour = 0; tm.tm_min = 0; tm.tm_sec = 0; }
            else if (unit == "hour") { tm.tm_min = 0; tm.tm_sec = 0; }
            else if (unit == "minute") { tm.tm_sec = 0; }
#ifdef _WIN32
            std::time_t tt = _mkgmtime(&tm);
#else
            std::time_t tt = timegm(&tm);
#endif
            return Timestamp{static_cast<int64_t>(tt) * 1000000};
        }
        if (name == "DATEDIFF") {
            if (fn->args.size() != 2) throw std::runtime_error("DATEDIFF requires 2 arguments.");
            Value a = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            Value b = resolve_expression_to_value(fn->args[1], doc, params, ctx);
            auto to_date = [](const Value& v) -> std::optional<Date> {
                if (const auto* d = std::get_if<Date>(&v)) return *d;
                if (const auto* ts = std::get_if<Timestamp>(&v)) return timestamp_to_date(*ts);
                if (const auto* s = std::get_if<std::string>(&v)) {
                    int y, m, d;
                    if (std::sscanf(s->c_str(), "%d-%d-%d", &y, &m, &d) == 3)
                        return Date{static_cast<uint16_t>(y), static_cast<uint8_t>(m), static_cast<uint8_t>(d)};
                }
                return std::nullopt;
            };
            auto da = to_date(a);
            auto db = to_date(b);
            if (!da || !db) return std::nullptr_t{};
            return Value{static_cast<double>(date_to_epoch_days(*da) - date_to_epoch_days(*db))};
        }

        // --- Null / Conditional Functions ---
        if (name == "COALESCE" || name == "IFNULL") {
            for (const auto& a : fn->args) {
                Value v = resolve_expression_to_value(a, doc, params, ctx);
                if (!std::holds_alternative<std::nullptr_t>(v)) return v;
            }
            return std::nullptr_t{};
        }
        if (name == "NULLIF") {
            if (fn->args.size() != 2) throw std::runtime_error("NULLIF requires 2 arguments.");
            Value a = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            Value b = resolve_expression_to_value(fn->args[1], doc, params, ctx);
            if (values_equal(a, b)) return std::nullptr_t{};
            return a;
        }
        if (name == "GREATEST" || name == "LEAST") {
            if (fn->args.empty()) throw std::runtime_error(name + " requires at least 1 argument.");
            std::optional<Value> best;
            for (const auto& a : fn->args) {
                Value v = resolve_expression_to_value(a, doc, params, ctx);
                if (std::holds_alternative<std::nullptr_t>(v)) continue;
                if (!best.has_value()) {
                    best = v;
                } else {
                    int cmp = compare_values(v, *best);
                    if ((name == "GREATEST" && cmp > 0) || (name == "LEAST" && cmp < 0)) {
                        best = v;
                    }
                }
            }
            return best.value_or(Value{std::nullptr_t{}});
        }

        // --- String Functions ---
        if (name == "UPPER" || name == "UCASE") {
            if (fn->args.size() != 1) throw std::runtime_error("UPPER requires 1 argument.");
            Value v = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(v)) return std::nullptr_t{};
            std::string s = format_value_for_display(v);
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            return Value{s};
        }
        if (name == "LOWER" || name == "LCASE") {
            if (fn->args.size() != 1) throw std::runtime_error("LOWER requires 1 argument.");
            Value v = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(v)) return std::nullptr_t{};
            std::string s = format_value_for_display(v);
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return Value{s};
        }
        if (name == "LENGTH" || name == "CHAR_LENGTH" || name == "CHARACTER_LENGTH") {
            if (fn->args.size() != 1) throw std::runtime_error(name + " requires 1 argument.");
            Value v = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(v)) return std::nullptr_t{};
            return Value{static_cast<double>(format_value_for_display(v).size())};
        }
        if (name == "CONCAT") {
            std::string out;
            for (const auto& a : fn->args) {
                Value v = resolve_expression_to_value(a, doc, params, ctx);
                if (!std::holds_alternative<std::nullptr_t>(v)) {
                    out += format_value_for_display(v);
                }
            }
            return Value{out};
        }
        if (name == "CONCAT_WS") {
            if (fn->args.empty()) throw std::runtime_error("CONCAT_WS requires a separator.");
            Value sep_v = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(sep_v)) return std::nullptr_t{};
            std::string sep = format_value_for_display(sep_v);
            std::string out;
            bool first = true;
            for (size_t i = 1; i < fn->args.size(); ++i) {
                Value v = resolve_expression_to_value(fn->args[i], doc, params, ctx);
                if (std::holds_alternative<std::nullptr_t>(v)) continue;
                if (!first) out += sep;
                out += format_value_for_display(v);
                first = false;
            }
            return Value{out};
        }
        if (name == "SUBSTRING" || name == "SUBSTR") {
            if (fn->args.size() < 2 || fn->args.size() > 3) throw std::runtime_error(name + " requires 2 or 3 arguments.");
            Value s_v = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(s_v)) return std::nullptr_t{};
            std::string s = format_value_for_display(s_v);
            auto start_opt = get_as_numeric(resolve_expression_to_value(fn->args[1], doc, params, ctx));
            if (!start_opt) return std::nullptr_t{};
            // SQL SUBSTRING is 1-indexed
            int start_idx = static_cast<int>(*start_opt) - 1;
            if (start_idx < 0) start_idx = 0;
            if (static_cast<size_t>(start_idx) >= s.size()) return Value{std::string("")};
            if (fn->args.size() == 3) {
                auto len_opt = get_as_numeric(resolve_expression_to_value(fn->args[2], doc, params, ctx));
                if (!len_opt || *len_opt < 0) return Value{std::string("")};
                return Value{s.substr(static_cast<size_t>(start_idx), static_cast<size_t>(*len_opt))};
            }
            return Value{s.substr(static_cast<size_t>(start_idx))};
        }
        if (name == "TRIM" || name == "LTRIM" || name == "RTRIM") {
            if (fn->args.empty() || fn->args.size() > 2) throw std::runtime_error(name + " requires 1 or 2 arguments.");
            Value v = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(v)) return std::nullptr_t{};
            std::string s = format_value_for_display(v);
            std::string chars = " \t\r\n";
            if (fn->args.size() == 2) {
                chars = format_value_for_display(resolve_expression_to_value(fn->args[1], doc, params, ctx));
            }
            if (name == "TRIM" || name == "LTRIM") {
                size_t pos = s.find_first_not_of(chars);
                s = (pos == std::string::npos) ? "" : s.substr(pos);
            }
            if (name == "TRIM" || name == "RTRIM") {
                size_t pos = s.find_last_not_of(chars);
                s = (pos == std::string::npos) ? "" : s.substr(0, pos + 1);
            }
            return Value{s};
        }
        if (name == "REPLACE") {
            if (fn->args.size() != 3) throw std::runtime_error("REPLACE requires 3 arguments.");
            Value sv = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(sv)) return std::nullptr_t{};
            std::string s = format_value_for_display(sv);
            std::string from = format_value_for_display(resolve_expression_to_value(fn->args[1], doc, params, ctx));
            std::string to = format_value_for_display(resolve_expression_to_value(fn->args[2], doc, params, ctx));
            if (!from.empty()) {
                size_t pos = 0;
                while ((pos = s.find(from, pos)) != std::string::npos) {
                    s.replace(pos, from.size(), to);
                    pos += to.size();
                }
            }
            return Value{s};
        }
        if (name == "LEFT" || name == "RIGHT") {
            if (fn->args.size() != 2) throw std::runtime_error(name + " requires 2 arguments.");
            Value sv = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(sv)) return std::nullptr_t{};
            std::string s = format_value_for_display(sv);
            auto n_opt = get_as_numeric(resolve_expression_to_value(fn->args[1], doc, params, ctx));
            if (!n_opt || *n_opt <= 0) return Value{std::string("")};
            size_t n = static_cast<size_t>(*n_opt);
            if (n >= s.size()) return Value{s};
            if (name == "LEFT") return Value{s.substr(0, n)};
            return Value{s.substr(s.size() - n)};
        }
        if (name == "REVERSE") {
            if (fn->args.size() != 1) throw std::runtime_error("REVERSE requires 1 argument.");
            Value sv = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(sv)) return std::nullptr_t{};
            std::string s = format_value_for_display(sv);
            std::reverse(s.begin(), s.end());
            return Value{s};
        }
        if (name == "POSITION" || name == "INSTR") {
            if (fn->args.size() != 2) throw std::runtime_error(name + " requires 2 arguments.");
            Value v0 = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            Value v1 = resolve_expression_to_value(fn->args[1], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(v0) || std::holds_alternative<std::nullptr_t>(v1)) return std::nullptr_t{};
            // POSITION(sub IN str) vs INSTR(str, sub)
            std::string needle = (name == "POSITION") ? format_value_for_display(v0) : format_value_for_display(v1);
            std::string haystack = (name == "POSITION") ? format_value_for_display(v1) : format_value_for_display(v0);
            size_t found = haystack.find(needle);
            return Value{found == std::string::npos ? 0.0 : static_cast<double>(found + 1)};
        }

        // --- Math Functions ---
        if (name == "ABS") {
            if (fn->args.size() != 1) throw std::runtime_error("ABS requires 1 argument.");
            Value v = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(v)) return std::nullptr_t{};
            auto num = get_as_numeric(v);
            if (!num) throw std::runtime_error("ABS requires a numeric argument.");
            return Value{std::fabs(*num)};
        }
        if (name == "ROUND") {
            if (fn->args.empty() || fn->args.size() > 2) throw std::runtime_error("ROUND requires 1 or 2 arguments.");
            Value v = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(v)) return std::nullptr_t{};
            auto num = get_as_numeric(v);
            if (!num) throw std::runtime_error("ROUND requires a numeric argument.");
            int decimals = 0;
            if (fn->args.size() == 2) {
                auto d_opt = get_as_numeric(resolve_expression_to_value(fn->args[1], doc, params, ctx));
                if (d_opt) decimals = static_cast<int>(*d_opt);
            }
            double factor = std::pow(10.0, decimals);
            return Value{std::round(*num * factor) / factor};
        }
        if (name == "CEIL" || name == "CEILING") {
            if (fn->args.size() != 1) throw std::runtime_error(name + " requires 1 argument.");
            Value v = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(v)) return std::nullptr_t{};
            auto num = get_as_numeric(v);
            if (!num) throw std::runtime_error(name + " requires a numeric argument.");
            return Value{std::ceil(*num)};
        }
        if (name == "FLOOR") {
            if (fn->args.size() != 1) throw std::runtime_error("FLOOR requires 1 argument.");
            Value v = resolve_expression_to_value(fn->args[0], doc, params, ctx);
            if (std::holds_alternative<std::nullptr_t>(v)) return std::nullptr_t{};
            auto num = get_as_numeric(v);
            if (!num) throw std::runtime_error("FLOOR requires a numeric argument.");
            return Value{std::floor(*num)};
        }
        if (name == "MOD") {
            if (fn->args.size() != 2) throw std::runtime_error("MOD requires 2 arguments.");
            auto a = get_as_numeric(resolve_expression_to_value(fn->args[0], doc, params, ctx));
            auto b = get_as_numeric(resolve_expression_to_value(fn->args[1], doc, params, ctx));
            if (!a || !b) return std::nullptr_t{};
            if (*b == 0.0) throw std::runtime_error("Division by zero in MOD");
            return Value{std::fmod(*a, *b)};
        }
        if (name == "POWER" || name == "POW") {
            if (fn->args.size() != 2) throw std::runtime_error(name + " requires 2 arguments.");
            auto a = get_as_numeric(resolve_expression_to_value(fn->args[0], doc, params, ctx));
            auto b = get_as_numeric(resolve_expression_to_value(fn->args[1], doc, params, ctx));
            if (!a || !b) return std::nullptr_t{};
            return Value{std::pow(*a, *b)};
        }
        if (name == "SQRT") {
            if (fn->args.size() != 1) throw std::runtime_error("SQRT requires 1 argument.");
            auto a = get_as_numeric(resolve_expression_to_value(fn->args[0], doc, params, ctx));
            if (!a) return std::nullptr_t{};
            if (*a < 0.0) throw std::runtime_error("SQRT of negative number");
            return Value{std::sqrt(*a)};
        }
        if (name == "SIGN") {
            if (fn->args.size() != 1) throw std::runtime_error("SIGN requires 1 argument.");
            auto a = get_as_numeric(resolve_expression_to_value(fn->args[0], doc, params, ctx));
            if (!a) return std::nullptr_t{};
            return Value{(*a > 0.0) ? 1.0 : ((*a < 0.0) ? -1.0 : 0.0)};
        }
        if (name == "LN") {
            if (fn->args.size() != 1) throw std::runtime_error("LN requires 1 argument.");
            auto a = get_as_numeric(resolve_expression_to_value(fn->args[0], doc, params, ctx));
            if (!a) return std::nullptr_t{};
            return Value{std::log(*a)};
        }
        if (name == "LOG" || name == "LOG10") {
            if (fn->args.size() != 1) throw std::runtime_error(name + " requires 1 argument.");
            auto a = get_as_numeric(resolve_expression_to_value(fn->args[0], doc, params, ctx));
            if (!a) return std::nullptr_t{};
            return Value{std::log10(*a)};
        }
        if (name == "EXP") {
            if (fn->args.size() != 1) throw std::runtime_error("EXP requires 1 argument.");
            auto a = get_as_numeric(resolve_expression_to_value(fn->args[0], doc, params, ctx));
            if (!a) return std::nullptr_t{};
            return Value{std::exp(*a)};
        }

        throw std::runtime_error("Unsupported function: " + name);
    }

    if (const auto* binary_expr_ptr = std::get_if<std::shared_ptr<BinaryExpression>>(&expr)) {
        const auto& binary_expr = *binary_expr_ptr;
        const std::string& op = binary_expr->op;

        if (op == "=" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=" ||
            op == "LIKE" || op == "ILIKE") {
            return Value{evaluate_expression(expr, doc, params, ctx)};
        }

        Value left_val = resolve_expression_to_value(binary_expr->left, doc, params, ctx);
        Value right_val = resolve_expression_to_value(binary_expr->right, doc, params, ctx);

        if (op == "||") {
            if (std::holds_alternative<std::nullptr_t>(left_val) || std::holds_alternative<std::nullptr_t>(right_val)) {
                return std::nullptr_t{};
            }
            return Value{format_value_for_display(left_val) + format_value_for_display(right_val)};
        }

        if (std::holds_alternative<std::nullptr_t>(left_val) || std::holds_alternative<std::nullptr_t>(right_val)) {
            return std::nullptr_t{};
        }

        auto left_num_opt = get_as_numeric(left_val);
        auto right_num_opt = get_as_numeric(right_val);

        if (left_num_opt && right_num_opt) {
            if (op == "+") return *left_num_opt + *right_num_opt;
            if (op == "-") return *left_num_opt - *right_num_opt;
            if (op == "*") return *left_num_opt * *right_num_opt;
            if (op == "/") {
                if (*right_num_opt == 0) throw std::runtime_error("Division by zero");
                return *left_num_opt / *right_num_opt;
            }
        }

        if (const auto* left_ts = std::get_if<Timestamp>(&left_val)) {
            if (const auto* right_interval = std::get_if<Timestamp>(&right_val)) {
                if (op == "+") return Timestamp{left_ts->microseconds_since_epoch_utc + right_interval->microseconds_since_epoch_utc};
                if (op == "-") return Timestamp{left_ts->microseconds_since_epoch_utc - right_interval->microseconds_since_epoch_utc};
            }
        }

        if (const auto* left_date = std::get_if<Date>(&left_val)) {
            if (const auto* right_interval = std::get_if<Timestamp>(&right_val)) {
                std::tm tm{};
                tm.tm_year = left_date->year - 1900;
                tm.tm_mon = left_date->month - 1;
                tm.tm_mday = left_date->day;
#ifdef _WIN32
                std::time_t base = _mkgmtime(&tm);
#else
                std::time_t base = timegm(&tm);
#endif
                auto micros = static_cast<int64_t>(base) * 1000000;
                if (op == "+") micros += right_interval->microseconds_since_epoch_utc;
                else if (op == "-") micros -= right_interval->microseconds_since_epoch_utc;
                else throw std::runtime_error("Unsupported DATE arithmetic operation.");
                return timestamp_to_date(Timestamp{micros});
            }
        }

        throw std::runtime_error("Unsupported arithmetic operation or type mismatch.");
    }

    throw std::runtime_error("Unsupported expression type for value resolution.");
}

// Evaluate an expression against a document as a boolean condition
bool evaluate_expression(const Expression& expr, const Document& doc,
                         const std::vector<Literal>& params,
                         const EvalContext* ctx) {
    if (const auto* logical_expr_ptr = std::get_if<std::shared_ptr<LogicalExpression>>(&expr)) {
        const auto& logical_expr = *logical_expr_ptr;
        if (logical_expr->op == "AND") {
            return evaluate_expression(logical_expr->left, doc, params, ctx) &&
                   evaluate_expression(logical_expr->right, doc, params, ctx);
        } else if (logical_expr->op == "OR") {
            return evaluate_expression(logical_expr->left, doc, params, ctx) ||
                   evaluate_expression(logical_expr->right, doc, params, ctx);
        }
    } else if (const auto* unary_ptr = std::get_if<std::shared_ptr<UnaryExpression>>(&expr)) {
        if ((*unary_ptr)->op == "NOT") {
            return !evaluate_expression((*unary_ptr)->operand, doc, params, ctx);
        }
        return is_truthy(resolve_expression_to_value(expr, doc, params, ctx));
    } else if (const auto* is_null_ptr = std::get_if<std::shared_ptr<IsNullExpression>>(&expr)) {
        Value v = resolve_expression_to_value((*is_null_ptr)->value, doc, params, ctx);
        bool is_null = std::holds_alternative<std::nullptr_t>(v);
        return (*is_null_ptr)->negated ? !is_null : is_null;
    } else if (const auto* in_ptr = std::get_if<std::shared_ptr<InExpression>>(&expr)) {
        const auto& in_expr = *in_ptr;
        Value target = resolve_expression_to_value(in_expr->value, doc, params, ctx);
        if (std::holds_alternative<std::nullptr_t>(target)) {
            return false; // SQL semantics: NULL IN (...) is UNKNOWN/false
        }
        bool matched = false;
        if (in_expr->subquery) {
            if (!ctx || !ctx->storage) {
                throw std::runtime_error("IN subquery requires storage context.");
            }
            EvalContext sub_ctx{ctx->storage, ctx->ctes, &doc, "", ctx->current_alias};
            auto rows = execute_select_statement_with_context(*ctx->storage, *in_expr->subquery, params, &sub_ctx);
            for (const auto& row : rows) {
                Value item = row.elements.empty() ? Value{row.id} : row.elements[0].value;
                if (!std::holds_alternative<std::nullptr_t>(item) && values_equal(target, item)) {
                    matched = true;
                    break;
                }
            }
        } else {
            for (const auto& item_expr : in_expr->list) {
                Value item = resolve_expression_to_value(item_expr, doc, params, ctx);
                if (!std::holds_alternative<std::nullptr_t>(item) && values_equal(target, item)) {
                    matched = true;
                    break;
                }
            }
        }
        return in_expr->negated ? !matched : matched;
    } else if (const auto* exists_ptr = std::get_if<std::shared_ptr<ExistsExpression>>(&expr)) {
        if (!ctx || !ctx->storage) {
            throw std::runtime_error("EXISTS subquery requires storage context.");
        }
        EvalContext sub_ctx{ctx->storage, ctx->ctes, &doc, "", ctx->current_alias};
        auto rows = execute_select_statement_with_context(*ctx->storage, *(*exists_ptr)->subquery, params, &sub_ctx);
        bool has_rows = !rows.empty();
        return (*exists_ptr)->negated ? !has_rows : has_rows;
    } else if (const auto* between_expr_ptr = std::get_if<std::shared_ptr<BetweenExpression>>(&expr)) {
        const auto& between_expr = *between_expr_ptr;
        Value value = resolve_expression_to_value(between_expr->value, doc, params, ctx);
        Value lower = resolve_expression_to_value(between_expr->lower, doc, params, ctx);
        Value upper = resolve_expression_to_value(between_expr->upper, doc, params, ctx);
        if (std::holds_alternative<std::nullptr_t>(value) ||
            std::holds_alternative<std::nullptr_t>(lower) ||
            std::holds_alternative<std::nullptr_t>(upper)) {
            return false;
        }
        bool in_range = false;

        auto v_num = get_as_numeric(value);
        auto l_num = get_as_numeric(lower);
        auto u_num = get_as_numeric(upper);
        if (v_num && l_num && u_num) {
            in_range = (*v_num >= *l_num && *v_num <= *u_num);
        } else if (auto v_date = std::get_if<Date>(&value)) {
            if (auto l_date = std::get_if<Date>(&lower)) {
                if (auto u_date = std::get_if<Date>(&upper)) {
                    in_range = !(*v_date < *l_date) && !(*u_date < *v_date);
                }
            }
        } else if (auto v_ts = std::get_if<Timestamp>(&value)) {
            if (auto l_ts = std::get_if<Timestamp>(&lower)) {
                if (auto u_ts = std::get_if<Timestamp>(&upper)) {
                    in_range = (*v_ts >= *l_ts) && (*v_ts <= *u_ts);
                }
            }
        } else {
            in_range = (compare_values(value, lower) >= 0 && compare_values(value, upper) <= 0);
        }

        return between_expr->negated ? !in_range : in_range;
    } else if (const auto* binary_expr_ptr = std::get_if<std::shared_ptr<BinaryExpression>>(&expr)) {
        const auto& binary_expr = *binary_expr_ptr;

        Value left_value = resolve_expression_to_value(binary_expr->left, doc, params, ctx);
        Value right_value = resolve_expression_to_value(binary_expr->right, doc, params, ctx);

        const std::string& op = binary_expr->op;

        if (const auto* left_date = std::get_if<Date>(&left_value)) {
            if (const auto* right_date = std::get_if<Date>(&right_value)) {
                if (op == "=") return *left_date == *right_date;
                if (op == "!=") return !(*left_date == *right_date);
                if (op == ">") return *right_date < *left_date;
                if (op == "<") return *left_date < *right_date;
                if (op == ">=") return !(*left_date < *right_date);
                if (op == "<=") return !(*right_date < *left_date);
                return false;
            }
        }

        if (const auto* left_time = std::get_if<Time>(&left_value)) {
            if (const auto* right_time = std::get_if<Time>(&right_value)) {
                if (op == "=") return *left_time == *right_time;
                if (op == "!=") return !(*left_time == *right_time);
                if (op == ">") return *right_time < *left_time;
                if (op == "<") return *left_time < *right_time;
                if (op == ">=") return !(*left_time < *right_time);
                if (op == "<=") return !(*right_time < *left_time);
                return false;
            }
        }

        if (const auto* left_dt = std::get_if<DateTime>(&left_value)) {
            if (const auto* right_dt = std::get_if<DateTime>(&right_value)) {
                if (op == "=") return *left_dt == *right_dt;
                if (op == "!=") return *left_dt != *right_dt;
                if (op == ">") return *left_dt > *right_dt;
                if (op == "<") return *left_dt < *right_dt;
                if (op == ">=") return *left_dt >= *right_dt;
                if (op == "<=") return *left_dt <= *right_dt;
                return false;
            }
        }

        if (const auto* left_ts = std::get_if<TissDB::Timestamp>(&left_value)) {
            if (const auto* right_ts = std::get_if<TissDB::Timestamp>(&right_value)) {
                if (op == "=") return *left_ts == *right_ts;
                if (op == "!=") return *left_ts != *right_ts;
                if (op == ">") return *left_ts > *right_ts;
                if (op == "<") return *left_ts < *right_ts;
                if (op == ">=") return *left_ts >= *right_ts;
                if (op == "<=") return *left_ts <= *right_ts;
                return false;
            }
        }

        if (std::holds_alternative<TissDB::Timestamp>(left_value) ||
            std::holds_alternative<TissDB::Timestamp>(right_value)) {
            auto as_timestamp = [](const Value& v) -> std::optional<TissDB::Timestamp> {
                if (const auto* ts = std::get_if<TissDB::Timestamp>(&v)) return *ts;
                if (const auto* str = std::get_if<std::string>(&v)) return Parser::try_parse_timestamp(*str);
                return std::nullopt;
            };
            auto left_ts = as_timestamp(left_value);
            auto right_ts = as_timestamp(right_value);
            if (!left_ts || !right_ts) {
                return false;
            }
            if (op == "=") return *left_ts == *right_ts;
            if (op == "!=") return *left_ts != *right_ts;
            if (op == ">") return *left_ts > *right_ts;
            if (op == "<") return *left_ts < *right_ts;
            if (op == ">=") return *left_ts >= *right_ts;
            if (op == "<=") return *left_ts <= *right_ts;
            return false;
        }

        auto left_num_opt = get_as_numeric(left_value);
        auto right_num_opt = get_as_numeric(right_value);

        if (left_num_opt && right_num_opt) {
            double left_num = *left_num_opt;
            double right_num = *right_num_opt;
            if (op == "=") return left_num == right_num;
            if (op == "!=") return left_num != right_num;
            if (op == ">") return left_num > right_num;
            if (op == "<") return left_num < right_num;
            if (op == ">=") return left_num >= right_num;
            if (op == "<=") return left_num <= right_num;
        }

        auto left_str_opt = get_as_string(left_value);
        auto right_str_opt = get_as_string(right_value);

        if (left_str_opt && right_str_opt) {
            const std::string& left_str = *left_str_opt;
            const std::string& right_str = *right_str_opt;
            if (op == "=") return left_str == right_str;
            if (op == "!=") return left_str != right_str;
            if (op == ">") return left_str > right_str;
            if (op == "<") return left_str < right_str;
            if (op == ">=") return left_str >= right_str;
            if (op == "<=") return left_str <= right_str;
            if (op == "LIKE" || op == "ILIKE") {
                return like_match(left_str, right_str, op == "ILIKE");
            }
        }
        return false;
    } else {
        // Bare boolean / identifier / function / CASE expression in WHERE or HAVING
        return is_truthy(resolve_expression_to_value(expr, doc, params, ctx));
    }
    return false;
}

Literal evaluate_update_expression(const Expression& expr, const Document& doc,
                                   const std::vector<Literal>& params,
                                   const EvalContext* ctx) {
    Value resolved_value = resolve_expression_to_value(expr, doc, params, ctx);
    return value_to_literal(resolved_value);
}

std::string get_aggregate_result_key(const AggregateFunction& agg_func) {
    if (agg_func.type == AggregateType::STDDEV) {
        return "stddev";
    }
    std::string key;
    switch (agg_func.type) {
        case AggregateType::COUNT: key = "COUNT"; break;
        case AggregateType::AVG:   key = "AVG";   break;
        case AggregateType::SUM:   key = "SUM";   break;
        case AggregateType::MIN:   key = "MIN";   break;
        case AggregateType::MAX:   key = "MAX";   break;
        case AggregateType::STDDEV: return "stddev";
        case AggregateType::STDDEV_SAMP: key = "STDDEV_SAMP"; break;
        case AggregateType::VARIANCE: key = "VARIANCE"; break;
        case AggregateType::VAR_SAMP: key = "VAR_SAMP"; break;
        case AggregateType::STRING_AGG: key = "STRING_AGG"; break;
    }
    key += "(";
    if (agg_func.distinct) key += "DISTINCT ";
    if (agg_func.field_name.has_value()) {
        key += agg_func.field_name.value();
    } else {
        key += "*";
    }
    key += ")";
    return key;
}

std::string get_aggregate_output_key(const AggregateFunction& agg_func) {
    if (!agg_func.alias.empty()) return agg_func.alias;
    return get_aggregate_result_key(agg_func);
}

void process_aggregation(std::map<std::string, AggregateResult>& results_map,
                         const std::string& result_key,
                         const Document& doc,
                         const AggregateFunction& agg_func,
                         const std::vector<Literal>& params,
                         const EvalContext* ctx) {
    if (agg_func.type == AggregateType::COUNT && !agg_func.field_name.has_value() && !agg_func.expr.has_value()) {
        results_map[result_key].count++;
        return;
    }

    Value resolved_val{std::nullptr_t{}};
    bool has_value = false;

    if (agg_func.expr.has_value()) {
        resolved_val = resolve_expression_to_value(*agg_func.expr, doc, params, ctx);
        has_value = !std::holds_alternative<std::nullptr_t>(resolved_val);
    } else if (agg_func.field_name.has_value()) {
        const Value* value_ptr = get_value_from_doc(doc, agg_func.field_name.value());
        if (!value_ptr) {
            const auto& f = agg_func.field_name.value();
            if (auto dot = f.find('.'); dot != std::string::npos) {
                value_ptr = get_value_from_doc(doc, f.substr(dot + 1));
            }
        }
        if (value_ptr && !std::holds_alternative<std::nullptr_t>(*value_ptr)) {
            resolved_val = *value_ptr;
            has_value = true;
        }
    }

    if (!has_value) return;

    auto& result = results_map[result_key];

    if (agg_func.distinct) {
        std::string dk = value_to_canonical_key(resolved_val);
        if (!result.distinct_keys.insert(dk).second) {
            return;
        }
    }

    if (agg_func.type == AggregateType::COUNT) {
        result.count++;
        return;
    }

    if (agg_func.type == AggregateType::STRING_AGG) {
        result.string_values.push_back(format_value_for_display(resolved_val));
        return;
    }

    if (auto num_val_opt = get_as_numeric(resolved_val)) {
        double num_val = *num_val_opt;
        switch (agg_func.type) {
            case AggregateType::SUM:
                result.sum += num_val;
                break;
            case AggregateType::AVG:
            case AggregateType::STDDEV:
            case AggregateType::STDDEV_SAMP:
            case AggregateType::VARIANCE:
            case AggregateType::VAR_SAMP:
                result.sum += num_val;
                result.sum_sq += num_val * num_val;
                result.avg_count++;
                result.numeric_values.push_back(num_val);
                break;
            case AggregateType::MIN:
                if (!result.min.has_value() || num_val < result.min.value()) {
                    result.min = num_val;
                }
                break;
            case AggregateType::MAX:
                if (!result.max.has_value() || num_val > result.max.value()) {
                    result.max = num_val;
                }
                break;
            default:
                break;
        }
    } else if (auto str_val_opt = get_as_string(resolved_val)) {
        const std::string& str_val = *str_val_opt;
        switch (agg_func.type) {
            case AggregateType::MIN:
                if (!result.min_str.has_value() || str_val < result.min_str.value()) {
                    result.min_str = str_val;
                }
                break;
            case AggregateType::MAX:
                if (!result.max_str.has_value() || str_val > result.max_str.value()) {
                    result.max_str = str_val;
                }
                break;
            default:
                break;
        }
    } else {
        // Date, Time, DateTime, Timestamp MIN/MAX
        if (agg_func.type == AggregateType::MIN) {
            if (!result.min_val.has_value() || compare_values(resolved_val, *result.min_val) < 0) {
                result.min_val = resolved_val;
            }
        } else if (agg_func.type == AggregateType::MAX) {
            if (!result.max_val.has_value() || compare_values(resolved_val, *result.max_val) > 0) {
                result.max_val = resolved_val;
            }
        }
    }
}

Value finalize_aggregation(const AggregateResult& result, const AggregateFunction& agg_func) {
    switch (agg_func.type) {
        case AggregateType::SUM:
            return Value{result.sum};
        case AggregateType::AVG:
            return Value{result.avg_count > 0 ? result.sum / static_cast<double>(result.avg_count) : 0.0};
        case AggregateType::COUNT:
            return Value{static_cast<double>(result.count)};
        case AggregateType::MIN:
            if (result.min_str.has_value()) return Value{result.min_str.value()};
            if (result.min_val.has_value()) return result.min_val.value();
            return Value{result.min.value_or(0.0)};
        case AggregateType::MAX:
            if (result.max_str.has_value()) return Value{result.max_str.value()};
            if (result.max_val.has_value()) return result.max_val.value();
            return Value{result.max.value_or(0.0)};
        case AggregateType::STDDEV:
        case AggregateType::VARIANCE: {
            if (result.avg_count == 0) return Value{0.0};
            double mean = result.sum / static_cast<double>(result.avg_count);
            double sum_dev_sq = 0.0;
            for (double x : result.numeric_values) {
                double d = x - mean;
                sum_dev_sq += d * d;
            }
            double var = sum_dev_sq / static_cast<double>(result.avg_count);
            return Value{agg_func.type == AggregateType::VARIANCE ? var : std::sqrt(var)};
        }
        case AggregateType::STDDEV_SAMP:
        case AggregateType::VAR_SAMP: {
            if (result.avg_count <= 1) return Value{0.0};
            double mean = result.sum / static_cast<double>(result.avg_count);
            double sum_dev_sq = 0.0;
            for (double x : result.numeric_values) {
                double d = x - mean;
                sum_dev_sq += d * d;
            }
            double var = sum_dev_sq / static_cast<double>(result.avg_count - 1);
            return Value{agg_func.type == AggregateType::VAR_SAMP ? var : std::sqrt(var)};
        }
        case AggregateType::STRING_AGG: {
            std::string out;
            for (size_t i = 0; i < result.string_values.size(); ++i) {
                if (i > 0) out += agg_func.delimiter;
                out += result.string_values[i];
            }
            return Value{out};
        }
    }
    return std::nullptr_t{};
}

Document combine_documents(const Document& doc1, const std::string& alias1, const Document& doc2, const std::string& alias2) {
    Document combined_doc;
    combined_doc.id = doc1.id + "_" + doc2.id;

    // If doc1 is already a combined document from a prior join, preserve its qualified keys
    bool doc1_already_qualified = false;
    for (const auto& elem : doc1.elements) {
        if (elem.key.find('.') != std::string::npos) {
            doc1_already_qualified = true;
            break;
        }
    }

    if (doc1_already_qualified) {
        for (const auto& elem : doc1.elements) {
            combined_doc.elements.push_back(elem);
        }
    } else {
        if (!alias1.empty()) {
            combined_doc.elements.push_back({alias1 + "._id", doc1.id});
            for (const auto& elem : doc1.elements) {
                combined_doc.elements.push_back({alias1 + "." + elem.key, elem.value});
            }
        } else {
            for (const auto& elem : doc1.elements) {
                combined_doc.elements.push_back(elem);
            }
        }
    }

    if (!alias2.empty()) {
        combined_doc.elements.push_back({alias2 + "._id", doc2.id});
        for (const auto& elem : doc2.elements) {
            combined_doc.elements.push_back({alias2 + "." + elem.key, elem.value});
        }
    } else {
        for (const auto& elem : doc2.elements) {
            combined_doc.elements.push_back(elem);
        }
    }

    return combined_doc;
}

void extract_equality_conditions(const Expression& expr, std::map<std::string, std::string>& conditions) {
    if (const auto* logical_expr_ptr = std::get_if<std::shared_ptr<LogicalExpression>>(&expr)) {
        const auto& logical_expr = *logical_expr_ptr;
        if (logical_expr->op == "AND") {
            extract_equality_conditions(logical_expr->left, conditions);
            extract_equality_conditions(logical_expr->right, conditions);
        }
    } else if (const auto* binary_expr_ptr = std::get_if<std::shared_ptr<BinaryExpression>>(&expr)) {
        const auto& binary_expr = *binary_expr_ptr;
        if (binary_expr->op == "=") {
            const auto* left_ident = std::get_if<Identifier>(&binary_expr->left);
            const auto* right_literal = std::get_if<Literal>(&binary_expr->right);
            if (left_ident && right_literal) {
                if (const auto* str_lit = std::get_if<std::string>(right_literal)) {
                    conditions[left_ident->name] = *str_lit;
                }
            }
        }
    }
}

const Value* get_value_from_doc(const Document& doc, const std::string& key) {
    if (key == "id" || key == "_id") {
        // Prefer an explicit element if one exists (e.g. from projection/alias), else doc.id
        for (const auto& elem : doc.elements) {
            if (elem.key == key) return &elem.value;
        }
        static thread_local Value id_val;
        id_val = doc.id;
        return &id_val;
    }
    for (const auto& elem : doc.elements) {
        if (elem.key == key) {
            return &elem.value;
        }
    }
    return nullptr;
}

std::string value_to_string(const Value& value) {
    std::stringstream ss;
    if (const auto* str_val = std::get_if<std::string>(&value)) {
        ss << *str_val;
    } else if (const auto* num_val = std::get_if<double>(&value)) {
        ss << *num_val;
    } else if (const auto* bool_val = std::get_if<bool>(&value)) {
        ss << (*bool_val ? "true" : "false");
    } else if (std::holds_alternative<std::nullptr_t>(value)) {
        ss << "null";
    } else if (const auto* ts_val = std::get_if<Timestamp>(&value)) {
        ss << ts_val->microseconds_since_epoch_utc;
    } else if (const auto* d_val = std::get_if<Date>(&value)) {
        ss << std::setfill('0') << std::setw(4) << d_val->year << "-"
           << std::setw(2) << static_cast<int>(d_val->month) << "-"
           << std::setw(2) << static_cast<int>(d_val->day);
    } else if (const auto* t_val = std::get_if<Time>(&value)) {
        ss << std::setfill('0') << std::setw(2) << static_cast<int>(t_val->hour) << ":"
           << std::setw(2) << static_cast<int>(t_val->minute) << ":"
           << std::setw(2) << static_cast<int>(t_val->second);
    } else if (const auto* dt_val = std::get_if<DateTime>(&value)) {
        std::time_t tt = std::chrono::system_clock::to_time_t(*dt_val);
        std::tm tm{};
#ifdef _WIN32
        gmtime_s(&tm, &tt);
#else
        gmtime_r(&tt, &tm);
#endif
        ss << std::put_time(&tm, "%Y-%m-%d %H:%M:%S");
    }
    return ss.str();
}

Document project_document(const Document& doc,
                          const std::vector<SelectItem>& fields,
                          const std::vector<Literal>& params,
                          const EvalContext* ctx) {
    Document projected_doc;
    projected_doc.id = doc.id;

    for (const auto& field_variant : fields) {
        if (const auto* ident_str_ptr = std::get_if<std::string>(&field_variant)) {
            const std::string& name = *ident_str_ptr;
            if (name == "*") {
                for (const auto& elem : doc.elements) {
                    projected_doc.elements.push_back(elem);
                }
            } else if (name.size() > 2 && name.substr(name.size() - 2) == ".*") {
                std::string prefix = name.substr(0, name.size() - 1); // "table."
                for (const auto& elem : doc.elements) {
                    if (elem.key.rfind(prefix, 0) == 0) {
                        projected_doc.elements.push_back(elem);
                    }
                }
            } else {
                bool found = false;
                if (name == "_id" || name == "id") {
                    const Value* v = get_value_from_doc(doc, name);
                    if (v) {
                        projected_doc.elements.push_back({name, *v});
                        found = true;
                    }
                }
                if (!found) {
                    for (const auto& elem : doc.elements) {
                        if (elem.key == name) {
                            projected_doc.elements.push_back(elem);
                            found = true;
                            break;
                        }
                    }
                }
                if (!found) {
                    std::string unqualified = name;
                    if (auto dot_pos = name.find('.'); dot_pos != std::string::npos) {
                        unqualified = name.substr(dot_pos + 1);
                    }
                    for (const auto& elem : doc.elements) {
                        if (elem.key == unqualified) {
                            projected_doc.elements.push_back({name, elem.value});
                            break;
                        }
                    }
                }
            }
        } else if (const auto* agg_func = std::get_if<AggregateFunction>(&field_variant)) {
            std::string lookup_key = get_aggregate_result_key(*agg_func);
            std::string out_key = get_aggregate_output_key(*agg_func);
            for (const auto& elem : doc.elements) {
                if (elem.key == lookup_key || elem.key == out_key) {
                    projected_doc.elements.push_back({out_key, elem.value});
                    break;
                }
            }
        } else if (const auto* sel_expr = std::get_if<SelectExpression>(&field_variant)) {
            std::string out_key = !sel_expr->alias.empty() ? sel_expr->alias : sel_expr->raw_label;
            // If a window function already wrote its computed value under out_key, reuse it
            if (std::holds_alternative<std::shared_ptr<WindowExpression>>(sel_expr->expr)) {
                const Value* pre = get_value_from_doc(doc, out_key);
                projected_doc.elements.push_back({out_key, pre ? *pre : Value{std::nullptr_t{}}});
            } else {
                Value val = resolve_expression_to_value(sel_expr->expr, doc, params, ctx);
                projected_doc.elements.push_back({out_key, std::move(val)});
            }
        }
    }

    return projected_doc;
}

void sort_documents(std::vector<Document>& docs,
                    const std::vector<OrderByItem>& order_by_items,
                    const std::vector<Literal>& params,
                    const EvalContext* ctx,
                    const std::vector<SelectItem>* select_fields) {
    if (order_by_items.empty() || docs.size() <= 1) return;

    auto resolve_order_val = [&](const OrderByItem& item, const Document& d) -> Value {
        // Support ORDER BY 1, 2 (1-based column ordinal)
        if (const auto* lit = std::get_if<Literal>(&item.expr)) {
            if (const auto* num = std::get_if<double>(lit)) {
                size_t ord = static_cast<size_t>(*num);
                if (ord >= 1 && select_fields && ord <= select_fields->size()) {
                    const auto& sf = (*select_fields)[ord - 1];
                    if (const auto* s = std::get_if<std::string>(&sf)) {
                        const Value* v = get_value_from_doc(d, *s);
                        return v ? *v : Value{std::nullptr_t{}};
                    } else if (const auto* agg = std::get_if<AggregateFunction>(&sf)) {
                        const Value* v = get_value_from_doc(d, get_aggregate_output_key(*agg));
                        if (!v) v = get_value_from_doc(d, get_aggregate_result_key(*agg));
                        return v ? *v : Value{std::nullptr_t{}};
                    } else if (const auto* se = std::get_if<SelectExpression>(&sf)) {
                        std::string k = !se->alias.empty() ? se->alias : se->raw_label;
                        const Value* v = get_value_from_doc(d, k);
                        if (v) return *v;
                        return resolve_expression_to_value(se->expr, d, params, ctx);
                    }
                } else if (ord >= 1 && ord <= d.elements.size()) {
                    return d.elements[ord - 1].value;
                }
            }
        }
        return resolve_expression_to_value(item.expr, d, params, ctx);
    };

    std::stable_sort(docs.begin(), docs.end(), [&](const Document& a, const Document& b) {
        for (const auto& item : order_by_items) {
            Value va = resolve_order_val(item, a);
            Value vb = resolve_order_val(item, b);

            bool a_null = std::holds_alternative<std::nullptr_t>(va);
            bool b_null = std::holds_alternative<std::nullptr_t>(vb);

            if (a_null && b_null) continue;
            if (a_null || b_null) {
                bool nf = item.nulls_first.has_value() ? *item.nulls_first : item.descending;
                return a_null ? nf : !nf;
            }

            int cmp = compare_values(va, vb);
            if (cmp != 0) {
                return item.descending ? (cmp > 0) : (cmp < 0);
            }
        }
        return false;
    });
}

} // namespace Query
} // namespace TissDB
