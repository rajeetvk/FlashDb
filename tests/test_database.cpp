#include "test_framework.h"
#include "database.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace std;

static string tempAof(const string& name)
{
    string path = (filesystem::temp_directory_path() / ("flashdb_test_" + name + ".aof")).string();
    remove(path.c_str());
    return path;
}

TEST(db_set_get_overwrite)
{
    Database db("", 0);
    string v;
    CHECK(!db.get("missing", v));
    db.set("name", "FlashDb");
    CHECK(db.get("name", v));
    CHECK_EQ(v, string("FlashDb"));
    db.set("name", "v2");
    CHECK(db.get("name", v));
    CHECK_EQ(v, string("v2"));
    CHECK_EQ(db.size(), (size_t)1);
}

TEST(db_empty_string_is_a_real_value)
{
    // Old code returned "" for missing keys, so an empty value looked like nil.
    Database db("", 0);
    db.set("k", "");
    string v = "x";
    CHECK(db.get("k", v));
    CHECK_EQ(v, string(""));
}

TEST(db_del_and_exists)
{
    Database db("", 0);
    db.set("a", "1");
    CHECK(db.exists("a"));
    CHECK(db.del("a"));
    CHECK(!db.del("a"));
    CHECK(!db.exists("a"));
    CHECK_EQ(db.size(), (size_t)0);
}

TEST(db_no_key_limit_by_default)
{
    // The old build was hardcoded to 4 keys.
    Database db("", 0);
    for (int i = 0; i < 200000; i++) db.set("key:" + to_string(i), to_string(i));
    CHECK_EQ(db.size(), (size_t)200000);
    string v;
    CHECK(db.get("key:0", v));
    CHECK_EQ(v, string("0"));
    CHECK_EQ(db.evictions(), 0ULL);
}

TEST(db_lru_evicts_least_recently_used)
{
    Database db("", 3);
    db.set("a", "1");
    db.set("b", "2");
    db.set("c", "3");
    string v;
    CHECK(db.get("a", v));   // a is now the most recently used
    db.set("d", "4");        // evicts b, the least recently used
    CHECK(!db.exists("b"));
    CHECK(db.exists("a"));
    CHECK(db.exists("c"));
    CHECK(db.exists("d"));
    CHECK_EQ(db.size(), (size_t)3);
    CHECK_EQ(db.evictions(), 1ULL);
}

TEST(db_lru_overwrite_refreshes_recency)
{
    Database db("", 2);
    db.set("a", "1");
    db.set("b", "2");
    db.set("a", "1b");  // touch a
    db.set("c", "3");   // evicts b
    CHECK(db.exists("a"));
    CHECK(!db.exists("b"));
}

TEST(db_ttl_lazy_expiration)
{
    Database db("", 0);
    db.set("temp", "x");
    CHECK_EQ(db.ttl("temp"), -1LL);
    CHECK_EQ(db.ttl("nope"), -2LL);
    CHECK(db.pexpire("temp", 50));
    long long left = db.pttl("temp");
    CHECK(left > 0 && left <= 50);
    this_thread::sleep_for(chrono::milliseconds(80));
    string v;
    CHECK(!db.get("temp", v));
    CHECK_EQ(db.ttl("temp"), -2LL);
    CHECK(!db.expire("temp", 10)); // can't expire a missing key
}

TEST(db_set_clears_ttl_and_persist)
{
    Database db("", 0);
    db.set("k", "1");
    db.expire("k", 100);
    CHECK_EQ(db.ttl("k"), 100LL);
    db.set("k", "2");
    CHECK_EQ(db.ttl("k"), -1LL);
    db.expire("k", 100);
    CHECK(db.persist("k"));
    CHECK_EQ(db.ttl("k"), -1LL);
    CHECK(!db.persist("k"));
}

TEST(db_negative_ttl_deletes)
{
    Database db("", 0);
    db.set("k", "1");
    CHECK(db.expire("k", -1));
    CHECK(!db.exists("k"));
}

TEST(db_aof_replay_restores_state)
{
    string path = tempAof("replay");
    {
        Database db(path, 0);
        db.set("name", "Flash Db with spaces");
        db.set("multi", "line1\r\nline2");
        db.set("gone", "x");
        db.del("gone");
        db.set("ttl", "y");
        db.expire("ttl", 1000);
        db.set("short", "z");
        db.pexpire("short", 30);
    }
    this_thread::sleep_for(chrono::milliseconds(60));
    {
        Database db(path, 0);
        string v;
        CHECK(db.get("name", v));
        CHECK_EQ(v, string("Flash Db with spaces"));
        CHECK(db.get("multi", v));
        CHECK_EQ(v, string("line1\r\nline2"));
        CHECK(!db.exists("gone"));
        long long t = db.ttl("ttl");
        CHECK(t > 990 && t <= 1000);     // TTL is absolute, not reset on restart
        CHECK(!db.exists("short"));      // expired while the server was down
    }
    remove(path.c_str());
}

TEST(db_aof_flushall_replay)
{
    string path = tempAof("flush");
    {
        Database db(path, 0);
        db.set("a", "1");
        db.flushAll();
        db.set("b", "2");
    }
    Database db(path, 0);
    CHECK(!db.exists("a"));
    CHECK(db.exists("b"));
    remove(path.c_str());
}

TEST(db_aof_truncated_tail_is_ignored)
{
    string path = tempAof("truncated");
    {
        ofstream f(path, ios::binary);
        f << "*3\r\n$3\r\nSET\r\n$1\r\na\r\n$1\r\n1\r\n";
        f << "*3\r\n$3\r\nSET\r\n$1\r\nb\r\n$5\r\n12";  // crash mid-write
    }
    {
        Database db(path, 0);
        CHECK(db.exists("a"));
        CHECK(!db.exists("b"));
        db.set("c", "3");   // must not land after the garbage
    }
    Database db(path, 0);
    CHECK(db.exists("a"));
    CHECK(db.exists("c"));
    remove(path.c_str());
}

TEST(db_aof_reads_legacy_inline_format)
{
    // AOF files written by the original version were "SET key value" lines.
    string path = tempAof("legacy");
    {
        ofstream f(path, ios::binary);
        f << "SET a 1\nSET b 2\nDEL a\n";
    }
    Database db(path, 0);
    CHECK(!db.exists("a"));
    CHECK(db.exists("b"));
    remove(path.c_str());
}

TEST(db_peek_does_not_change_lru_or_stats)
{
    Database db("", 2);
    db.set("a", "1");
    db.set("b", "2");
    string v;
    CHECK(db.peek("a", v));
    CHECK_EQ(v, string("1"));
    CHECK(!db.peek("missing", v));
    CHECK_EQ(db.hits(), 0ull);
    CHECK_EQ(db.misses(), 0ull);
    // "a" is still the LRU key, so it is the one that gets evicted
    db.set("c", "3");
    CHECK(!db.exists("a"));
    CHECK(db.exists("b"));
}

TEST(db_keys_in_lru_order)
{
    Database db("", 0);
    db.set("a", "1");
    db.set("b", "2");
    db.set("c", "3");
    string v;
    db.get("a", v);
    vector<string> expected = {"a", "c", "b"};
    CHECK(db.keys() == expected);
}

TEST(db_keys_skips_expired)
{
    Database db("", 0);
    db.set("live", "1");
    db.set("dead", "2");
    db.pexpire("dead", 20);
    this_thread::sleep_for(chrono::milliseconds(40));
    vector<string> expected = {"live"};
    CHECK(db.keys() == expected);
    CHECK_EQ(db.size(), (size_t)1);
}

TEST(db_hit_miss_counters)
{
    Database db("", 0);
    string v;
    db.set("a", "1");
    db.get("a", v);
    db.get("a", v);
    db.get("nope", v);
    CHECK_EQ(db.hits(), 2ull);
    CHECK_EQ(db.misses(), 1ull);
}
