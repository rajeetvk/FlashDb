#include "database.h"
#include "parser.h"
#include <sstream>
#include <filesystem>
using namespace std;

long long Database::nowMs()
{
    return chrono::duration_cast<chrono::milliseconds>(chrono::system_clock::now().time_since_epoch()).count();
}

Database::Database(string aof_path, size_t capacity)
    : aof_path(aof_path), capacity(capacity), loading(false), evicted_keys(0),
      keyspace_hits(0), keyspace_misses(0)
{
    if(aof_path.empty())
    {
        return; // persistence turned off
    }

    loadFromAof();

    aof_file.open(aof_path,ios::app | ios::binary);
    if(!aof_file.is_open())
    {
        printf("Crtical ERROR:Could not open file for writing \n");
    }
}

Database::~Database()
{
    flushAof();
    if(aof_file.is_open())
    aof_file.close();
}

// Replays every command in the AOF to rebuild the in-memory state.
// Uses the same streaming parser as the network code, so it understands both
// the new RESP format and the old "SET key value" lines.
void Database::loadFromAof()
{
    ifstream in_file(aof_path, ios::binary);
    if(!in_file.is_open())
    {
        return;
    }

    stringstream ss;
    ss << in_file.rdbuf();
    string data = ss.str();
    in_file.close();

    loading = true;
    Parser parser;
    vector<string> tokens;
    size_t pos = 0;
    size_t consumed = 0;
    size_t replayed = 0;

    while(pos < data.length())
    {
        ParseStatus status = parser.parseNext(data, pos, tokens, consumed);
        if(status != PARSE_OK)
        {
            // A crash in the middle of a write leaves a half written command
            // at the end of the file. Everything before it is still good.
            // Cut it off, otherwise new commands get appended after the garbage.
            printf("AOF: dropping truncated/corrupt tail at byte %zu\n", pos);
            error_code ec;
            filesystem::resize_file(aof_path, pos, ec);
            break;
        }
        pos += consumed;
        if(tokens.empty()) continue;

        string cmd = tokens[0];
        if(cmd=="SET" && tokens.size()>=3)
        {
            set(tokens[1], tokens[2]);
        }
        else if(cmd=="DEL" && tokens.size()>=2)
        {
            del(tokens[1]);
        }
        else if(cmd=="PEXPIREAT" && tokens.size()>=3)
        {
            try { pexpireAt(tokens[1], stoll(tokens[2])); } catch(...) {}
        }
        else if(cmd=="EXPIRE" && tokens.size()>=3)
        {
            // old AOF files stored relative seconds
            try { expire(tokens[1], stoll(tokens[2])); } catch(...) {}
        }
        else if(cmd=="PERSIST" && tokens.size()>=2)
        {
            persist(tokens[1]);
        }
        else if(cmd=="FLUSHALL")
        {
            flushAll();
        }
        replayed++;
    }
    loading = false;
    printf("Database reloaded from disk (%zu commands, %zu keys)\n", replayed, store.size());
}

// Writes the command to the AOF as a RESP array, so values with spaces
// or newlines survive a restart.
void Database::appendToAof(const vector<string>& args)
{
    if(loading || !aof_file.is_open())
    {
        return;
    }
    string& out = aof_buffer;
    out += "*" + to_string(args.size()) + "\r\n";
    for(const string& a : args)
    {
        out += "$";
        out += to_string(a.length());
        out += "\r\n";
        out += a;
        out += "\r\n";
    }
}

void Database::flushAof()
{
    if(aof_buffer.empty() || !aof_file.is_open())
    {
        return;
    }
    aof_file.write(aof_buffer.data(), aof_buffer.length());
    aof_file.flush();
    aof_buffer.clear();
}

bool Database::isExpired(const Cacheitem& item) const
{
    return item.expire_time != 0 && nowMs() >= item.expire_time;
}

void Database::removeKey(unordered_map<string,Cacheitem>::iterator it)
{
    lru_dll.erase(it->second.lru_it);
    store.erase(it);
}

void Database::set(const string& key,const string& value,bool keep_ttl)
{
    appendToAof({"SET", key, value});

   auto it = store.find(key);
   if(it!=store.end())
   {
    it->second.value=value;
    lru_dll.splice(lru_dll.begin(), lru_dll, it->second.lru_it);
    if(keep_ttl && !isExpired(it->second))
    {
        // INCR keeps the TTL; re-log it so a replay doesn't drop it
        // (the SET we just logged clears the TTL on replay).
        if(it->second.expire_time!=0)
            appendToAof({"PEXPIREAT", key, to_string(it->second.expire_time)});
    }
    else
    {
        it->second.expire_time=0;
    }
    return;
   }
   if(capacity>0 && store.size()>=capacity)
   {
    string oldest=lru_dll.back();
    lru_dll.pop_back();
    store.erase(oldest);
    evicted_keys++;
   }
   lru_dll.push_front(key);

    store.emplace(key, Cacheitem{value,lru_dll.begin(),0});
}

bool Database::get(const string& key,string& value)
{
    auto it = store.find(key);
    if(it==store.end())
    {
        keyspace_misses++;
        return false;
    }
    if(isExpired(it->second))
    {
        // Lazy expiration: the key is only deleted when someone touches it.
        del(key);
        keyspace_misses++;
        return false;
    }

    lru_dll.splice(lru_dll.begin(),lru_dll,it->second.lru_it);
    value = it->second.value;
    keyspace_hits++;
    return true;
}

bool Database::peek(const string& key,string& value)
{
    auto it = store.find(key);
    if(it==store.end() || isExpired(it->second))
    {
        return false;
    }
    value = it->second.value;
    return true;
}

vector<string> Database::keys()
{
    // Walk the LRU list from head (MRU) to tail (LRU), dropping anything
    // that has expired on the way.
    vector<string> out;
    out.reserve(store.size());
    vector<string> expired;
    for(const string& key : lru_dll)
    {
        if(isExpired(store[key])) expired.push_back(key);
        else out.push_back(key);
    }
    for(const string& key : expired) del(key);
    return out;
}

bool Database::del(const string& key)
{
   auto it = store.find(key);
   if(it==store.end())
   {
       return false;
   }
   appendToAof({"DEL", key});
   bool was_live = !isExpired(it->second);
   removeKey(it);
   return was_live;
}

bool Database::exists(const string& key)
{
    auto it = store.find(key);
    if(it==store.end()) return false;
    if(isExpired(it->second))
    {
        del(key);
        return false;
    }
    return true;
}

bool Database::expire(const string& key,long long seconds)
{
    return pexpire(key, seconds * 1000);
}

bool Database::pexpire(const string& key,long long milliseconds)
{
    return pexpireAt(key, nowMs() + milliseconds);
}

bool Database::pexpireAt(const string& key,long long unix_ms)
{
    if(!exists(key))
    {
        return false;
    }
    if(unix_ms <= nowMs())
    {
        // A TTL in the past means "delete now", same as Redis.
        del(key);
        return true;
    }
    store[key].expire_time=unix_ms;
    // Log the absolute time, so a restart doesn't give the key a fresh TTL.
    appendToAof({"PEXPIREAT", key, to_string(unix_ms)});
    return true;
}

bool Database::persist(const string& key)
{
    if(!exists(key)) return false;
    Cacheitem& item = store[key];
    if(item.expire_time==0) return false;
    item.expire_time=0;
    appendToAof({"PERSIST", key});
    return true;
}

long long Database::pttl(const string& key)
{
    if(!exists(key)) return -2;
    const Cacheitem& item = store[key];
    if(item.expire_time==0) return -1;
    long long left = item.expire_time - nowMs();
    return left < 0 ? 0 : left;
}

long long Database::ttl(const string& key)
{
    long long ms = pttl(key);
    if(ms < 0) return ms;
    return (ms + 500) / 1000; // round like Redis does
}

void Database::flushAll()
{
    appendToAof({"FLUSHALL"});
    store.clear();
    lru_dll.clear();
}
