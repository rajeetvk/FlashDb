#pragma once

#include "database.h"
#include <string>
#include <vector>

using namespace std;

// Turns one parsed command (["SET","name","FlashDb"]) into the RESP reply
// the client should receive. Kept separate from the socket code so it can be
// unit tested without opening a single connection.
class CommandHandler
{
    private:
    Database& db;
    unsigned long long commands_processed;

    public:
    CommandHandler(Database& db);
    string execute(const vector<string>& tokens);
    unsigned long long processed() const { return commands_processed; }
};

// RESP reply builders
namespace resp
{
    string simple(const string& s);              // +OK
    string error(const string& s);               // -ERR ...
    string integer(long long n);                 // :1
    string bulk(const string& s);                // $7\r\nFlashDb
    string nullBulk();                           // $-1
    string array(const vector<string>& items);   // *2 $..  $..
}
