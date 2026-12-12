#include "TissQLClass.h"
#include "query/executor.h"
#include "query/parser.h"
#include "storage/lsm_tree.h"
#include <filesystem>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

namespace {

TissDB::Query::QueryResult run_sql(TissDB::Storage::LSMTree& db, const std::string& sql) {
    TissDB::Query::Parser parser;
    TissDB::Query::Executor executor(db);
    return executor.execute(parser.parse(sql), {});
}

} // namespace

// @Card: tissql_standard_sql_empirical_verification
// TOOLS: g++, tissdb/query
// PARAMETERS: tissdb.facts
// RESULTS: tissql_distinct_count == 3, tissql_having_count == 1, tissql_window_count == 3, tissql_set_intersect_count == 1, tissql_suite_score == 100
int tissql_verification(const std::map<std::string, std::string>& facts) {
    fs::path temp_dir = fs::temp_directory_path() / "quanta_tissu_sdd_tissql";
    fs::remove_all(temp_dir);

    int exp_distinct = facts.count("tissql_expected_distinct_rows") ? std::stoi(facts.at("tissql_expected_distinct_rows")) : 3;
    int exp_having = facts.count("tissql_expected_having_rows") ? std::stoi(facts.at("tissql_expected_having_rows")) : 1;
    int exp_window = facts.count("tissql_expected_window_rows") ? std::stoi(facts.at("tissql_expected_window_rows")) : 3;
    int exp_intersect = facts.count("tissql_expected_set_intersect_rows") ? std::stoi(facts.at("tissql_expected_set_intersect_rows")) : 1;

    size_t distinct_count = 0;
    size_t having_count = 0;
    size_t window_count = 0;
    size_t intersect_count = 0;
    size_t cte_count = 0;
    int ddl_dropped = 0;

    {
        TissDB::Storage::LSMTree db(temp_dir.string());

        run_sql(db, "CREATE TABLE products (name TEXT NOT NULL, category TEXT, price INT)");
        run_sql(db, "INSERT INTO products (_id, name, category, price) VALUES "
                    "('p1', 'Laptop', 'electronics', 1200), "
                    "('p2', 'Mouse', 'electronics', 50), "
                    "('p3', 'Desk', 'furniture', 350), "
                    "('p4', 'Lamp', 'lighting', 45)");

        run_sql(db, "CREATE TABLE featured (category TEXT)");
        run_sql(db, "INSERT INTO featured (_id, category) VALUES ('f1', 'electronics'), ('f2', 'garden')");

        distinct_count = run_sql(db, "SELECT DISTINCT category FROM products ORDER BY category").size();
        having_count = run_sql(db, "SELECT category, SUM(price) AS total FROM products GROUP BY category HAVING SUM(price) > 500").size();
        window_count = run_sql(db, "SELECT name, ROW_NUMBER() OVER (ORDER BY price DESC) AS rn FROM products LIMIT 3").size();
        intersect_count = run_sql(db, "SELECT category FROM products INTERSECT SELECT category FROM featured").size();
        cte_count = run_sql(db, "WITH costly AS (SELECT name, price FROM products WHERE price >= 350) SELECT name FROM costly").size();

        auto drop_res = run_sql(db, "DROP TABLE featured");
        if (!drop_res.empty()) {
            for (const auto& e : drop_res[0].elements) {
                if (e.key == "dropped" && std::holds_alternative<bool>(e.value) && std::get<bool>(e.value)) {
                    ddl_dropped = 1;
                }
            }
        }
        db.shutdown();
    }

    fs::remove_all(temp_dir);

    bool ok = (static_cast<int>(distinct_count) == exp_distinct) &&
              (static_cast<int>(having_count) == exp_having) &&
              (static_cast<int>(window_count) == exp_window) &&
              (static_cast<int>(intersect_count) == exp_intersect) &&
              (cte_count == 2) &&
              (ddl_dropped == 1);

    std::cout << "tissql_distinct_count = " << distinct_count << std::endl;
    std::cout << "tissql_having_count = " << having_count << std::endl;
    std::cout << "tissql_window_count = " << window_count << std::endl;
    std::cout << "tissql_set_intersect_count = " << intersect_count << std::endl;
    std::cout << "tissql_cte_count = " << cte_count << std::endl;
    std::cout << "tissql_ddl_dropped = " << ddl_dropped << std::endl;
    std::cout << "tissql_suite_score = " << (ok ? 100 : 0) << std::endl;
    return ok ? 0 : 1;
}
