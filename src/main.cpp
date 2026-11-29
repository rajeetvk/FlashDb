#include "server.h"
#include <cstdlib>
#include <cstring>

static void printUsage()
{
    cout << "Usage: flashdb-server [--port N] [--maxkeys N] [--aof FILE] [--no-aof]\n"
         << "  --port N      TCP port to listen on (default 6379)\n"
         << "  --maxkeys N   evict the least recently used key after N keys (default 0 = no limit)\n"
         << "  --aof FILE    append-only file used for persistence (default database.aof)\n"
         << "  --no-aof      keep everything in memory only\n";
}

// This is the entry point of your application.
int main(int argc, char* argv[]) {
    int port = 6379;
    size_t max_keys = 0;
    string aof_path = "database.aof";

    for (int i = 1; i < argc; i++)
    {
        string arg = argv[i];
        bool has_value = (i + 1 < argc);
        if (arg == "--port" && has_value) port = atoi(argv[++i]);
        else if (arg == "--maxkeys" && has_value) max_keys = (size_t)strtoull(argv[++i], nullptr, 10);
        else if (arg == "--aof" && has_value) aof_path = argv[++i];
        else if (arg == "--no-aof") aof_path = "";
        else
        {
            printUsage();
            return arg == "--help" || arg == "-h" ? 0 : 1;
        }
    }

    // Instantiate our Server on the chosen port
    Server server(port, aof_path, max_keys);
    
    // If it starts up successfully, begin the infinite listening loop
    if (server.start()) {
        server.listenForClients();
        return 0;
    }
    
    return 1;
}
