#pragma once
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

inline std::atomic<bool>& stop_flag() { static std::atomic<bool> f{false}; return f; }
inline void install_stop_handler() {
    struct sigaction sa{};
    sa.sa_handler = [](int) { stop_flag() = true; };
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
}

inline int connect_tcp(const std::string& host, int port) {
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    std::string ps = std::to_string(port);
    if (getaddrinfo(host.c_str(), ps.c_str(), &hints, &res) != 0) return -1;
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0 && connect(fd, res->ai_addr, res->ai_addrlen) != 0) { close(fd); fd = -1; }
    freeaddrinfo(res);
    return fd;
}
inline bool send_all(int fd, const std::string& s) {
    size_t off = 0;
    while (off < s.size()) {
        ssize_t n = send(fd, s.data() + off, s.size() - off, 0);
        if (n <= 0) return false;
        off += (size_t)n;
    }
    return true;
}
inline std::string hostname() { char b[256] = {0}; gethostname(b, sizeof b - 1); return b; }
inline std::string random_hex(int n) {
    FILE* f = fopen("/dev/urandom", "rb");
    std::string out;
    for (int i = 0; i < n; ++i) {
        unsigned char b = 0;
        if (f && fread(&b, 1, 1, f) != 1) b = (unsigned char)rand();
        out += "0123456789abcdef"[b >> 4];
        out += "0123456789abcdef"[b & 15];
    }
    if (f) fclose(f);
    return out;
}

namespace sha256 {
static const uint32_t K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
struct Ctx { uint32_t h[8]; uint64_t len; unsigned char buf[64]; size_t n; };
inline uint32_t rotr(uint32_t x, int k) { return (x >> k) | (x << (32 - k)); }
inline void block(Ctx& c, const unsigned char* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
        w[i] = (uint32_t)p[i*4] << 24 | (uint32_t)p[i*4+1] << 16 | (uint32_t)p[i*4+2] << 8 | p[i*4+3];
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = rotr(w[i-15],7) ^ rotr(w[i-15],18) ^ (w[i-15] >> 3);
        uint32_t s1 = rotr(w[i-2],17) ^ rotr(w[i-2],19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a=c.h[0],b=c.h[1],d=c.h[2],e=c.h[3],f=c.h[4],g=c.h[5],h=c.h[6],i2=c.h[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t S1 = rotr(f,6) ^ rotr(f,11) ^ rotr(f,25);
        uint32_t ch = (f & g) ^ (~f & h);
        uint32_t t1 = i2 + S1 + ch + K[i] + w[i];
        uint32_t S0 = rotr(a,2) ^ rotr(a,13) ^ rotr(a,22);
        uint32_t maj = (a & b) ^ (a & d) ^ (b & d);
        uint32_t t2 = S0 + maj;
        i2 = h; h = g; g = f; f = e + t1; e = d; d = b; b = a; a = t1 + t2;
    }
    c.h[0]+=a; c.h[1]+=b; c.h[2]+=d; c.h[3]+=e; c.h[4]+=f; c.h[5]+=g; c.h[6]+=h; c.h[7]+=i2;
}
inline void init(Ctx& c) {
    c.h[0]=0x6a09e667; c.h[1]=0xbb67ae85; c.h[2]=0x3c6ef372; c.h[3]=0xa54ff53a;
    c.h[4]=0x510e527f; c.h[5]=0x9b05688c; c.h[6]=0x1f83d9ab; c.h[7]=0x5be0cd19;
    c.len = 0; c.n = 0;
}
inline void update(Ctx& c, const void* data, size_t sz) {
    const unsigned char* p = (const unsigned char*)data;
    c.len += sz;
    while (sz) {
        size_t k = 64 - c.n; if (k > sz) k = sz;
        memcpy(c.buf + c.n, p, k); c.n += k; p += k; sz -= k;
        if (c.n == 64) { block(c, c.buf); c.n = 0; }
    }
}
inline void finish_raw(Ctx& c, unsigned char out[32]) {
    uint64_t bits = c.len * 8;
    unsigned char p = 0x80, z = 0;
    update(c, &p, 1);
    while (c.n != 56) update(c, &z, 1);
    unsigned char lb[8];
    for (int i = 0; i < 8; ++i) lb[i] = (unsigned char)(bits >> (56 - 8 * i));
    update(c, lb, 8);
    for (int i = 0; i < 8; ++i)
        for (int j = 3; j >= 0; --j) out[i*4 + (3 - j)] = (unsigned char)(c.h[i] >> (8 * j));
}
inline void raw(const void* d, size_t n, unsigned char out[32]) {
    Ctx c; init(c); update(c, d, n); finish_raw(c, out);
}
inline std::string hex(const unsigned char* d, size_t n) {
    std::string s;
    for (size_t i = 0; i < n; ++i) {
        s += "0123456789abcdef"[d[i] >> 4];
        s += "0123456789abcdef"[d[i] & 15];
    }
    return s;
}
}

struct Reply {
    enum Type { STR, ERR, INT, BULK, ARR, NIL } type = STR;
    long long num = 0;
    std::string str;
    std::vector<Reply> arr;
};

class Redis {
public:
    Redis(const std::string& host, int port = 6379, int retries = 30) {
        for (int i = 0; i < retries; ++i) {
            fd_ = connect_tcp(host, port);
            if (fd_ >= 0) return;
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        throw std::runtime_error("не удалось подключиться к redis " + host);
    }
    ~Redis() { if (fd_ >= 0) close(fd_); }
    Reply cmd(const std::vector<std::string>& a) {
        std::lock_guard<std::mutex> lk(mu_);
        std::string out = "*" + std::to_string(a.size()) + "\r\n";
        for (auto& x : a) out += "$" + std::to_string(x.size()) + "\r\n" + x + "\r\n";
        if (!send_all(fd_, out)) throw std::runtime_error("redis: ошибка записи");
        return reply();
    }
private:
    int fd_ = -1;
    std::mutex mu_;
    std::string rd_;
    size_t rpos_ = 0;
    int getch() {
        if (rpos_ >= rd_.size()) {
            char b[4096];
            ssize_t n = recv(fd_, b, sizeof b, 0);
            if (n <= 0) throw std::runtime_error("redis: ошибка чтения");
            rd_.assign(b, (size_t)n); rpos_ = 0;
        }
        return (unsigned char)rd_[rpos_++];
    }
    std::string line() {
        std::string s;
        for (;;) { int c = getch(); if (c == '\n') break; if (c != '\r') s += (char)c; }
        return s;
    }
    Reply reply() {
        std::string l = line();
        if (l.empty()) throw std::runtime_error("redis: пустой ответ");
        Reply r;
        char t = l[0];
        std::string rest = l.substr(1);
        if (t == '+') { r.type = Reply::STR; r.str = rest; }
        else if (t == '-') { r.type = Reply::ERR; r.str = rest; }
        else if (t == ':') { r.type = Reply::INT; r.num = atoll(rest.c_str()); }
        else if (t == '$') {
            long long n = atoll(rest.c_str());
            if (n < 0) { r.type = Reply::NIL; return r; }
            r.type = Reply::BULK;
            r.str.resize((size_t)n);
            for (long long i = 0; i < n; ++i) r.str[(size_t)i] = (char)getch();
            getch(); getch();
        } else if (t == '*') {
            long long n = atoll(rest.c_str());
            if (n < 0) { r.type = Reply::NIL; return r; }
            r.type = Reply::ARR;
            for (long long i = 0; i < n; ++i) r.arr.push_back(reply());
        } else throw std::runtime_error("redis: неизвестный ответ");
        return r;
    }
};

struct HttpRequest { std::string method, path, query, body; };
struct HttpResponse { int code = 200; std::string body; };

class HttpServer {
public:
    using Handler = std::function<HttpResponse(const HttpRequest&)>;
    HttpServer(int port, Handler h) : port_(port), h_(std::move(h)) {}
    void run() {
        lfd_ = socket(AF_INET, SOCK_STREAM, 0);
        int on = 1;
        setsockopt(lfd_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = INADDR_ANY;
        a.sin_port = htons((uint16_t)port_);
        if (bind(lfd_, (sockaddr*)&a, sizeof a) != 0 || listen(lfd_, 64) != 0)
            throw std::runtime_error("не могу слушать порт " + std::to_string(port_));
        while (!stop_) {
            int c = accept(lfd_, nullptr, nullptr);
            if (c < 0) { if (stop_ || errno == EINTR) continue; break; }
            std::thread([this, c] { ++busy_; serve(c); --busy_; }).detach();
        }
    }
    void stop() { stop_ = true; if (lfd_ >= 0) ::shutdown(lfd_, SHUT_RDWR); }
    void wait_idle(int sec) {
        for (int i = 0; i < sec * 10 && busy_ > 0; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
private:
    int port_, lfd_ = -1;
    Handler h_;
    std::atomic<bool> stop_{false};
    std::atomic<int> busy_{0};
    void serve(int c) {
        std::string buf;
        char tmp[4096];
        size_t hend = std::string::npos;
        while (hend == std::string::npos) {
            ssize_t n = recv(c, tmp, sizeof tmp, 0);
            if (n <= 0) { close(c); return; }
            buf.append(tmp, (size_t)n);
            hend = buf.find("\r\n\r\n");
            if (buf.size() > 1048576) { close(c); return; }
        }
        size_t l1 = buf.find("\r\n");
        std::string rl = buf.substr(0, l1);
        size_t s1 = rl.find(' '), s2 = rl.find(' ', s1 + 1);
        HttpRequest q;
        q.method = rl.substr(0, s1);
        std::string target = rl.substr(s1 + 1, s2 - s1 - 1);
        size_t qq = target.find('?');
        if (qq == std::string::npos) q.path = target;
        else { q.path = target.substr(0, qq); q.query = target.substr(qq + 1); }
        size_t cl = 0;
        std::string hs = buf.substr(l1 + 2, hend - l1 - 2), low = hs;
        for (auto& ch : low) ch = (char)tolower(ch);
        size_t hp = low.find("content-length:");
        if (hp != std::string::npos) cl = (size_t)atol(low.c_str() + hp + 15);
        std::string body = buf.substr(hend + 4);
        while (body.size() < cl) {
            ssize_t n = recv(c, tmp, sizeof tmp, 0);
            if (n <= 0) break;
            body.append(tmp, (size_t)n);
        }
        q.body = body.substr(0, cl);
        HttpResponse rs = h_(q);
        const char* reason = rs.code == 202 ? "Accepted"
                           : rs.code == 404 ? "Not Found" : "OK";
        std::string out = "HTTP/1.1 " + std::to_string(rs.code) + " " + reason +
            "\r\nContent-Type: application/json\r\nContent-Length: " +
            std::to_string(rs.body.size()) + "\r\nConnection: close\r\n\r\n" + rs.body;
        send_all(c, out);
        close(c);
    }
};

struct HttpReply { int code = 0; std::string body; };
inline HttpReply http_request(const std::string& host, int port,
                              const std::string& method, const std::string& target,
                              const std::string& body) {
    HttpReply res;
    int fd = connect_tcp(host, port);
    if (fd < 0) return res;
    std::string req = method + " " + target + " HTTP/1.1\r\nHost: " + host +
        "\r\nConnection: close\r\nContent-Length: " + std::to_string(body.size()) +
        "\r\n\r\n" + body;
    if (!send_all(fd, req)) { close(fd); return res; }
    std::string all;
    char tmp[4096];
    for (;;) {
        ssize_t n = recv(fd, tmp, sizeof tmp, 0);
        if (n <= 0) break;
        all.append(tmp, (size_t)n);
    }
    close(fd);
    res.code = atoi(all.substr(all.find(' ') + 1).c_str());
    size_t p = all.find("\r\n\r\n");
    if (p != std::string::npos) res.body = all.substr(p + 4);
    return res;
}
