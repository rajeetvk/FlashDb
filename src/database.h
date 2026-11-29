#include<string>
#include<unordered_map>
#include <fstream>
#include <iostream>
#include <list>
#include <utility>
#include <vector>
#include <chrono>

using namespace std;

#pragma once

struct Cacheitem
{
    string value;
    list<string>::iterator lru_it;
    long long expire_time; // absolute unix time in milliseconds, 0 = never expires
};

class Database
{
    private:
    
    list<string>lru_dll;
    unordered_map<string,Cacheitem>store;
    ofstream aof_file;
    string aof_buffer;      // commands waiting to be written to the AOF
    string aof_path;
    size_t capacity;        // 0 = unlimited (no LRU eviction)
    bool loading;           // true while replaying the AOF, so we don't re-log
    unsigned long long evicted_keys;
    unsigned long long keyspace_hits;
    unsigned long long keyspace_misses;

    void appendToAof(const vector<string>& args);
    void loadFromAof();
    void removeKey(unordered_map<string,Cacheitem>::iterator it);
    bool isExpired(const Cacheitem& item) const;

    public:
    // capacity = max number of keys before the LRU key is evicted (0 = no limit)
    // aof_path = file used for Append-Only-File persistence ("" = persistence off)
    Database(string aof_path = "database.aof", size_t capacity = 0);
    ~Database();

    static long long nowMs();

    void set(const string& key,const string& value,bool keep_ttl=false);
    bool get(const string& key,string& value);
    bool peek(const string& key,string& value); // like get, but doesn't touch LRU order or hit/miss stats
    vector<string> keys(); // live keys, most recently used first
    bool del(const string& key);
    bool exists(const string& key);
    bool expire(const string& key,long long seconds);
    bool pexpire(const string& key,long long milliseconds);
    bool pexpireAt(const string& key,long long unix_ms);
    bool persist(const string& key);
    long long pttl(const string& key);   // -2 = no such key, -1 = no TTL
    long long ttl(const string& key);
    void flushAll();

    // Writes the buffered AOF commands to the file. The server calls this once
    // per batch, right BEFORE it sends the replies (so a client never gets +OK
    // for a write that isn't in the log yet).
    void flushAof();

    size_t size() const { return store.size(); }
    size_t getCapacity() const { return capacity; }
    bool persistenceEnabled() const { return aof_file.is_open(); }
    unsigned long long evictions() const { return evicted_keys; }
    unsigned long long hits() const { return keyspace_hits; }
    unsigned long long misses() const { return keyspace_misses; }
};
