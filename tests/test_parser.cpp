#include "test_framework.h"
#include "parser.h"

using namespace std;

TEST(parser_inline_command)
{
    Parser p;
    vector<string> t = p.parse("SET name FlashDb\r\n");
    CHECK_EQ(t.size(), (size_t)3);
    CHECK_EQ(t[0], string("SET"));
    CHECK_EQ(t[2], string("FlashDb"));
}

TEST(parser_resp_array)
{
    Parser p;
    vector<string> t = p.parse("*2\r\n$3\r\nGET\r\n$4\r\nname\r\n");
    CHECK_EQ(t.size(), (size_t)2);
    CHECK_EQ(t[0], string("GET"));
    CHECK_EQ(t[1], string("name"));
}

TEST(parser_resp_value_with_spaces_and_crlf)
{
    // Bulk strings are length-prefixed, so they can hold anything.
    Parser p;
    vector<string> t;
    size_t used = 0;
    string msg = "*3\r\n$3\r\nSET\r\n$1\r\nk\r\n$12\r\nhello\r\nworld\r\n";
    CHECK_EQ(p.parseNext(msg, 0, t, used), PARSE_OK);
    CHECK_EQ(t[2], string("hello\r\nworld"));
    CHECK_EQ(used, msg.length());
}

TEST(parser_empty_bulk_string)
{
    Parser p;
    vector<string> t;
    size_t used = 0;
    CHECK_EQ(p.parseNext("*3\r\n$3\r\nSET\r\n$1\r\nk\r\n$0\r\n\r\n", 0, t, used), PARSE_OK);
    CHECK_EQ(t.size(), (size_t)3);
    CHECK_EQ(t[2], string(""));
}

TEST(parser_incomplete_at_every_split_point)
{
    // TCP can cut a command anywhere. Every prefix must be INCOMPLETE,
    // never a wrong command.
    Parser p;
    string msg = "*3\r\n$3\r\nSET\r\n$3\r\nkey\r\n$5\r\nvalue\r\n";
    vector<string> t;
    size_t used = 0;
    for (size_t cut = 1; cut < msg.length(); cut++)
    {
        CHECK_EQ(p.parseNext(msg.substr(0, cut), 0, t, used), PARSE_INCOMPLETE);
    }
    CHECK_EQ(p.parseNext(msg, 0, t, used), PARSE_OK);
}

TEST(parser_pipelined_commands)
{
    Parser p;
    string buf = "*1\r\n$4\r\nPING\r\nGET a\r\n*2\r\n$3\r\nGET\r\n$1\r\nb\r\n";
    vector<string> t;
    size_t pos = 0, used = 0;
    vector<string> names;
    while (p.parseNext(buf, pos, t, used) == PARSE_OK)
    {
        names.push_back(t[0] + (t.size() > 1 ? " " + t[1] : ""));
        pos += used;
    }
    CHECK_EQ(names.size(), (size_t)3);
    CHECK_EQ(names[0], string("PING"));
    CHECK_EQ(names[1], string("GET a"));
    CHECK_EQ(names[2], string("GET b"));
    CHECK_EQ(pos, buf.length());
}

TEST(parser_rejects_garbage)
{
    Parser p;
    vector<string> t;
    size_t used = 0;
    CHECK_EQ(p.parseNext("*x\r\n", 0, t, used), PARSE_ERROR);
    CHECK_EQ(p.parseNext("*1\r\n+PING\r\n", 0, t, used), PARSE_ERROR);
    CHECK_EQ(p.parseNext("*1\r\n$-5\r\n", 0, t, used), PARSE_ERROR);
    CHECK_EQ(p.parseNext("*1\r\n$4\r\nPINGXX", 0, t, used), PARSE_ERROR);
}
