#include "test_framework.h"
#include "commands.h"
#include <thread>

using namespace std;

static string run(CommandHandler& h, vector<string> args)
{
    return h.execute(args);
}

TEST(cmd_ping_echo)
{
    Database db("", 0);
    CommandHandler h(db);
    CHECK_EQ(run(h, {"PING"}), string("+PONG\r\n"));
    CHECK_EQ(run(h, {"ping", "hi"}), string("$2\r\nhi\r\n"));
    CHECK_EQ(run(h, {"ECHO", "hello world"}), string("$11\r\nhello world\r\n"));
}

TEST(cmd_set_get_resp_types)
{
    Database db("", 0);
    CommandHandler h(db);
    CHECK_EQ(run(h, {"SET", "name", "FlashDb"}), string("+OK\r\n"));
    CHECK_EQ(run(h, {"GET", "name"}), string("$7\r\nFlashDb\r\n"));
    CHECK_EQ(run(h, {"GET", "missing"}), string("$-1\r\n"));       // real RESP nil
    CHECK_EQ(run(h, {"set", "lower", "case"}), string("+OK\r\n")); // case-insensitive
}

TEST(cmd_set_options)
{
    Database db("", 0);
    CommandHandler h(db);
    CHECK_EQ(run(h, {"SET", "k", "1", "NX"}), string("+OK\r\n"));
    CHECK_EQ(run(h, {"SET", "k", "2", "NX"}), string("$-1\r\n"));
    CHECK_EQ(run(h, {"SET", "other", "2", "XX"}), string("$-1\r\n"));
    CHECK_EQ(run(h, {"SET", "k", "3", "EX", "100"}), string("+OK\r\n"));
    CHECK_EQ(run(h, {"TTL", "k"}), string(":100\r\n"));
    CHECK_EQ(run(h, {"SET", "k", "3", "PX", "40"}), string("+OK\r\n"));
    this_thread::sleep_for(chrono::milliseconds(70));
    CHECK_EQ(run(h, {"GET", "k"}), string("$-1\r\n"));
    CHECK_EQ(run(h, {"SET", "k", "1", "EX", "abc"}).substr(0, 4), string("-ERR"));
    CHECK_EQ(run(h, {"SET", "k", "1", "BOGUS"}), string("-ERR syntax error\r\n"));
}

TEST(cmd_del_exists_counts)
{
    Database db("", 0);
    CommandHandler h(db);
    run(h, {"SET", "a", "1"});
    run(h, {"SET", "b", "1"});
    CHECK_EQ(run(h, {"EXISTS", "a", "b", "c"}), string(":2\r\n"));
    CHECK_EQ(run(h, {"DEL", "a", "b", "c"}), string(":2\r\n"));
    CHECK_EQ(run(h, {"DBSIZE"}), string(":0\r\n"));
}

TEST(cmd_expire_ttl_persist)
{
    Database db("", 0);
    CommandHandler h(db);
    CHECK_EQ(run(h, {"EXPIRE", "nope", "10"}), string(":0\r\n"));
    run(h, {"SET", "a", "1"});
    CHECK_EQ(run(h, {"EXPIRE", "a", "10"}), string(":1\r\n"));
    CHECK_EQ(run(h, {"TTL", "a"}), string(":10\r\n"));
    CHECK_EQ(run(h, {"PERSIST", "a"}), string(":1\r\n"));
    CHECK_EQ(run(h, {"TTL", "a"}), string(":-1\r\n"));
    CHECK_EQ(run(h, {"TTL", "nope"}), string(":-2\r\n"));
    CHECK_EQ(run(h, {"EXPIRE", "a", "ten"}), string("-ERR value is not an integer or out of range\r\n"));
}

TEST(cmd_incr_family)
{
    Database db("", 0);
    CommandHandler h(db);
    CHECK_EQ(run(h, {"INCR", "c"}), string(":1\r\n"));
    CHECK_EQ(run(h, {"INCRBY", "c", "10"}), string(":11\r\n"));
    CHECK_EQ(run(h, {"DECR", "c"}), string(":10\r\n"));
    CHECK_EQ(run(h, {"DECRBY", "c", "20"}), string(":-10\r\n"));
    run(h, {"SET", "s", "abc"});
    CHECK_EQ(run(h, {"INCR", "s"}), string("-ERR value is not an integer or out of range\r\n"));
    run(h, {"EXPIRE", "c", "100"});
    run(h, {"INCR", "c"});
    CHECK_EQ(run(h, {"TTL", "c"}), string(":100\r\n")); // INCR keeps the TTL
}

TEST(cmd_errors)
{
    Database db("", 0);
    CommandHandler h(db);
    CHECK_EQ(run(h, {"GET"}), string("-ERR wrong number of arguments for 'get' command\r\n"));
    CHECK_EQ(run(h, {"SET", "k"}), string("-ERR wrong number of arguments for 'set' command\r\n"));
    CHECK_EQ(run(h, {"NOPE"}), string("-ERR unknown command 'NOPE'\r\n"));
    CHECK_EQ(run(h, {}), string(""));
}

TEST(cmd_client_handshake_commands)
{
    // redis-cli / redis-benchmark send these when they connect.
    Database db("", 0);
    CommandHandler h(db);
    CHECK_EQ(run(h, {"COMMAND", "DOCS"}), string("*0\r\n"));
    CHECK_EQ(run(h, {"CONFIG", "GET", "save"}), string("*2\r\n$4\r\nsave\r\n$0\r\n\r\n"));
    CHECK_EQ(run(h, {"CONFIG", "GET", "nothing"}), string("*0\r\n"));
    CHECK_EQ(run(h, {"SELECT", "0"}), string("+OK\r\n"));
    CHECK(run(h, {"INFO"}).find("db0:keys=0") != string::npos);
}

TEST(cmd_flushall)
{
    Database db("", 0);
    CommandHandler h(db);
    run(h, {"SET", "a", "1"});
    CHECK_EQ(run(h, {"FLUSHALL"}), string("+OK\r\n"));
    CHECK_EQ(run(h, {"DBSIZE"}), string(":0\r\n"));
}

TEST(cmd_peek_keys_stats)
{
    Database db("", 4);
    CommandHandler h(db);
    run(h, {"SET", "a", "1"});
    run(h, {"SET", "b", "2"});
    CHECK_EQ(run(h, {"PEEK", "a"}), string("$1\r\n1\r\n"));
    CHECK_EQ(run(h, {"PEEK", "zzz"}), string("$-1\r\n"));
    CHECK_EQ(run(h, {"KEYS"}), string("*2\r\n$1\r\nb\r\n$1\r\na\r\n"));
    run(h, {"GET", "a"});
    CHECK_EQ(run(h, {"KEYS", "*"}), string("*2\r\n$1\r\na\r\n$1\r\nb\r\n"));
    CHECK(run(h, {"KEYS", "user:*"})[0] == '-');
    run(h, {"GET", "missing"});
    CHECK_EQ(run(h, {"STATS"}), string("+keys:2,capacity:4,hits:1,misses:1,evictions:0\r\n"));
}

TEST(cmd_expireat)
{
    Database db("", 0);
    CommandHandler h(db);
    run(h, {"SET", "k", "v"});
    long long in_100s = Database::nowMs() / 1000 + 100;
    CHECK_EQ(run(h, {"EXPIREAT", "k", to_string(in_100s)}), string(":1\r\n"));
    string ttl = run(h, {"TTL", "k"});
    CHECK(ttl == ":100\r\n" || ttl == ":99\r\n");
    CHECK_EQ(run(h, {"EXPIREAT", "nope", to_string(in_100s)}), string(":0\r\n"));
    CHECK_EQ(run(h, {"EXPIREAT", "k", "1"}), string(":1\r\n")); // past time deletes the key
    CHECK_EQ(run(h, {"GET", "k"}), string("$-1\r\n"));
    CHECK_EQ(run(h, {"EXPIREAT", "k", "abc"}).substr(0, 4), string("-ERR"));
}
