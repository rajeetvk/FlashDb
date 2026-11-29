#include "net.h"
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <cstdlib>
#include <cstring>

using namespace std;

// Splits the typed line into words. "double quotes" keep spaces together,
// so you can do: SET greeting "hello world"
static vector<string> splitArgs(const string& line)
{
    vector<string> args;
    string current;
    bool in_quotes = false, has_token = false;
    for (char c : line)
    {
        if (c == '"') { in_quotes = !in_quotes; has_token = true; }
        else if (c == ' ' && !in_quotes)
        {
            if (has_token) { args.push_back(current); current.clear(); has_token = false; }
        }
        else { current += c; has_token = true; }
    }
    if (has_token) args.push_back(current);
    return args;
}

// Encodes the command as a RESP array, exactly like redis-cli does.
static string toResp(const vector<string>& args)
{
    string out = "*" + to_string(args.size()) + "\r\n";
    for (const string& a : args) out += "$" + to_string(a.length()) + "\r\n" + a + "\r\n";
    return out;
}

// Tries to read one full RESP reply starting at pos. Returns false if more
// bytes are needed. `pretty` gets the human readable version.
static bool readReply(const string& buf, size_t& pos, string& pretty, const string& indent)
{
    size_t rn = buf.find("\r\n", pos);
    if (rn == string::npos) return false;
    char type = buf[pos];
    string line = buf.substr(pos + 1, rn - pos - 1);
    size_t next = rn + 2;

    if (type == '+') { pretty += line + "\n"; }
    else if (type == '-') { pretty += "(error) " + line + "\n"; }
    else if (type == ':') { pretty += "(integer) " + line + "\n"; }
    else if (type == '$')
    {
        long long len = atoll(line.c_str());
        if (len < 0) { pretty += "(nil)\n"; }
        else
        {
            if (buf.length() < next + (size_t)len + 2) return false;
            pretty += "\"" + buf.substr(next, (size_t)len) + "\"\n";
            next += (size_t)len + 2;
        }
    }
    else if (type == '*')
    {
        long long count = atoll(line.c_str());
        if (count <= 0) { pretty += (count == 0 ? "(empty array)\n" : "(nil)\n"); }
        for (long long i = 0; i < count; i++)
        {
            string item;
            if (!readReply(buf, next, item, indent + "   ")) return false;
            pretty += (i == 0 ? "" : indent) + to_string(i + 1) + ") " + item;
        }
    }
    else { pretty += buf.substr(pos, rn - pos) + "\n"; }

    pos = next;
    return true;
}

int main(int argc, char* argv[]) {
    int port = 6379;
    string host = "127.0.0.1";
    for (int i = 1; i + 1 < argc; i++)
    {
        string arg = argv[i];
        if (arg == "-p") port = atoi(argv[++i]);
        else if (arg == "-h") host = argv[++i];
    }

    // 1. Initialize the socket library
    if (!net_init()) {
        cout << "Failed to initialize sockets." << endl;
        return 1;
    }

    // 2. Create the Socket
    socket_t client_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (client_socket == INVALID_SOCKET) {
        cout << "Failed to create socket." << endl;
        net_cleanup();
        return 1;
    }

    // 3. Setup the Server Address
    sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    inet_pton(AF_INET, host.c_str(), &server_addr.sin_addr);

    // 4. Connect to the Server
    if (connect(client_socket, (struct sockaddr*)&server_addr, sizeof(server_addr)) == SOCKET_ERROR) {
        cout << "Failed to connect to FlashDb on " << host << ":" << port << "." << endl;
        cout << "Make sure flashdb-server is running!" << endl;
        net_close(client_socket);
        net_cleanup();
        return 1;
    }

    cout << "Connected to FlashDb! Type 'exit' to quit." << endl;

    string command;
    char buffer[4096];

    // 5. The Interactive CLI Loop
    while (true) {
        cout << "flashdb> ";
        if (!getline(cin, command)) break;

        if (command == "exit" || command == "quit") {
            break;
        }
        vector<string> args = splitArgs(command);
        if (args.empty()) {
            continue;
        }

        string network_command = toResp(args);
        if (!net_send_all(client_socket, network_command.c_str(), network_command.length())) {
            cout << "Connection lost." << endl;
            break;
        }

        // Keep reading until one whole reply has arrived
        string received;
        string pretty;
        size_t pos = 0;
        bool ok = true;
        while (true) {
            pos = 0;
            pretty.clear();
            if (!received.empty() && readReply(received, pos, pretty, "")) break;
            int bytes_received = recv(client_socket, buffer, sizeof(buffer), 0);
            if (bytes_received <= 0) { ok = false; break; }
            received.append(buffer, bytes_received);
        }
        if (!ok) {
            cout << "Connection lost." << endl;
            break;
        }
        cout << pretty;
    }

    // 6. Cleanup
    net_close(client_socket);
    net_cleanup();
    return 0;
}
