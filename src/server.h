#pragma once
#include "net.h"
#include "parser.h"
#include "database.h"
#include "commands.h"
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

// The Server class will handle all the networking logic (sockets + event loop).
class Server {
private:
    socket_t server_socket;
    int port;
    Database db;
    CommandHandler handler;
    Parser parser;

    // Every client gets its own input buffer, because TCP is a byte stream:
    // one recv() can hold half a command, or ten pipelined commands.
    unordered_map<socket_t, string> client_buffers;

public:
    Server(int port, string aof_path = "database.aof", size_t max_keys = 0);
    ~Server();
    
    bool start();
    void listenForClients();
    bool handleClient(socket_t client_socket);
};
