#include "net.h"
#include <iostream>
#include <vector>
#include <thread>
#include <chrono>
#include <string>
#include <cstring>
#include <cstdlib>
#include <algorithm>

using namespace std;

// Reads until we have one "\r\n"-terminated reply (enough for +OK / $-1 / :1).
static bool readLine(socket_t sock, string& pending)
{
    char buffer[1024];
    while (pending.find("\r\n") == string::npos)
    {
        int n = recv(sock, buffer, sizeof(buffer), 0);
        if (n <= 0) return false;
        pending.append(buffer, n);
    }
    pending.erase(0, pending.find("\r\n") + 2);
    return true;
}

// This is the function each thread will run
void clientTask(int id, int num_requests, int port, vector<double>* latencies_us) {
    socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &server_addr.sin_addr);

    if (connect(sock, (struct sockaddr*)&server_addr, sizeof(server_addr)) == SOCKET_ERROR) {
        return; // Connection failed
    }
    int one = 1;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof(one));

    latencies_us->reserve(num_requests);
    string pending;
    for (int i = 0; i < num_requests; i++) {
        string key = "bench:" + to_string(id) + ":" + to_string(i);
        string req = "*3\r\n$3\r\nSET\r\n$" + to_string(key.length()) + "\r\n" + key + "\r\n$3\r\nxyz\r\n";
        auto t0 = chrono::steady_clock::now();
        net_send_all(sock, req.c_str(), req.length());
        if (!readLine(sock, pending)) break; // Wait for +OK
        auto t1 = chrono::steady_clock::now();
        latencies_us->push_back(chrono::duration<double, micro>(t1 - t0).count());
    }
    net_close(sock);
}

int main(int argc, char* argv[]) {
    net_init();

    int num_clients = 50;
    int requests_per_client = 200; // 50 * 200 = 10,000 total
    int port = 6379;
    for (int i = 1; i + 1 < argc; i++) {
        string arg = argv[i];
        if (arg == "-c") num_clients = atoi(argv[++i]);
        else if (arg == "-n") requests_per_client = atoi(argv[++i]);
        else if (arg == "-p") port = atoi(argv[++i]);
    }

    cout << "Starting Concurrent Benchmark with " << num_clients << " simultaneous clients..." << endl;

    vector<vector<double>> latencies(num_clients);
    auto start_time = chrono::steady_clock::now();

    // Spin up all clients at the exact same time!
    vector<thread> threads;
    for (int i = 0; i < num_clients; i++) {
        threads.push_back(thread(clientTask, i, requests_per_client, port, &latencies[i]));
    }

    // Wait for all of them to finish
    for (auto& t : threads) {
        t.join();
    }

    auto end_time = chrono::steady_clock::now();
    chrono::duration<double> elapsed = end_time - start_time;

    vector<double> all;
    for (auto& v : latencies) all.insert(all.end(), v.begin(), v.end());
    sort(all.begin(), all.end());
    auto pct = [&](double p) { return all.empty() ? 0.0 : all[min(all.size() - 1, (size_t)(p * all.size()))]; };

    cout << "\n--- CONCURRENT BENCHMARK RESULTS ---" << endl;
    cout << "Total Requests:  " << all.size() << endl;
    cout << "Total Time:      " << elapsed.count() << " seconds" << endl;
    cout << "Throughput:      " << all.size() / elapsed.count() << " Requests / Second" << endl;
    cout << "Latency p50:     " << pct(0.50) << " us" << endl;
    cout << "Latency p99:     " << pct(0.99) << " us" << endl;

    net_cleanup();
    return 0;
}
