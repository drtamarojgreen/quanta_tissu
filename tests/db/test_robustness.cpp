// Tests for crash/restart robustness of the storage engine and for TissQL
// behaviour that used to fail silently:
//  * writes to missing collections must not be logged (they made the next
//    restart fail), and WAL entries that cannot be applied are skipped on replay;
//  * null, date and time values survive a restart, and so do the writes after them;
//  * writes after a damaged WAL entry, and writes from several threads, survive a restart;
//  * deleted collections stay deleted after a restart;
//  * indexes survive a restart and do not keep stale entries;
//  * LIMIT is applied, multiple statements / unknown characters / unterminated
//    strings are rejected, "--" comments and negative numbers are accepted;
//  * ISO 8601 strings compare correctly with timestamp literals, and strings
//    are only numeric when the whole string is a number;
//  * INSERT can set _id, and UPDATE cannot change it.

#include "test_framework.h"
#include "../../tissdb/storage/lsm_tree.h"
#include "../../tissdb/storage/wal.h"
#include "../../tissdb/query/parser.h"
#include "../../tissdb/query/executor.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace robustness_test {

std::string fresh_dir(const std::string& name) {
    std::string dir = "./test_robustness_" + name;
    std::filesystem::remove_all(dir);
    return dir;
}

TissDB::Document make_doc(const std::string& id,
                          std::vector<std::pair<std::string, TissDB::Value>> fields) {
    TissDB::Document doc;
    doc.id = id;
    for (auto& f : fields) {
        TissDB::Element e;
        e.key = f.first;
        e.value = f.second;
        doc.elements.push_back(e);
    }
    return doc;
}

bool has_doc(TissDB::Storage::LSMTree& db, const std::string& coll, const std::string& id) {
    auto doc = db.get(coll, id);
    return doc.has_value() && *doc;
}

std::vector<std::string> sorted(std::vector<std::string> v) {
    std::sort(v.begin(), v.end());
    return v;
}

TissDB::Query::QueryResult run(TissDB::Storage::LSMTree& db, const std::string& query,
                               const std::vector<TissDB::Query::Literal>& params = {}) {
    TissDB::Query::Parser parser;
    TissDB::Query::Executor executor(db);
    return executor.execute(parser.parse(query), params);
}

std::vector<std::string> ids(const TissDB::Query::QueryResult& result) {
    std::vector<std::string> out;
    for (const auto& doc : result) out.push_back(doc.id);
    return sorted(out);
}

std::string parse_error(const std::string& query) {
    try {
        TissDB::Query::Parser parser;
        parser.parse(query);
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

}  // namespace robustness_test

using namespace robustness_test;

// ------------------------------------------------------------------ storage

TEST_CASE(Robustness_WriteToMissingCollectionIsNotLogged) {
    std::string dir = fresh_dir("missing_collection");
    {
        TissDB::Storage::LSMTree db(dir);
        db.create_collection("t", TissDB::Schema{});
        ASSERT_THROW(db.put("missing", "x", make_doc("x", {{"a", 1.0}})), std::runtime_error);
        ASSERT_FALSE(db.del("missing", "x"));
        db.put("t", "a", make_doc("a", {{"v", 1.0}}));
        db.shutdown();
    }
    // Reopening replays the WAL; a logged write to "missing" used to make this throw.
    TissDB::Storage::LSMTree reopened(dir);
    ASSERT_TRUE(has_doc(reopened, "t", "a"));
    reopened.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(Robustness_NullDateAndTimeSurviveRestart) {
    std::string dir = fresh_dir("null_date_time");
    {
        TissDB::Storage::LSMTree db(dir);
        db.create_collection("t", TissDB::Schema{});
        TissDB::Date date; date.year = 2024; date.month = 2; date.day = 29;
        TissDB::Time time; time.hour = 23; time.minute = 58; time.second = 59;
        db.put("t", "a", make_doc("a", {{"none", nullptr}, {"date", date}, {"time", time}, {"v", 1.0}}));
        db.put("t", "b", make_doc("b", {{"v", 2.0}}));  // used to be lost with "a"
        db.shutdown();
    }
    TissDB::Storage::LSMTree reopened(dir);
    ASSERT_TRUE(has_doc(reopened, "t", "a"));
    ASSERT_TRUE(has_doc(reopened, "t", "b"));
    auto doc = *reopened.get("t", "a");
    ASSERT_EQ(4, doc->elements.size());
    ASSERT_TRUE(std::holds_alternative<std::nullptr_t>(doc->elements[0].value));
    ASSERT_EQ(2024, std::get<TissDB::Date>(doc->elements[1].value).year);
    ASSERT_EQ(29, std::get<TissDB::Date>(doc->elements[1].value).day);
    ASSERT_EQ(23, std::get<TissDB::Time>(doc->elements[2].value).hour);
    ASSERT_EQ(59, std::get<TissDB::Time>(doc->elements[2].value).second);
    ASSERT_EQ(1.0, std::get<double>(doc->elements[3].value));
    reopened.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(Robustness_WritesAfterDamagedWalEntrySurviveRestart) {
    // damage 0: the last entry is cut short, as by a crash; 1: one of its bytes is wrong.
    for (int damage = 0; damage < 2; ++damage) {
        std::string dir = fresh_dir("damaged_wal");
        const std::string wal = dir + "/wal.log";
        {
            TissDB::Storage::LSMTree db(dir);
            db.create_collection("t", TissDB::Schema{});
            db.put("t", "a", make_doc("a", {{"v", 1.0}}));
            db.shutdown();
        }
        const auto intact = std::filesystem::file_size(wal);
        {
            TissDB::Storage::LSMTree db(dir);
            db.put("t", "b", make_doc("b", {{"v", 2.0}}));
            db.shutdown();
        }
        if (damage == 0) {
            std::filesystem::resize_file(wal, std::filesystem::file_size(wal) - 5);
        } else {
            std::fstream file(wal, std::ios::in | std::ios::out | std::ios::binary);
            file.seekg(static_cast<std::streamoff>(intact) + 10);
            char byte = static_cast<char>(file.get() ^ 0x55);
            file.seekp(static_cast<std::streamoff>(intact) + 10);
            file.put(byte);
        }
        const auto damaged = std::filesystem::file_size(wal);
        {
            TissDB::Storage::LSMTree db(dir);
            ASSERT_TRUE(has_doc(db, "t", "a"));
            ASSERT_FALSE(has_doc(db, "t", "b"));
            ASSERT_EQ(intact, std::filesystem::file_size(wal));
            ASSERT_EQ(damaged - intact, std::filesystem::file_size(wal + ".unreadable"));  // nothing is thrown away
            db.put("t", "c", make_doc("c", {{"v", 3.0}}));  // used to be lost at the next restart
            db.shutdown();
        }
        TissDB::Storage::LSMTree reopened(dir);
        ASSERT_TRUE(has_doc(reopened, "t", "a"));
        ASSERT_TRUE(has_doc(reopened, "t", "c"));
        reopened.shutdown();
        std::filesystem::remove_all(dir);
    }
}

TEST_CASE(Robustness_WritesFromSeveralThreadsSurviveRestart) {
    std::string dir = fresh_dir("threads");
    const int kThreads = 8, kWrites = 300;
    {
        TissDB::Storage::LSMTree db(dir);
        db.create_collection("t", TissDB::Schema{});
        db.create_index("t", {"v"});
        std::vector<std::thread> threads;
        for (int t = 0; t < kThreads; ++t) {
            threads.emplace_back([&db, t] {
                for (int i = 0; i < kWrites; ++i) {
                    std::string id = std::to_string(t) + "_" + std::to_string(i);
                    db.put("t", id, make_doc(id, {{"v", "value " + id}}));
                    if (i % 50 == 0) db.scan("t");
                }
            });
        }
        for (auto& thread : threads) thread.join();
        ASSERT_EQ(kThreads * kWrites, db.scan("t").size());
        db.shutdown();
    }
    TissDB::Storage::LSMTree reopened(dir);
    ASSERT_EQ(kThreads * kWrites, reopened.scan("t").size());
    ASSERT_EQ(1, reopened.find_by_index("t", "v", "value 7_299").size());
    reopened.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(Robustness_RecoverySkipsEntriesThatCannotBeApplied) {
    std::string dir = fresh_dir("poisoned_wal");
    {
        TissDB::Storage::LSMTree db(dir);
        db.create_collection("t", TissDB::Schema{});
        db.put("t", "a", make_doc("a", {{"v", 1.0}}));
        db.shutdown();
    }
    {
        // A WAL written by an older version: a PUT for a collection that never existed.
        TissDB::Storage::WriteAheadLog wal(dir + "/wal.log");
        TissDB::Storage::LogEntry entry;
        entry.type = TissDB::Storage::LogEntryType::PUT;
        entry.collection_name = "never_created";
        entry.document_id = "ghost";
        entry.doc = make_doc("ghost", {{"v", 2.0}});
        wal.append(entry);
        wal.shutdown();
    }
    TissDB::Storage::LSMTree reopened(dir);
    ASSERT_TRUE(has_doc(reopened, "t", "a"));
    auto names = reopened.list_collections();
    ASSERT_TRUE(std::find(names.begin(), names.end(), "never_created") == names.end());
    reopened.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(Robustness_DeletedCollectionStaysDeletedAfterRestart) {
    std::string dir = fresh_dir("deleted_collection");
    {
        TissDB::Storage::LSMTree db(dir);
        db.create_collection("keep", TissDB::Schema{});
        db.create_collection("gone", TissDB::Schema{});
        db.put("gone", "z", make_doc("z", {{"q", 1.0}}));
        db.delete_collection("gone");
        db.put("keep", "k", make_doc("k", {{"q", 2.0}}));
        db.shutdown();
    }
    TissDB::Storage::LSMTree reopened(dir);
    auto names = reopened.list_collections();
    ASSERT_TRUE(std::find(names.begin(), names.end(), "gone") == names.end());
    ASSERT_TRUE(has_doc(reopened, "keep", "k"));
    ASSERT_FALSE(has_doc(reopened, "gone", "z"));
    reopened.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(Robustness_IndexSurvivesRestartWithoutStaleEntries) {
    std::string dir = fresh_dir("index_restart");
    {
        TissDB::Storage::LSMTree db(dir);
        db.create_collection("t", TissDB::Schema{});
        db.create_index("t", {"status"});
        db.put("t", "a", make_doc("a", {{"status", std::string("active")}}));
        db.put("t", "a", make_doc("a", {{"status", std::string("deprecated")}}));
        db.put("t", "b", make_doc("b", {{"status", std::string("x")}}));
        db.del("t", "b");
        db.shutdown();
    }
    TissDB::Storage::LSMTree reopened(dir);  // used to throw map::at
    ASSERT_TRUE(reopened.has_index("t", {"status"}));
    ASSERT_TRUE(reopened.find_by_index("t", std::vector<std::string>{"status"},
                                       std::vector<std::string>{"active"}).empty());
    ASSERT_TRUE(reopened.find_by_index("t", std::vector<std::string>{"status"},
                                       std::vector<std::string>{"x"}).empty());
    auto deprecated = reopened.find_by_index("t", std::vector<std::string>{"status"},
                                             std::vector<std::string>{"deprecated"});
    ASSERT_EQ(1u, deprecated.size());
    ASSERT_EQ(std::string("a"), deprecated[0]);
    // Writing after the restart used to fail the same way.
    reopened.put("t", "c", make_doc("c", {{"status", std::string("active")}}));
    ASSERT_EQ(1u, reopened.find_by_index("t", std::vector<std::string>{"status"},
                                         std::vector<std::string>{"active"}).size());
    reopened.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(Robustness_UniqueIndexRestartKeepsDocumentsWrittenBeforeIt) {
    std::string dir = fresh_dir("unique_index");
    {
        TissDB::Storage::LSMTree db(dir);
        db.create_collection("t", TissDB::Schema{});
        db.put("t", "a", make_doc("a", {{"k", std::string("same")}}));
        db.put("t", "b", make_doc("b", {{"k", std::string("same")}}));
        db.create_index("t", {"k"}, /*is_unique=*/true);  // duplicates already exist
        // A violation after the index exists is rejected (it is still logged first).
        ASSERT_THROW(db.put("t", "c", make_doc("c", {{"k", std::string("same")}})), std::runtime_error);
        db.shutdown();
    }
    TissDB::Storage::LSMTree reopened(dir);
    ASSERT_TRUE(has_doc(reopened, "t", "a"));
    ASSERT_TRUE(has_doc(reopened, "t", "b"));
    ASSERT_FALSE(has_doc(reopened, "t", "c"));
    // Uniqueness is enforced again once recovery is over.
    ASSERT_THROW(reopened.put("t", "d", make_doc("d", {{"k", std::string("same")}})), std::runtime_error);
    reopened.shutdown();
    std::filesystem::remove_all(dir);
}

// ------------------------------------------------------------------ TissQL

TEST_CASE(Robustness_ParserRejectsTrailingStatementsAndBadInput) {
    ASSERT_EQ(std::string(""), parse_error("SELECT * FROM t;"));
    ASSERT_EQ(std::string(""), parse_error("SELECT * FROM t ;;"));
    std::string multi = parse_error("INSERT INTO t (a) VALUES ('x'); INSERT INTO t (a) VALUES ('y')");
    ASSERT_TRUE(multi.find("one statement per query") != std::string::npos);
    ASSERT_TRUE(parse_error("SELECT * FROM t WHERE a = 'open").find("Unterminated string") != std::string::npos);
    std::string dq = parse_error("SELECT * FROM t WHERE a = \"x\"");
    ASSERT_TRUE(dq.find("Unexpected character '\"'") != std::string::npos);
    ASSERT_TRUE(dq.find("single quotes") != std::string::npos);
    ASSERT_TRUE(parse_error("SELECT * FROM t WHERE a = 1 %").find("Unexpected character '%'") != std::string::npos);
}

TEST_CASE(Robustness_CommentsAndNegativeNumbers) {
    std::string dir = fresh_dir("comments_negative");
    TissDB::Storage::LSMTree db(dir);
    db.create_collection("t", TissDB::Schema{});
    run(db, "-- leading comment\nINSERT INTO t (_id, n, s) VALUES ('a', -2.5, 'has -- inside') -- trailing");
    run(db, "INSERT INTO t (_id, n) VALUES ('b', 3)");
    ASSERT_EQ(std::vector<std::string>{"a"}, ids(run(db, "SELECT * FROM t WHERE n < -1")));
    ASSERT_EQ(std::vector<std::string>({"a", "b"}), ids(run(db, "SELECT * FROM t WHERE n > -10")));
    auto a = db.get("t", "a");
    ASSERT_TRUE(a && *a);
    bool saw_text = false;
    for (const auto& e : (*a)->elements) {
        if (e.key == "s") saw_text = std::get<std::string>(e.value) == "has -- inside";
    }
    ASSERT_TRUE(saw_text);
    db.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(Robustness_LimitAfterOrderBy) {
    std::string dir = fresh_dir("limit");
    TissDB::Storage::LSMTree db(dir);
    db.create_collection("t", TissDB::Schema{});
    for (int i = 1; i <= 5; ++i) {
        db.put("t", "d" + std::to_string(i), make_doc("d" + std::to_string(i), {{"n", double(i)}}));
    }
    auto top = run(db, "SELECT * FROM t ORDER BY n DESC LIMIT 2");
    ASSERT_EQ(2u, top.size());
    ASSERT_EQ(std::string("d5"), top[0].id);
    ASSERT_EQ(std::string("d4"), top[1].id);
    ASSERT_EQ(0u, run(db, "SELECT * FROM t LIMIT 0").size());
    ASSERT_EQ(5u, run(db, "SELECT * FROM t LIMIT 50").size());
    db.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(Robustness_TimestampLiteralComparesWithIsoStrings) {
    std::string dir = fresh_dir("timestamps");
    TissDB::Storage::LSMTree db(dir);
    db.create_collection("t", TissDB::Schema{});
    // Documents written through the JSON API keep ISO 8601 values as strings.
    db.put("t", "a", make_doc("a", {{"at", std::string("2026-12-01T10:00:00Z")}}));
    db.put("t", "b", make_doc("b", {{"at", std::string("2026-12-05T10:00:00Z")}}));
    db.put("t", "c", make_doc("c", {{"at", std::string("2026-12-09T10:00:00Z")}}));
    db.put("t", "x", make_doc("x", {{"at", std::string("not a date")}}));
    ASSERT_EQ(std::vector<std::string>({"b", "c"}),
              ids(run(db, "SELECT * FROM t WHERE at >= '2026-12-04T00:00:00Z'")));
    ASSERT_EQ(std::vector<std::string>{"a"}, ids(run(db, "SELECT * FROM t WHERE at < '2026-12-04T00:00:00Z'")));
    ASSERT_EQ(std::vector<std::string>{"b"}, ids(run(db, "SELECT * FROM t WHERE at = '2026-12-05T10:00:00Z'")));
    // Offsets are honoured: 11:00+01:00 is 10:00Z.
    ASSERT_EQ(std::vector<std::string>{"b"}, ids(run(db, "SELECT * FROM t WHERE at = '2026-12-05T11:00:00+01:00'")));
    db.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(Robustness_StringsAreNumericOnlyWhenWhollyNumeric) {
    std::string dir = fresh_dir("numeric");
    TissDB::Storage::LSMTree db(dir);
    db.create_collection("t", TissDB::Schema{});
    db.put("t", "date", make_doc("date", {{"v", std::string("2026-12-01")}}));
    db.put("t", "num", make_doc("num", {{"v", std::string("2026")}}));
    db.put("t", "mixed", make_doc("mixed", {{"v", std::string("2026abc")}}));
    ASSERT_EQ(std::vector<std::string>{"num"}, ids(run(db, "SELECT * FROM t WHERE v = 2026")));
    db.shutdown();
    std::filesystem::remove_all(dir);
}

TEST_CASE(Robustness_InsertWithIdAndUpdateOfId) {
    std::string dir = fresh_dir("insert_id");
    TissDB::Storage::LSMTree db(dir);
    db.create_collection("t", TissDB::Schema{});
    auto res = run(db, "INSERT INTO t (_id, name) VALUES ('rule-1', 'first')");
    ASSERT_EQ(1u, res.size());
    auto doc = db.get("t", "rule-1");
    ASSERT_TRUE(doc && *doc);
    for (const auto& e : (*doc)->elements) ASSERT_TRUE(e.key != "_id");  // not stored as a field
    ASSERT_THROW(run(db, "INSERT INTO t (_id, name) VALUES ('rule-1', 'again')"), std::runtime_error);
    ASSERT_THROW(run(db, "UPDATE t SET _id = 'other' WHERE name = 'first'"), std::runtime_error);
    ASSERT_EQ(std::vector<std::string>{"rule-1"}, ids(run(db, "SELECT * FROM t WHERE _id = 'rule-1'")));
    run(db, "INSERT INTO t (_id, name) VALUES (?, ?)", {std::string("rule-2"), std::string("param")});
    ASSERT_TRUE(has_doc(db, "t", "rule-2"));
    db.shutdown();
    std::filesystem::remove_all(dir);
}
