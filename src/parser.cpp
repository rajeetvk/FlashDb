#include "parser.h"
#include<sstream>

// Implementation of the Parser class methods will go here
vector<string> Parser::split(string input)
{
    vector<string>words;
    stringstream ss(input);
    string word;
    while(ss >> word)
    {
        words.push_back(word);
    }

    return words;

}

vector<string> Parser::parse(string input)
{
    vector<string> tokens;
    size_t consumed = 0;
    if (parseNext(input, 0, tokens, consumed) != PARSE_OK)
    {
        tokens.clear();
    }
    return tokens;
}

// Reads a number written as ASCII digits that ends at buffer[end] (the \r).
static bool readNumber(const string& buffer, size_t from, size_t end, long long& out)
{
    if (from >= end) return false;
    bool negative = false;
    if (buffer[from] == '-')
    {
        negative = true;
        from++;
        if (from >= end) return false;
    }
    long long value = 0;
    for (size_t i = from; i < end; i++)
    {
        char c = buffer[i];
        if (c < '0' || c > '9') return false;
        value = value * 10 + (c - '0');
        if (value > 512LL * 1024 * 1024) return false; // same 512MB cap Redis uses
    }
    out = negative ? -value : value;
    return true;
}

ParseStatus Parser::parseNext(const string& buffer, size_t start, vector<string>& tokens, size_t& consumed)
{
    tokens.clear();
    consumed = 0;

    if (start >= buffer.length())
    {
        return PARSE_INCOMPLETE;
    }

    // Inline command: everything up to the newline, split on spaces.
    // This is what telnet, the PowerShell benchmark and old AOF files send.
    if (buffer[start] != '*')
    {
        size_t nl = buffer.find('\n', start);
        if (nl == string::npos)
        {
            if (buffer.length() - start > 64 * 1024) return PARSE_ERROR;
            return PARSE_INCOMPLETE;
        }
        size_t line_end = nl;
        if (line_end > start && buffer[line_end - 1] == '\r') line_end--;
        tokens = split(buffer.substr(start, line_end - start));
        consumed = nl + 1 - start;
        return PARSE_OK;
    }

    // RESP array: *<count>\r\n followed by <count> bulk strings $<len>\r\n<data>\r\n
    size_t pos = start;
    size_t rn = buffer.find("\r\n", pos);
    if (rn == string::npos) return PARSE_INCOMPLETE;

    long long count = 0;
    if (!readNumber(buffer, pos + 1, rn, count) || count < 0 || count > 1024 * 1024)
    {
        return PARSE_ERROR;
    }
    pos = rn + 2;

    // Fill `tokens` in place: the caller reuses the same vector for every
    // command, so after the first few commands this allocates nothing.
    for (long long i = 0; i < count; i++)
    {
        if (pos >= buffer.length()) { tokens.clear(); return PARSE_INCOMPLETE; }
        if (buffer[pos] != '$') { tokens.clear(); return PARSE_ERROR; }

        rn = buffer.find('\r', pos);
        if (rn == string::npos || rn + 1 >= buffer.length()) { tokens.clear(); return PARSE_INCOMPLETE; }

        long long len = 0;
        if (buffer[rn + 1] != '\n' || !readNumber(buffer, pos + 1, rn, len) || len < 0)
        {
            tokens.clear();
            return PARSE_ERROR;
        }
        pos = rn + 2;

        if (buffer.length() < pos + (size_t)len + 2) { tokens.clear(); return PARSE_INCOMPLETE; }
        if (buffer[pos + len] != '\r' || buffer[pos + len + 1] != '\n') { tokens.clear(); return PARSE_ERROR; }

        tokens.emplace_back(buffer, pos, (size_t)len);
        pos = pos + (size_t)len + 2;
    }

    consumed = pos - start;
    return PARSE_OK;
}
