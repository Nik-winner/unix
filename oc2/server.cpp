#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

using namespace std;


static volatile sig_atomic_t g_sighup = 0;
static volatile sig_atomic_t g_stop   = 0;

static void on_signal(int signo)
{
    if (signo == SIGHUP)
        g_sighup = 1;
    else if (signo == SIGINT || signo == SIGTERM)
        g_stop = 1;
}

[[noreturn]] static void fail(const char* what)
{
    throw system_error(errno, generic_category(), what);
}

static void report_error(const char* what, int err)
{
    cerr << "[Ошибка] " << what << ": "
              << generic_category().message(err) << "\n";
}

static void set_nonblock(int fd)
{
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags == -1) fail("fcntl(F_GETFL)");
    if (::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) fail("fcntl(F_SETFL)");
}


class Socket {
public:
    Socket() = default;
    explicit Socket(int fd) : fd_(fd) {}
    ~Socket() { reset(); }

    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    Socket(Socket&& other) noexcept : fd_(exchange(other.fd_, -1)) {}
    Socket& operator=(Socket&& other) noexcept
    {
        if (this != &other) {
            reset();
            fd_ = exchange(other.fd_, -1);
        }
        return *this;
    }

    int  get()   const { return fd_; }
    bool valid() const { return fd_ != -1; }

    void reset()
    {
        if (fd_ != -1) {
            ::close(fd_);
            fd_ = -1;
        }
    }

private:
    int fd_ = -1;
};

class HandlerGuard {
public:
    HandlerGuard(int signo, void (*handler)(int)) : signo_(signo)
    {
        struct sigaction sa{};
        sa.sa_handler = handler;
        ::sigemptyset(&sa.sa_mask);
        sa.sa_flags = 0;                
        if (::sigaction(signo_, &sa, &old_) == -1) fail("sigaction");
        installed_ = true;
    }
    ~HandlerGuard()
    {
        if (installed_) ::sigaction(signo_, &old_, nullptr);
    }
    HandlerGuard(const HandlerGuard&) = delete;
    HandlerGuard& operator=(const HandlerGuard&) = delete;

private:
    int signo_;
    struct sigaction old_{};
    bool installed_ = false;
};

class SignalGuard {
public:
    SignalGuard()
    {
        sigset_t block;
        ::sigemptyset(&block);
        ::sigaddset(&block, SIGHUP);
        ::sigaddset(&block, SIGINT);
        ::sigaddset(&block, SIGTERM);
        if (::sigprocmask(SIG_BLOCK, &block, &original_) == -1)
            fail("sigprocmask(SIG_BLOCK)");
        masked_ = true;

        wait_ = original_;
        ::sigdelset(&wait_, SIGHUP);
        ::sigdelset(&wait_, SIGINT);
        ::sigdelset(&wait_, SIGTERM);
    }
    ~SignalGuard()
    {
        if (masked_) ::sigprocmask(SIG_SETMASK, &original_, nullptr);
    }
    SignalGuard(const SignalGuard&) = delete;
    SignalGuard& operator=(const SignalGuard&) = delete;

    const sigset_t& wait_mask() const { return wait_; }

private:
    sigset_t original_{};
    sigset_t wait_{};
    bool masked_ = false;
};

static Socket make_server(uint16_t port)
{
    Socket server(::socket(AF_INET, SOCK_STREAM, 0));
    if (!server.valid()) fail("socket");

    const int yes = 1;
    if (::setsockopt(server.get(), SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) == -1)
        fail("setsockopt(SO_REUSEADDR)");

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons(port);

    if (::bind(server.get(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == -1)
        fail("bind");
    if (::listen(server.get(), 16) == -1)
        fail("listen");

    set_nonblock(server.get());
    return server;
}


static bool process_signals()
{
    if (g_sighup) {
        g_sighup = 0;
        cout << "[Сигнал] Получен SIGHUP\n";
    }
    return g_stop != 0;
}

static void handle_accept(const Socket& server, Socket& client)
{
    const int fd = ::accept(server.get(), nullptr, nullptr);
    if (fd == -1) {
        const int e = errno;
        if (e == EAGAIN || e == EWOULDBLOCK || e == ECONNABORTED || e == EINTR)
            return;
        report_error("accept", e);
        return;
    }

    Socket incoming(fd);                 

    if (client.valid()) {
        cout << "[Сеть] Новое соединение (fd=" << incoming.get()
                  << ") закрыто: клиент уже подключён\n";
        return;
    }

    set_nonblock(incoming.get());
    client = move(incoming);
    cout << "[Сеть] Новое соединение принято (fd=" << client.get() << ")\n";
}

static void handle_recv(Socket& client)
{
    char buffer[4096];
    const ssize_t n = ::recv(client.get(), buffer, sizeof(buffer), 0);

    if (n > 0) {
        cout << "[Сеть] Получено " << n << " байт\n";
        return;
    }
    if (n == 0) {
        cout << "[Сеть] Клиент закрыл соединение (fd=" << client.get() << ")\n";
        client.reset();
        return;
    }

    const int e = errno;
    if (e == EAGAIN || e == EWOULDBLOCK || e == EINTR)
        return;                       
    report_error("recv", e);
    client.reset();
}


static void run_event_loop(const Socket& server, Socket& client,
                           const sigset_t& wait_mask)
{
    cout << "[Сервер] Ожидание событий: подключения, данные, SIGHUP\n";

    for (;;) {
        if (process_signals()) break;

        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(server.get(), &readfds);
        int nfds = server.get() + 1;
        if (client.valid()) {
            FD_SET(client.get(), &readfds);
            if (client.get() >= nfds) nfds = client.get() + 1;
        }

        const int ready = ::pselect(nfds, &readfds, nullptr, nullptr, nullptr, &wait_mask);
        const int saved_errno = errno;

        if (process_signals()) break;

        if (ready == -1) {
            if (saved_errno == EINTR) continue;
            throw system_error(saved_errno, generic_category(), "pselect");
        }

        const bool server_ready = FD_ISSET(server.get(), &readfds) != 0;
        const bool client_ready = client.valid() && FD_ISSET(client.get(), &readfds) != 0;

        if (server_ready) handle_accept(server, client);
        if (client_ready) handle_recv(client);
    }
}

int main(int argc, char* argv[])
{
    cout << unitbuf;

    try {
        uint16_t port = 8080;
        if (argc > 1) {
            const int p = stoi(argv[1]);
            if (p < 1 || p > 65535)
                throw runtime_error("порт должен быть в диапазоне 1..65535");
            port = static_cast<uint16_t>(p);
        }

        HandlerGuard h_hup(SIGHUP,  on_signal);
        HandlerGuard h_int(SIGINT,  on_signal);
        HandlerGuard h_term(SIGTERM, on_signal);
        HandlerGuard h_pipe(SIGPIPE, SIG_IGN);
        SignalGuard  signals;

        Socket server = make_server(port);
        Socket client;

        cout << "[Сервер] Порт " << port << ", PID " << ::getpid() << "\n";
        cout << "[Сервер] SIGHUP — уведомление, SIGINT/SIGTERM — завершение\n";

        run_event_loop(server, client, signals.wait_mask());

        cout << "[Сервер] Завершение: дескрипторы закрыты, маска восстановлена\n";
    } catch (const exception& e) {
        cerr << "[Фатальная ошибка] " << e.what() << "\n";
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}