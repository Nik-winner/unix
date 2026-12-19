#include "common.hpp"

int main() {
    int port = getenv("PORT") ? atoi(getenv("PORT")) : 8000;
    std::string rhost = getenv("REDIS_HOST") ? getenv("REDIS_HOST") : "broker";
    Redis r(rhost);

    HttpServer srv(port, [&](const HttpRequest& q) -> HttpResponse {
        if (q.method == "POST" && q.path == "/jobs") {
            long long n = 200000;
            size_t p = q.query.find("n=");
            if (p != std::string::npos) n = atoll(q.query.c_str() + p + 2);
            std::string text = q.body;
            for (auto& ch : text) if (ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
            if (text.empty()) text = "hello horizontal world";
            std::string id = random_hex(12);
            r.cmd({"LPUSH", "jobs",
                   id + " " + std::to_string(n) + " " + text});
            return {202, "{\"id\":\"" + id + "\",\"status\":\"queued\"}"};
        }
        if (q.method == "GET" && q.path == "/stats") {
            std::string workers = "{";
            bool first = true;
            Reply w = r.cmd({"SMEMBERS", "workers"});
            if (w.type == Reply::ARR)
                for (auto& nm : w.arr) {
                    if (r.cmd({"EXISTS", "alive:" + nm.str}).num == 0) {
                        r.cmd({"SREM", "workers", nm.str});
                        continue;
                    }
                    if (!first) workers += ",";
                    first = false;
                    workers += "\"" + nm.str + "\":" +
                        std::to_string(r.cmd({"GET", "stats:" + nm.str}).num);
                }
            workers += "}";
            return {200, "{\"queue_depth\":" +
                std::to_string(r.cmd({"LLEN", "jobs"}).num) +
                ",\"done\":" + std::to_string(r.cmd({"LLEN", "done"}).num) +
                ",\"workers\":" + workers + "}"};
        }
        if (q.method == "GET" && q.path.rfind("/jobs/", 0) == 0) {
            Reply g = r.cmd({"GET", "result:" + q.path.substr(6)});
            if (g.type == Reply::NIL)
                return {404, "{\"error\":\"задача не найдена или ещё выполняется\"}"};
            return {200, g.str};
        }
        return {200, "{\"usage\":[\"POST /jobs?n=200000 (тело - текст)\","
                     "\"GET /jobs/<id>\",\"GET /stats\"]}"};
    });

    install_stop_handler();
    std::thread([&] {
        while (!stop_flag())
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        srv.stop();
    }).detach();

    printf("[manager] слушаю :%d, брокер %s\n", port, rhost.c_str());
    fflush(stdout);
    srv.run();
    srv.wait_idle(5);
    printf("[manager] остановлен штатно\n");
    return 0;
}
