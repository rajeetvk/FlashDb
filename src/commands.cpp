#include "commands.h"
#include <algorithm>
#include <cctype>

namespace resp
{
    string simple(const string& s) { return "+" + s + "\r\n"; }
    string error(const string& s) { return "-" + s + "\r\n"; }
    string integer(long long n) { return ":" + to_string(n) + "\r\n"; }
    string bulk(const string& s) { return "$" + to_string(s.length()) + "\r\n" + s + "\r\n"; }
    string nullBulk() { return "$-1\r\n"; }
    string array(const vector<string>& items)
    {
        string out = "*" + to_string(items.size()) + "\r\n";
        for (const string& item : items) out += bulk(item);
        return out;
    }
}

// Replies that never change are built once instead of on every command.
static const string REPLY_OK = "+OK\r\n";
static const string REPLY_PONG = "+PONG\r\n";
static const string REPLY_NIL = "$-1\r\n";

static string toUpper(string s)
{
    for (char& c : s) c = (char)toupper((unsigned char)c);
    return s;
}

static string toLower(string s)
{
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

static bool toInteger(const string& s, long long& out)
{
    if (s.empty() || s.length() > 20) return false;
    size_t idx = 0;
    try {
        out = stoll(s, &idx);
    } catch (...) {
        return false;
    }
    return idx == s.length();
}

static string wrongArgs(const string& cmd)
{
    return resp::error("ERR wrong number of arguments for '" + toLower(cmd) + "' command");
}

CommandHandler::CommandHandler(Database& db) : db(db), commands_processed(0)
{
}

string CommandHandler::execute(const vector<string>& tokens)
{
    if (tokens.empty())
    {
        return "";
    }
    commands_processed++;

    string command = toUpper(tokens[0]);
    size_t argc = tokens.size();

    if (command == "PING")
    {
        if (argc == 1) return REPLY_PONG;
        if (argc == 2) return resp::bulk(tokens[1]);
        return wrongArgs(command);
    }
    else if (command == "ECHO")
    {
        if (argc != 2) return wrongArgs(command);
        return resp::bulk(tokens[1]);
    }
    else if (command == "SET")
    {
        if (argc < 3) return wrongArgs(command);
        long long ttl_ms = 0;
        bool nx = false, xx = false;
        for (size_t i = 3; i < argc; i++)
        {
            string opt = toUpper(tokens[i]);
            if ((opt == "EX" || opt == "PX") && i + 1 < argc)
            {
                long long n = 0;
                if (!toInteger(tokens[i + 1], n) || n <= 0)
                    return resp::error("ERR invalid expire time in 'set' command");
                ttl_ms = (opt == "EX") ? n * 1000 : n;
                i++;
            }
            else if (opt == "NX") nx = true;
            else if (opt == "XX") xx = true;
            else return resp::error("ERR syntax error");
        }
        if (nx && xx) return resp::error("ERR syntax error");

        if (nx || xx)
        {
            bool present = db.exists(tokens[1]);
            if ((nx && present) || (xx && !present)) return REPLY_NIL;
        }

        db.set(tokens[1], tokens[2]);
        if (ttl_ms > 0) db.pexpire(tokens[1], ttl_ms);
        return REPLY_OK;
    }
    else if (command == "GET")
    {
        if (argc != 2) return wrongArgs(command);
        string value;
        if (!db.get(tokens[1], value)) return REPLY_NIL;
        return resp::bulk(value);
    }
    else if (command == "PEEK")
    {
        // Debug read: returns the value without promoting the key in the LRU
        // list, so you can look at the cache without changing what gets evicted.
        if (argc != 2) return wrongArgs(command);
        string value;
        if (!db.peek(tokens[1], value)) return REPLY_NIL;
        return resp::bulk(value);
    }
    else if (command == "KEYS")
    {
        // Only "KEYS" and "KEYS *" are supported (no glob patterns yet).
        // The order is the LRU order: most recently used first.
        if (argc > 2) return wrongArgs(command);
        if (argc == 2 && tokens[1] != "*")
            return resp::error("ERR only the '*' pattern is supported");
        return resp::array(db.keys());
    }
    else if (command == "STATS")
    {
        string stats = "keys:" + to_string(db.size()) +
                       ",capacity:" + to_string(db.getCapacity()) +
                       ",hits:" + to_string(db.hits()) +
                       ",misses:" + to_string(db.misses()) +
                       ",evictions:" + to_string(db.evictions());
        return resp::simple(stats);
    }
    else if (command == "DEL")
    {
        if (argc < 2) return wrongArgs(command);
        long long removed = 0;
        for (size_t i = 1; i < argc; i++)
        {
            if (db.del(tokens[i])) removed++;
        }
        return resp::integer(removed);
    }
    else if (command == "EXISTS")
    {
        if (argc < 2) return wrongArgs(command);
        long long found = 0;
        for (size_t i = 1; i < argc; i++)
        {
            if (db.exists(tokens[i])) found++;
        }
        return resp::integer(found);
    }
    else if (command == "EXPIRE" || command == "PEXPIRE")
    {
        if (argc != 3) return wrongArgs(command);
        long long n = 0;
        if (!toInteger(tokens[2], n))
            return resp::error("ERR value is not an integer or out of range");
        bool ok = (command == "EXPIRE") ? db.expire(tokens[1], n) : db.pexpire(tokens[1], n);
        return resp::integer(ok ? 1 : 0);
    }
    else if (command == "EXPIREAT" || command == "PEXPIREAT")
    {
        if (argc != 3) return wrongArgs(command);
        long long t = 0;
        if (!toInteger(tokens[2], t))
            return resp::error("ERR value is not an integer or out of range");
        long long unix_ms = (command == "EXPIREAT") ? t * 1000 : t;
        return resp::integer(db.pexpireAt(tokens[1], unix_ms) ? 1 : 0);
    }
    else if (command == "TTL" || command == "PTTL")
    {
        if (argc != 2) return wrongArgs(command);
        return resp::integer(command == "TTL" ? db.ttl(tokens[1]) : db.pttl(tokens[1]));
    }
    else if (command == "PERSIST")
    {
        if (argc != 2) return wrongArgs(command);
        return resp::integer(db.persist(tokens[1]) ? 1 : 0);
    }
    else if (command == "INCR" || command == "DECR" || command == "INCRBY" || command == "DECRBY")
    {
        bool by = (command == "INCRBY" || command == "DECRBY");
        if (argc != (by ? 3u : 2u)) return wrongArgs(command);

        long long delta = 1;
        if (by && !toInteger(tokens[2], delta))
            return resp::error("ERR value is not an integer or out of range");
        if (command[0] == 'D') delta = -delta;

        long long current = 0;
        string value;
        if (db.get(tokens[1], value) && !toInteger(value, current))
            return resp::error("ERR value is not an integer or out of range");

        current += delta;
        db.set(tokens[1], to_string(current), true);
        return resp::integer(current);
    }
    else if (command == "DBSIZE")
    {
        return resp::integer((long long)db.size());
    }
    else if (command == "FLUSHALL" || command == "FLUSHDB")
    {
        db.flushAll();
        return resp::simple("OK");
    }
    else if (command == "INFO")
    {
        string info = "# Server\r\nflashdb_version:1.0.0\r\n"
                      "# Stats\r\ntotal_commands_processed:" + to_string(commands_processed) + "\r\n"
                      "evicted_keys:" + to_string(db.evictions()) + "\r\n"
                      "keyspace_hits:" + to_string(db.hits()) + "\r\n"
                      "keyspace_misses:" + to_string(db.misses()) + "\r\n"
                      "# Memory\r\nmaxkeys:" + to_string(db.getCapacity()) + "\r\n"
                      "# Keyspace\r\ndb0:keys=" + to_string(db.size()) + "\r\n";
        return resp::bulk(info);
    }
    else if (command == "CONFIG")
    {
        // redis-benchmark asks for these two settings when it starts.
        if (argc < 3 || toUpper(tokens[1]) != "GET") return resp::array({});
        vector<string> pairs;
        for (size_t i = 2; i < argc; i++)
        {
            string name = toLower(tokens[i]);
            if (name == "save") { pairs.push_back("save"); pairs.push_back(""); }
            else if (name == "appendonly") { pairs.push_back("appendonly"); pairs.push_back(db.persistenceEnabled() ? "yes" : "no"); }
            else if (name == "maxkeys") { pairs.push_back("maxkeys"); pairs.push_back(to_string(db.getCapacity())); }
        }
        return resp::array(pairs);
    }
    else if (command == "COMMAND")
    {
        // redis-cli calls COMMAND DOCS on startup. An empty array tells it
        // "nothing to report" instead of an error.
        return resp::array({});
    }
    else if (command == "SELECT")
    {
        if (argc == 2 && tokens[1] == "0") return resp::simple("OK");
        return resp::error("ERR FlashDb only has database 0");
    }

    return resp::error("ERR unknown command '" + tokens[0] + "'");
}
