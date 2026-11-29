#pragma once

#include <string>
#include <vector>

using namespace std;

// Result of trying to pull ONE command out of a byte buffer.
enum ParseStatus
{
    PARSE_OK,          // a full command was read, `consumed` bytes can be dropped
    PARSE_INCOMPLETE,  // need more bytes from the socket (TCP can split a command)
    PARSE_ERROR        // the client sent something that is not valid RESP
};

class Parser{
    public:

    // Old helpers, still used for simple one-shot parsing.
    vector<string> parse(string input);
    vector<string> split(string input);

    // Streaming parser used by the event loop and by AOF replay.
    // Reads one command starting at `start`. Supports both RESP arrays
    // (*2\r\n$3\r\nGET\r\n$1\r\nk\r\n) and inline commands (GET k\r\n).
    ParseStatus parseNext(const string& buffer, size_t start, vector<string>& tokens, size_t& consumed);

};

// The Parser class will handle reading the raw string from the client
// and breaking it down into an actionable command (like splitting "SET key value")
