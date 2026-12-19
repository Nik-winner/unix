#include <chrono>
#include "common.hpp"

static std::string NAME;

static void drain(Redis& r, const std::string& key) {
    long long n = 0;
    for (;;) {
        Reply p = r.cmd({"RPOP", key});
        if (p.type == Reply::NIL) break;
        r.cmd({"LPUSH", "jobs", p.str});
        ++n;
    }
    if (n) {
        r.cmd({"DEL", key});
        printf("[%s] возвращено задач в очередь после сбоев: %lld\n", NAME.c_str(), n);
    }
}

static void reclaim(Redis& r, const std::string& proc) {
    drain(r, proc);
    std::string cursor = "0";
    do {
        Reply s = r.cmd({"SCAN", cursor, "MATCH", "processing:*", "COUNT", "100"});
        if (s.type != Reply::ARR || s.arr.size() != 2) break;
        cursor = s.arr[0].str;
        for (auto& k : s.arr[1].arr) {
            std::string who = k.str.substr(k.str.find(':') + 1);
            if (who != NAME && r.cmd({"EXISTS", "alive:" + who}).num == 0)
                drain(r, k.str);
        }
    } while (cursor != "0");
}

int main() {
    install_stop_handler();
    NAME = getenv("WORKER_NAME") ? getenv("WORKER_NAME") : hostname();
    std::string rhost = getenv("REDIS_HOST") ? getenv("REDIS_HOST") : "broker";
    const std::string proc = "processing:" + NAME;
    Redis r(rhost);
    reclaim(r, proc);
    r.cmd({"SET", "alive:" + NAME, "1", "EX", "30"});
    r.cmd({"SADD", "workers", NAME});
    printf("[%s] готов брать задачи\n", NAME.c_str());
    fflush(stdout);

    while (!stop_flag()) {
        r.cmd({"SET", "alive:" + NAME, "1", "EX", "30"});
        Reply t = r.cmd({"BLMOVE", "jobs", proc, "RIGHT", "LEFT", "3"});
        if (t.type == Reply::NIL) continue;
        const std::string& raw = t.str;
        size_t p1 = raw.find(' ');
        size_t p2 = p1 == std::string::npos ? p1 : raw.find(' ', p1 + 1);
        if (p2 == std::string::npos) continue;
        std::string id = raw.substr(0, p1);
        long long n = atoll(raw.c_str() + p1 + 1);
        std::string text = raw.substr(p2 + 1);

        auto t0 = std::chrono::steady_clock::now();
        unsigned char h[32];
        sha256::raw(text.data(), text.size(), h);
        for (long long i = 0; i < n; ++i) sha256::raw(h, 32, h);
        int words = 0;
        bool inw = false;
        for (char ch : text) {
            if (ch == ' ') inw = false;
            else if (!inw) { inw = true; ++words; }
        }
        double dt = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - t0).count();

        r.cmd({"LREM", proc, "1", raw});             // задача выполнена
        r.cmd({"INCR", "stats:" + NAME});
        char js[1024];
        snprintf(js, sizeof js,
            "{\"id\":\"%s\",\"worker\":\"%s\",\"seconds\":%.4f,"
            "\"sha256\":\"%s\",\"words\":%d,\"iterations\":%lld}",
            id.c_str(), NAME.c_str(), dt, sha256::hex(h, 32).c_str(), words, n);
        r.cmd({"SET", "result:" + id, js});
        r.cmd({"RPUSH", "done", id});
        printf("[%s] задача %s выполнена за %.3f с\n", NAME.c_str(), id.c_str(), dt);
        fflush(stdout);
    }
    r.cmd({"SREM", "workers", NAME});   // уведомили брокер о недоступности
    printf("[%s] штатное завершение\n", NAME.c_str());
    return 0;
}
