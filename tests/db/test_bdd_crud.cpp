// BDD-style CRUD scenario against a running TissDB server over HTTP.
//
// Built and run by `make -C tissdb test-http`, which starts a throwaway server.
// To run against another server, set TISSDB_TEST_PORT (default 9876, the
// TissDB default port).

#include "test_framework.h"
#include "http_client.h"
#include <cstdlib>
#include <string>

namespace bdd_crud {

int test_port() {
    const char* env = std::getenv("TISSDB_TEST_PORT");
    return env && *env ? std::atoi(env) : 9876;
}

TissDB::Test::HttpClient make_client() {
    TissDB::Test::HttpClient client("127.0.0.1", test_port());
    client.set_header("Authorization", "Bearer static_test_token");
    return client;
}

}  // namespace bdd_crud

TEST_CASE(TissDB_CRUD_BDD_Scenario) {
    TissDB::Test::HttpClient client = bdd_crud::make_client();
    const std::string db = "/bdd_crud_db";
    const std::string collection = db + "/test_collection";
    const std::string document_path = collection + "/doc1";

    // Given: a database and an empty collection
    client.del(db);  // ignore the result: it may not exist yet
    ASSERT_EQ(201, client.put(db, "").status_code);
    ASSERT_EQ(201, client.put(collection, "").status_code);

    // When: I create a document
    TissDB::Test::HttpResponse put_response = client.put(document_path, "{\"name\": \"Alice\", \"age\": 30}");
    ASSERT_EQ(200, put_response.status_code);

    // Then: the document should be retrievable
    TissDB::Test::HttpResponse get_response = client.get(document_path);
    ASSERT_EQ(200, get_response.status_code);
    ASSERT_TRUE(get_response.body.find("\"name\":\"Alice\"") != std::string::npos);
    ASSERT_TRUE(get_response.body.find("\"age\":30") != std::string::npos);

    // When: I replace the document
    TissDB::Test::HttpResponse replace_response = client.put(document_path, "{\"name\": \"Alicia\", \"city\": \"New York\"}");
    ASSERT_EQ(200, replace_response.status_code);

    // Then: the document should reflect the replacement
    TissDB::Test::HttpResponse get_updated_response = client.get(document_path);
    ASSERT_EQ(200, get_updated_response.status_code);
    ASSERT_TRUE(get_updated_response.body.find("\"name\":\"Alicia\"") != std::string::npos);
    ASSERT_TRUE(get_updated_response.body.find("\"city\":\"New York\"") != std::string::npos);
    ASSERT_TRUE(get_updated_response.body.find("\"age\":30") == std::string::npos);  // PUT replaces

    // When: I query it with a parameter
    TissDB::Test::HttpResponse query_response = client.post(
        db + "/_query", "{\"query\": \"SELECT * FROM test_collection WHERE name = ?\", \"params\": [\"Alicia\"]}");
    ASSERT_EQ(200, query_response.status_code);
    ASSERT_TRUE(query_response.body.find("\"_id\":\"doc1\"") != std::string::npos);

    // When: I delete the document
    ASSERT_EQ(204, client.del(document_path).status_code);

    // Then: the document should no longer be retrievable
    ASSERT_EQ(404, client.get(document_path).status_code);

    // And: requests for a missing collection or database are 404, not 500
    ASSERT_EQ(404, client.put(db + "/missing_collection/x", "{\"a\": 1}").status_code);
    ASSERT_EQ(404, client.get("/missing_database/c/x").status_code);
    // And: a malformed query is a client error
    ASSERT_EQ(400, client.post(db + "/_query", "{\"query\": \"SELECT * FROM t; DELETE FROM t\"}").status_code);

    client.del(db);
}
