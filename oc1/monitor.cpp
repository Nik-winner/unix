#include <chrono>
#include <condition_variable>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

using namespace std;

class Event {
public:
    Event(int id, string payload): id_(id), payload_(move(payload)) {}

    Event(const Event&) = delete;
    Event& operator=(const Event&) = delete;

    int id() const { return id_; }
    const string& payload() const { return payload_; }

private:
    int id_;
    string payload_;
    mutex internal_;
};

class Monitor {
public:
    void provide(unique_ptr<Event> event) {
        unique_lock<mutex> lock(mutex_);
        cv_.wait(lock, [this] { return !ready_; });

        data_ = move(event);
        ready_ = true;
        cout << "[Поставщик] Событие #" << data_->id()
                  << " отправлено\n";
        cv_.notify_one();
    }

    unique_ptr<Event> consume() {
        unique_lock<mutex> lock(mutex_);
        cv_.wait(lock, [this] { return ready_ || stopping_; });

        if (!ready_)
            return nullptr;

        unique_ptr<Event> event = move(data_);
        ready_ = false;
        cout << "[Потребитель] Событие #" << event->id()
                  << " получено и обработано\n";
        cv_.notify_one();
        return event;
    }

    void stop() {
        lock_guard<mutex> lock(mutex_);
        stopping_ = true;
        cv_.notify_all();
    }

private:
    mutex mutex_;
    condition_variable cv_;
    bool ready_ = false;
    bool stopping_ = false;
    unique_ptr<Event> data_;
};

void producer(Monitor& mon, int total_events) {
    for (int i = 1; i <= total_events; ++i) {
        auto event = make_unique<Event>(
            i, "payload #" + to_string(i));
        mon.provide(move(event));

        this_thread::sleep_for(chrono::seconds(1));
    }
    mon.stop();
}

void consumer(Monitor& mon) {
    while (unique_ptr<Event> event = mon.consume()) {
        (void)event;
    }
}

int main() {
    Monitor mon;

    thread cons(consumer, ref(mon));
    thread prod(producer, ref(mon), 5);

    prod.join();
    cons.join();

    cout << "\n[Система] Работа монитора завершена.\n";
    return 0;
}