#include "test_framework.h"
#include "../../tissdb/storage/lsm_tree.h"
#include "../../tissdb/query/parser.h"
#include "../../tissdb/query/executor.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

namespace sql_features_test {

std::string sql_fresh_dir(const std::string& name) {
    std::string dir = "./test_sql_features_" + name;
    std::filesystem::remove_all(dir);
    return dir;
}

TissDB::Query::QueryResult sql_run(TissDB::Storage::LSMTree& db, const std::string& sql,
                                   const std::vector<TissDB::Query::Literal>& params = {}) {
    TissDB::Query::Parser parser;
    TissDB::Query::Executor executor(db);
    return executor.execute(parser.parse(sql), params);
}

const TissDB::Value* sql_get_field(const TissDB::Document& doc, const std::string& key) {
    for (const auto& e : doc.elements) {
        if (e.key == key) return &e.value;
    }
    return nullptr;
}

TissDB::Document sql_make_doc(const std::string& id, std::vector<TissDB::Element> elems) {
    TissDB::Document d;
    d.id = id;
    d.elements = std::move(elems);
    return d;
}

} // namespace sql_features_test

TEST_CASE(SQL_DistinctOffsetFetchAndFromLessSelect) {
    using namespace sql_features_test;
    std::string dir = sql_fresh_dir("distinct_offset");
    TissDB::Storage::LSMTree db(dir);
    db.create_collection("items", TissDB::Schema{});
    db.put("items", "1", sql_make_doc("1", {{"cat", std::string("a")}, {"price", 10.0}}));
    db.put("items", "2", sql_make_doc("2", {{"cat", std::string("b")}, {"price", 20.0}}));
    db.put("items", "3", sql_make_doc("3", {{"cat", std::string("a")}, {"price", 30.0}}));
    db.put("items", "4", sql_make_doc("4", {{"cat", std::string("c")}, {"price", 40.0}}));

    // SELECT DISTINCT
    auto dist = sql_run(db, "SELECT DISTINCT cat FROM items ORDER BY cat ASC");
    ASSERT_EQ(3u, dist.size());
    ASSERT_EQ(std::string("a"), std::get<std::string>(*sql_get_field(dist[0], "cat")));
    ASSERT_EQ(std::string("b"), std::get<std::string>(*sql_get_field(dist[1], "cat")));
    ASSERT_EQ(std::string("c"), std::get<std::string>(*sql_get_field(dist[2], "cat")));

    // LIMIT + OFFSET
    auto page = sql_run(db, "SELECT price FROM items ORDER BY price ASC LIMIT 2 OFFSET 1");
    ASSERT_EQ(2u, page.size());
    ASSERT_EQ(20.0, std::get<double>(*sql_get_field(page[0], "price")));
    ASSERT_EQ(30.0, std::get<double>(*sql_get_field(page[1], "price")));

    // OFFSET ... FETCH FIRST N ROWS ONLY
    auto fetched = sql_run(db, "SELECT price FROM items ORDER BY price DESC OFFSET 1 ROWS FETCH FIRST 2 ROWS ONLY");
    ASSERT_EQ(2u, fetched.size());
    ASSERT_EQ(30.0, std::get<double>(*sql_get_field(fetched[0], "price")));
    ASSERT_EQ(20.0, std::get<double>(*sql_get_field(fetched[1], "price")));

    // FROM-less SELECT with expression & alias
    auto calc = sql_run(db, "SELECT 2 + 3 * 4 AS result, 'hi' || '!' AS greeting");
    ASSERT_EQ(1u, calc.size());
    ASSERT_EQ(14.0, std::get<double>(*sql_get_field(calc[0], "result")));
    ASSERT_EQ(std::string("hi!"), std::get<std::string>(*sql_get_field(calc[0], "greeting")));

    db.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(SQL_PredicatesNullInNotIlikeCaseCastAndComments) {
    using namespace sql_features_test;
    std::string dir = sql_fresh_dir("predicates");
    TissDB::Storage::LSMTree db(dir);
    db.create_collection("users", TissDB::Schema{});
    db.put("users", "u1", sql_make_doc("u1", {{"name", std::string("Alice")}, {"role", std::string("admin")}, {"score", 95.0}, {"active", true}}));
    db.put("users", "u2", sql_make_doc("u2", {{"name", std::string("bob")}, {"role", std::string("user")}, {"score", 60.0}, {"active", false}}));
    db.put("users", "u3", sql_make_doc("u3", {{"name", std::string("Charlie")}, {"role", std::nullptr_t{}}, {"score", 80.0}, {"active", true}}));

    // IS NULL / IS NOT NULL
    auto nulls = sql_run(db, "/* block comment */ SELECT name FROM users WHERE role IS NULL");
    ASSERT_EQ(1u, nulls.size());
    ASSERT_EQ(std::string("Charlie"), std::get<std::string>(*sql_get_field(nulls[0], "name")));

    auto not_nulls = sql_run(db, "SELECT name FROM users WHERE role IS NOT NULL ORDER BY name");
    ASSERT_EQ(2u, not_nulls.size());

    // IN / NOT IN / <>
    auto in_res = sql_run(db, "SELECT name FROM users WHERE role IN ('admin', 'user') AND name <> 'bob'");
    ASSERT_EQ(1u, in_res.size());
    ASSERT_EQ(std::string("Alice"), std::get<std::string>(*sql_get_field(in_res[0], "name")));

    auto not_in = sql_run(db, "SELECT name FROM users WHERE score NOT IN (60, 80)");
    ASSERT_EQ(1u, not_in.size());
    ASSERT_EQ(std::string("Alice"), std::get<std::string>(*sql_get_field(not_in[0], "name")));

    // Unary NOT & ILIKE & NOT LIKE
    auto inactive = sql_run(db, "SELECT name FROM users WHERE NOT active");
    ASSERT_EQ(1u, inactive.size());
    ASSERT_EQ(std::string("bob"), std::get<std::string>(*sql_get_field(inactive[0], "name")));

    auto ilike = sql_run(db, "SELECT name FROM users WHERE name ILIKE 'BOB'");
    ASSERT_EQ(1u, ilike.size());
    ASSERT_EQ(std::string("bob"), std::get<std::string>(*sql_get_field(ilike[0], "name")));

    auto not_like = sql_run(db, "SELECT name FROM users WHERE name NOT LIKE '%e%'");
    ASSERT_EQ(1u, not_like.size());
    ASSERT_EQ(std::string("bob"), std::get<std::string>(*sql_get_field(not_like[0], "name")));

    // Operator precedence: AND binds tighter than OR
    auto prec = sql_run(db, "SELECT name FROM users WHERE name = 'Alice' OR name = 'bob' AND score > 90");
    ASSERT_EQ(1u, prec.size());
    ASSERT_EQ(std::string("Alice"), std::get<std::string>(*sql_get_field(prec[0], "name")));

    // CASE WHEN & CAST
    auto cases = sql_run(db, "SELECT name, CASE WHEN score >= 90 THEN 'A' WHEN score >= 75 THEN 'B' ELSE 'C' END AS grade, CAST(score AS TEXT) AS score_str FROM users ORDER BY score DESC");
    ASSERT_EQ(3u, cases.size());
    ASSERT_EQ(std::string("A"), std::get<std::string>(*sql_get_field(cases[0], "grade")));
    ASSERT_EQ(std::string("B"), std::get<std::string>(*sql_get_field(cases[1], "grade")));
    ASSERT_EQ(std::string("C"), std::get<std::string>(*sql_get_field(cases[2], "grade")));
    ASSERT_EQ(std::string("95"), std::get<std::string>(*sql_get_field(cases[0], "score_str")));

    db.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(SQL_SubqueriesCTEsAndSetOperations) {
    using namespace sql_features_test;
    std::string dir = sql_fresh_dir("subqueries_cte_set");
    TissDB::Storage::LSMTree db(dir);
    db.create_collection("depts", TissDB::Schema{});
    db.put("depts", "d1", sql_make_doc("d1", {{"dept_id", 1.0}, {"dept_name", std::string("Eng")}}));
    db.put("depts", "d2", sql_make_doc("d2", {{"dept_id", 2.0}, {"dept_name", std::string("Sales")}}));
    db.put("depts", "d3", sql_make_doc("d3", {{"dept_id", 3.0}, {"dept_name", std::string("HR")}}));

    db.create_collection("emps", TissDB::Schema{});
    db.put("emps", "e1", sql_make_doc("e1", {{"name", std::string("Alice")}, {"dept_id", 1.0}, {"salary", 120.0}}));
    db.put("emps", "e2", sql_make_doc("e2", {{"name", std::string("Bob")}, {"dept_id", 1.0}, {"salary", 100.0}}));
    db.put("emps", "e3", sql_make_doc("e3", {{"name", std::string("Cara")}, {"dept_id", 2.0}, {"salary", 90.0}}));

    // Scalar subquery in WHERE
    auto above_avg = sql_run(db, "SELECT name FROM emps WHERE salary > (SELECT AVG(salary) FROM emps)");
    ASSERT_EQ(1u, above_avg.size());
    ASSERT_EQ(std::string("Alice"), std::get<std::string>(*sql_get_field(above_avg[0], "name")));

    // IN (SELECT ...)
    auto in_sub = sql_run(db, "SELECT dept_name FROM depts WHERE dept_id IN (SELECT dept_id FROM emps) ORDER BY dept_name");
    ASSERT_EQ(2u, in_sub.size());
    ASSERT_EQ(std::string("Eng"), std::get<std::string>(*sql_get_field(in_sub[0], "dept_name")));
    ASSERT_EQ(std::string("Sales"), std::get<std::string>(*sql_get_field(in_sub[1], "dept_name")));

    // Correlated EXISTS / NOT EXISTS
    auto no_emps = sql_run(db, "SELECT dept_name FROM depts WHERE NOT EXISTS (SELECT 1 FROM emps WHERE emps.dept_id = depts.dept_id)");
    ASSERT_EQ(1u, no_emps.size());
    ASSERT_EQ(std::string("HR"), std::get<std::string>(*sql_get_field(no_emps[0], "dept_name")));

    // Derived table in FROM
    auto derived = sql_run(db, "SELECT name FROM (SELECT name, salary FROM emps WHERE salary >= 100) AS high_earners ORDER BY name");
    ASSERT_EQ(2u, derived.size());
    ASSERT_EQ(std::string("Alice"), std::get<std::string>(*sql_get_field(derived[0], "name")));
    ASSERT_EQ(std::string("Bob"), std::get<std::string>(*sql_get_field(derived[1], "name")));

    // CTE (WITH ... AS (...))
    auto cte = sql_run(db, "WITH eng AS (SELECT name, salary FROM emps WHERE dept_id = 1) SELECT name, salary FROM eng WHERE salary > 110");
    ASSERT_EQ(1u, cte.size());
    ASSERT_EQ(std::string("Alice"), std::get<std::string>(*sql_get_field(cte[0], "name")));

    // INTERSECT & EXCEPT
    auto inter = sql_run(db, "SELECT dept_id FROM depts INTERSECT SELECT dept_id FROM emps ORDER BY dept_id");
    ASSERT_EQ(2u, inter.size());
    ASSERT_EQ(1.0, std::get<double>(*sql_get_field(inter[0], "dept_id")));
    ASSERT_EQ(2.0, std::get<double>(*sql_get_field(inter[1], "dept_id")));

    auto exc = sql_run(db, "SELECT dept_id FROM depts EXCEPT SELECT dept_id FROM emps");
    ASSERT_EQ(1u, exc.size());
    ASSERT_EQ(3.0, std::get<double>(*sql_get_field(exc[0], "dept_id")));

    db.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(SQL_JoinsHavingAggregatesAndWindowFunctions) {
    using namespace sql_features_test;
    std::string dir = sql_fresh_dir("joins_agg_win");
    TissDB::Storage::LSMTree db(dir);
    db.create_collection("a", TissDB::Schema{});
    db.put("a", "1", sql_make_doc("1", {{"k", 1.0}, {"val_a", std::string("A1")}}));
    db.put("a", "2", sql_make_doc("2", {{"k", 2.0}, {"val_a", std::string("A2")}}));

    db.create_collection("b", TissDB::Schema{});
    db.put("b", "1", sql_make_doc("1", {{"k", 1.0}, {"m", 10.0}}));

    db.create_collection("c", TissDB::Schema{});
    db.put("c", "1", sql_make_doc("1", {{"m", 10.0}, {"val_c", std::string("C10")}}));

    // Chained 3-table JOIN
    auto multi = sql_run(db, "SELECT a.val_a, c.val_c FROM a INNER JOIN b ON a.k = b.k INNER JOIN c ON b.m = c.m");
    ASSERT_EQ(1u, multi.size());
    ASSERT_EQ(std::string("A1"), std::get<std::string>(*sql_get_field(multi[0], "a.val_a")));
    ASSERT_EQ(std::string("C10"), std::get<std::string>(*sql_get_field(multi[0], "c.val_c")));

    // LEFT OUTER JOIN + USING
    auto outer = sql_run(db, "SELECT a.val_a, b.m FROM a LEFT OUTER JOIN b USING (k) ORDER BY a.val_a");
    ASSERT_EQ(2u, outer.size());

    // NATURAL JOIN
    auto nat = sql_run(db, "SELECT a.val_a, b.m FROM a NATURAL JOIN b");
    ASSERT_EQ(1u, nat.size());

    // GROUP BY + HAVING + COUNT(DISTINCT) + STRING_AGG + ORDER BY aggregate
    db.create_collection("sales", TissDB::Schema{});
    db.put("sales", "s1", sql_make_doc("s1", {{"region", std::string("East")}, {"rep", std::string("Ann")}, {"amount", 100.0}}));
    db.put("sales", "s2", sql_make_doc("s2", {{"region", std::string("East")}, {"rep", std::string("Ann")}, {"amount", 200.0}}));
    db.put("sales", "s3", sql_make_doc("s3", {{"region", std::string("East")}, {"rep", std::string("Ben")}, {"amount", 300.0}}));
    db.put("sales", "s4", sql_make_doc("s4", {{"region", std::string("West")}, {"rep", std::string("Cam")}, {"amount", 50.0}}));

    auto grp = sql_run(db, "SELECT region, COUNT(DISTINCT rep) AS reps, SUM(amount) AS total, STRING_AGG(DISTINCT rep, ',') AS names FROM sales GROUP BY region HAVING SUM(amount) > 100 ORDER BY total DESC");
    ASSERT_EQ(1u, grp.size());
    ASSERT_EQ(std::string("East"), std::get<std::string>(*sql_get_field(grp[0], "region")));
    ASSERT_EQ(2.0, std::get<double>(*sql_get_field(grp[0], "reps")));
    ASSERT_EQ(600.0, std::get<double>(*sql_get_field(grp[0], "total")));

    // Window functions: ROW_NUMBER, SUM OVER, LAG
    auto win = sql_run(db, "SELECT rep, amount, ROW_NUMBER() OVER (PARTITION BY region ORDER BY amount DESC) AS rn, SUM(amount) OVER (PARTITION BY region ORDER BY amount ASC) AS running_sum, LAG(amount, 1, 0) OVER (PARTITION BY region ORDER BY amount ASC) AS prev_amt FROM sales WHERE region = 'East' ORDER BY amount ASC");
    ASSERT_EQ(3u, win.size());
    ASSERT_EQ(100.0, std::get<double>(*sql_get_field(win[0], "running_sum")));
    ASSERT_EQ(300.0, std::get<double>(*sql_get_field(win[1], "running_sum")));
    ASSERT_EQ(600.0, std::get<double>(*sql_get_field(win[2], "running_sum")));
    ASSERT_EQ(0.0, std::get<double>(*sql_get_field(win[0], "prev_amt")));
    ASSERT_EQ(100.0, std::get<double>(*sql_get_field(win[1], "prev_amt")));
    ASSERT_EQ(3.0, std::get<double>(*sql_get_field(win[0], "rn")));

    db.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(SQL_ScalarFunctions) {
    using namespace sql_features_test;
    std::string dir = sql_fresh_dir("scalar_funcs");
    TissDB::Storage::LSMTree db(dir);

    auto res = sql_run(db, "SELECT UPPER('abc') AS u, LOWER('XYZ') AS l, LENGTH('hello') AS len, SUBSTRING('abcdef', 2, 3) AS sub, TRIM('  hi  ') AS tr, REPLACE('a-b-c', '-', '_') AS rep, LEFT('hello', 2) AS lf, RIGHT('hello', 2) AS rt, COALESCE(NULL, NULL, 'ok') AS co, NULLIF(5, 5) AS ni, ABS(-7) AS ab, ROUND(3.14159, 2) AS rd, CEIL(2.1) AS ce, FLOOR(2.9) AS fl, MOD(10, 3) AS md, POWER(2, 5) AS pw, SQRT(16) AS sq, GREATEST(3, 9, 5) AS gr, LEAST(3, 9, 5) AS le");
    ASSERT_EQ(1u, res.size());
    const auto& r = res[0];
    ASSERT_EQ(std::string("ABC"), std::get<std::string>(*sql_get_field(r, "u")));
    ASSERT_EQ(std::string("xyz"), std::get<std::string>(*sql_get_field(r, "l")));
    ASSERT_EQ(5.0, std::get<double>(*sql_get_field(r, "len")));
    ASSERT_EQ(std::string("bcd"), std::get<std::string>(*sql_get_field(r, "sub")));
    ASSERT_EQ(std::string("hi"), std::get<std::string>(*sql_get_field(r, "tr")));
    ASSERT_EQ(std::string("a_b_c"), std::get<std::string>(*sql_get_field(r, "rep")));
    ASSERT_EQ(std::string("he"), std::get<std::string>(*sql_get_field(r, "lf")));
    ASSERT_EQ(std::string("lo"), std::get<std::string>(*sql_get_field(r, "rt")));
    ASSERT_EQ(std::string("ok"), std::get<std::string>(*sql_get_field(r, "co")));
    ASSERT_TRUE(std::holds_alternative<std::nullptr_t>(*sql_get_field(r, "ni")));
    ASSERT_EQ(7.0, std::get<double>(*sql_get_field(r, "ab")));
    ASSERT_TRUE(std::abs(3.14 - std::get<double>(*sql_get_field(r, "rd"))) < 1e-9);
    ASSERT_EQ(3.0, std::get<double>(*sql_get_field(r, "ce")));
    ASSERT_EQ(2.0, std::get<double>(*sql_get_field(r, "fl")));
    ASSERT_EQ(1.0, std::get<double>(*sql_get_field(r, "md")));
    ASSERT_EQ(32.0, std::get<double>(*sql_get_field(r, "pw")));
    ASSERT_EQ(4.0, std::get<double>(*sql_get_field(r, "sq")));
    ASSERT_EQ(9.0, std::get<double>(*sql_get_field(r, "gr")));
    ASSERT_EQ(3.0, std::get<double>(*sql_get_field(r, "le")));

    db.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(SQL_DDLUtilityTCLAndDMLUpgrades) {
    using namespace sql_features_test;
    std::string dir = sql_fresh_dir("ddl_dml_tcl");
    TissDB::Storage::LSMTree db(dir);

    // CREATE TABLE + IF NOT EXISTS
    auto ct = sql_run(db, "CREATE TABLE widgets (name VARCHAR(64) NOT NULL, qty INT, sku TEXT UNIQUE)");
    ASSERT_TRUE(std::get<bool>(*sql_get_field(ct[0], "created")));
    auto ct2 = sql_run(db, "CREATE TABLE IF NOT EXISTS widgets (name TEXT)");
    ASSERT_FALSE(std::get<bool>(*sql_get_field(ct2[0], "created")));

    // SHOW TABLES
    auto tables = sql_run(db, "SHOW TABLES");
    ASSERT_EQ(1u, tables.size());
    ASSERT_EQ(std::string("widgets"), std::get<std::string>(*sql_get_field(tables[0], "table_name")));

    // Multi-row INSERT + RETURNING
    auto ins = sql_run(db, "INSERT INTO widgets (_id, name, qty, sku) VALUES ('w1', 'Bolt', 10, 'B1'), ('w2', 'Nut', 25, 'N1') RETURNING _id, name, qty");
    ASSERT_EQ(2u, ins.size());
    ASSERT_EQ(std::string("Bolt"), std::get<std::string>(*sql_get_field(ins[0], "name")));
    ASSERT_EQ(std::string("Nut"), std::get<std::string>(*sql_get_field(ins[1], "name")));

    // ON CONFLICT DO NOTHING & DO UPDATE
    sql_run(db, "INSERT INTO widgets (_id, name, qty, sku) VALUES ('w1', 'Ignored', 99, 'B1') ON CONFLICT (_id) DO NOTHING");
    auto check_w1 = sql_run(db, "SELECT qty FROM widgets WHERE _id = 'w1'");
    ASSERT_EQ(10.0, std::get<double>(*sql_get_field(check_w1[0], "qty")));

    sql_run(db, "INSERT INTO widgets (_id, name, qty, sku) VALUES ('w1', 'Bolt', 50, 'B1') ON CONFLICT (_id) DO UPDATE SET qty = qty + 5");
    auto check_w1_up = sql_run(db, "SELECT qty FROM widgets WHERE _id = 'w1'");
    ASSERT_EQ(15.0, std::get<double>(*sql_get_field(check_w1_up[0], "qty")));

    // CREATE INDEX + EXPLAIN
    sql_run(db, "CREATE INDEX idx_name ON widgets (name)");
    auto plan = sql_run(db, "EXPLAIN SELECT * FROM widgets WHERE name = 'Bolt'");
    ASSERT_EQ(std::string("INDEX LOOKUP"), std::get<std::string>(*sql_get_field(plan[0], "access")));

    // DESCRIBE
    auto desc = sql_run(db, "DESCRIBE widgets");
    ASSERT_TRUE(desc.size() >= 3u);

    // ALTER TABLE ADD / RENAME / DROP COLUMN
    sql_run(db, "ALTER TABLE widgets ADD COLUMN tag TEXT DEFAULT 'std'");
    auto after_add = sql_run(db, "SELECT tag FROM widgets WHERE _id = 'w1'");
    ASSERT_EQ(std::string("std"), std::get<std::string>(*sql_get_field(after_add[0], "tag")));

    sql_run(db, "ALTER TABLE widgets RENAME COLUMN tag TO label");
    auto after_ren = sql_run(db, "SELECT label FROM widgets WHERE _id = 'w1'");
    ASSERT_EQ(std::string("std"), std::get<std::string>(*sql_get_field(after_ren[0], "label")));

    sql_run(db, "ALTER TABLE widgets DROP COLUMN label");
    auto after_drop = sql_run(db, "SELECT label FROM widgets WHERE _id = 'w1'");
    ASSERT_TRUE(sql_get_field(after_drop[0], "label") == nullptr);

    // INSERT INTO ... SELECT ...
    sql_run(db, "CREATE TABLE widgets_archive (name TEXT, qty INT)");
    sql_run(db, "INSERT INTO widgets_archive (name, qty) SELECT name, qty FROM widgets");
    auto arch = sql_run(db, "SELECT COUNT(*) FROM widgets_archive");
    ASSERT_EQ(2.0, std::get<double>(*sql_get_field(arch[0], "COUNT(*)")));

    // UPDATE with ORDER BY, LIMIT, RETURNING, and Date literal
    auto upd = sql_run(db, "UPDATE widgets SET qty = 100, updated_on = DATE '2026-12-12' ORDER BY qty ASC LIMIT 1 RETURNING name, qty, updated_on");
    ASSERT_EQ(1u, upd.size());
    ASSERT_EQ(100.0, std::get<double>(*sql_get_field(upd[0], "qty")));
    ASSERT_TRUE(std::holds_alternative<TissDB::Date>(*sql_get_field(upd[0], "updated_on")));

    // DELETE with ORDER BY, LIMIT, RETURNING
    auto del = sql_run(db, "DELETE FROM widgets ORDER BY qty DESC LIMIT 1 RETURNING name");
    ASSERT_EQ(1u, del.size());

    // TRUNCATE TABLE
    sql_run(db, "TRUNCATE TABLE widgets");
    auto after_trunc = sql_run(db, "SELECT COUNT(*) FROM widgets");
    ASSERT_EQ(0.0, std::get<double>(*sql_get_field(after_trunc[0], "COUNT(*)")));

    // Transaction SQL statements
    auto beg = sql_run(db, "BEGIN TRANSACTION");
    double tid = std::get<double>(*sql_get_field(beg[0], "transaction_id"));
    auto com = sql_run(db, "COMMIT " + std::to_string(static_cast<long long>(tid)));
    ASSERT_TRUE(std::get<bool>(*sql_get_field(com[0], "success")));

    // DROP TABLE + IF EXISTS
    auto dr = sql_run(db, "DROP TABLE widgets");
    ASSERT_TRUE(std::get<bool>(*sql_get_field(dr[0], "dropped")));
    auto dr2 = sql_run(db, "DROP TABLE IF EXISTS widgets");
    ASSERT_FALSE(std::get<bool>(*sql_get_field(dr2[0], "dropped")));

    db.shutdown();
    std::filesystem::remove_all(dir);
}
