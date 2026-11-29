#include "server.h"
#include <stdio.h>
#include <cstring>

using namespace std;

// Constructor initializes variables
Server::Server(int port, string aof_path, size_t max_keys)
    : server_socket(INVALID_SOCKET), port(port), db(aof_path, max_keys), handler(db)
{
}

// Destructor cleans up when the server shuts down
Server::~Server()
{
    for (auto& entry : client_buffers)
    {
        net_close(entry.first);
    }
    if (server_socket != INVALID_SOCKET)
    {
        net_close(server_socket);
    }
    net_cleanup();
}

bool Server::start()
{
    if (!net_init())
    {
        printf("Socket library initialization failed!\n");
        return false;
    }

    server_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (server_socket == INVALID_SOCKET)
    {
        cout << "Socket creation failed " << endl;
        return false;
    }

    // Lets us restart the server right away instead of waiting for TIME_WAIT.
    int yes = 1;
    setsockopt(server_socket, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));

    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(port);

    if (::bind(server_socket, (struct sockaddr*)&address, sizeof(address)) == SOCKET_ERROR)
    {
        cout << "Bind failed (is port " << port << " already in use?)" << endl;
        return false;
    }

    if (listen(server_socket, SOMAXCONN) == SOCKET_ERROR)
    {
        cout << "Listen failed" << endl;
        return false;
    }
    cout << "FlashDb ready. Listening on port " << port;
    if (db.getCapacity() > 0) cout << " (maxkeys " << db.getCapacity() << ", LRU eviction on)";
    cout << endl;
    return true;
}

// The event loop: one thread, many clients.
// poll() replaces the old Windows-only select()/fd_array code. Same idea
// (sleep until any socket has data), but it works the same on Linux, macOS
// and Windows (WSAPoll) and has no 1024-socket FD_SETSIZE limit.
void Server::listenForClients()
{
    vector<pollfd_t> fds;

    while (true)
    {
        // 1. Build the buzzer board: the front door + every connected client
        fds.clear();
        pollfd_t door;
        door.fd = server_socket;
        door.events = POLLIN;
        door.revents = 0;
        fds.push_back(door);
        for (auto& entry : client_buffers)
        {
            pollfd_t p;
            p.fd = entry.first;
            p.events = POLLIN;
            p.revents = 0;
            fds.push_back(p);
        }

        // 2. Put the Waiter to sleep until ANY socket buzzes!
        int ready = net_poll(fds.data(), fds.size(), -1);
        if (ready < 0)
        {
#ifndef _WIN32
            if (errno == EINTR) continue;
#endif
            cout << "poll error " << net_last_error() << endl;
            break;
        }

        // 3. A buzzer went off! Find out who it was:
        for (size_t i = 0; i < fds.size(); i++)
        {
            if (fds[i].revents == 0) continue;
            socket_t buzzed_socket = fds[i].fd;

            if (buzzed_socket == server_socket)
            {
                // The front door buzzed! A new client is here.
                socket_t client_socket = accept(server_socket, nullptr, nullptr);
                if (client_socket != INVALID_SOCKET)
                {
                    // Replies are small; don't let Nagle's algorithm hold them back.
                    int one = 1;
                    setsockopt(client_socket, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof(one));
                    client_buffers[client_socket] = ""; // Hand them a buzzer
                }
            }
            else
            {
                // A client's table buzzed! They sent data (or hung up).
                if (!handleClient(buzzed_socket))
                {
                    // They left, take their buzzer back
                    client_buffers.erase(buzzed_socket);
                    net_close(buzzed_socket);
                }
            }
        }
    }
}

// Reads whatever the client sent, runs every complete command in the buffer,
// and sends all the replies back in one go. Returns false when the client is gone.
bool Server::handleClient(socket_t client_socket) 
{
    char buffer[16 * 1024];
    int bytes_recieved = recv(client_socket, buffer, sizeof(buffer), 0);

    if (bytes_recieved == 0)
    {
        return false; // Connection closed by client
    }
    if (bytes_recieved < 0)
    {
        return false; // Recieve error
    }

    string& pending = client_buffers[client_socket];
    pending.append(buffer, bytes_recieved);

    string replies;
    vector<string> tokens;
    size_t pos = 0;
    size_t consumed = 0;
    bool keep_open = true;

    while (pos < pending.length())
    {
        ParseStatus status = parser.parseNext(pending, pos, tokens, consumed);
        if (status == PARSE_INCOMPLETE)
        {
            break; // wait for the rest of the command to arrive
        }
        if (status == PARSE_ERROR)
        {
            replies += resp::error("ERR Protocol error");
            keep_open = false;
            break;
        }
        pos += consumed;

        if (!tokens.empty() && (tokens[0] == "QUIT" || tokens[0] == "quit"))
        {
            replies += resp::simple("OK");
            keep_open = false;
            break;
        }
        replies += handler.execute(tokens);
    }
    pending.erase(0, pos);

    // Write-ahead: the log hits the OS before the client sees +OK.
    db.flushAof();

    if (!replies.empty() && !net_send_all(client_socket, replies.data(), replies.length()))
    {
        return false;
    }
    return keep_open;
}
