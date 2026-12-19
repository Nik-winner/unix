#include <chrono>
#include <ctime>
#include "common.hpp"

int main(int argc, char** argv) {
    std::string base = getenv("MANAGER_URL") ? getenv("MANAGER_URL")
                                             : "http://127.0.0.1:8000";
    std::string hp = base.substr(base.find("://") + 3);
    std::string host = hp.substr(0, hp.find(':'));
    int port = 8000;
    if (hp.find(':') != std::string::npos) port = atoi(hp.c_str() + hp.find(':') + 1);
    std::string cmd = argc > 1 ? argv[1] : "stats";

    if (cmd == "submit") {
        int count = argc > 2 ? atoi(argv[2]) : 10;
        std::string n = argc > 3 ? argv[3] : "200000";
        std::string last;
        for (int i = 0; i < count; ++i) {
            std::string text = "task " + std::to_string(i) + " task " + std::to_string(i);
            last = http_request(host, port, "POST", "/jobs?n=" + n, text).body;
        }
        printf("поставлено задач: %d, последний ответ: %s\n", count, last.c_str());
    } else if (cmd == "stats") {
        printf("%s\n", http_request(host, port, "GET", "/stats", "").body.c_str());
    } else if (cmd == "result" && argc > 2) {
        printf("%s\n", http_request(host, port, "GET",
               std::string("/jobs/") + argv[2], "").body.c_str());
    } else if (cmd == "watch") {
        for (;;) {
            time_t t = time(nullptr);
            struct tm tmv;
            localtime_r(&t, &tmv);
            char ts[16];
            strftime(ts, sizeof ts, "%T", &tmv);
            printf("%s %s\n", ts,
                   http_request(host, port, "GET", "/stats", "").body.c_str());
            fflush(stdout);
            std::this_thread::sleep_for(std::chrono::seconds(2));
        }
    } else {
        printf("использование: client submit <кол-во> [n] | stats | result <id> | watch\n");
    }
    return 0;
}
