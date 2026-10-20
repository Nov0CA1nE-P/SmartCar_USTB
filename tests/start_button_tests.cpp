#include <atomic>
#include <cstdlib>
#include <iostream>
#include <thread>
#include "start_button.h"

static void require(bool value, const char *message)
{
    if(!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}

static void queue(StartButtonController &button, uint64_t t)
{
    button.Update(1, t);
    button.Update(1, t + 30);
    button.Update(0, t + 40);
    require(button.Update(0, t + 70) == StartButtonEvent::Queued,
            "released then debounced press queues one start");
    require(button.IsPending() && !button.IsRunning(), "countdown remains stopped");
}

int main()
{
    require(DecodeStartButtonRead(0, 1) == 1 && DecodeStartButtonRead(0, 0) == 0,
            "ZF zero-return driver still supplies valid key levels");
    require(DecodeStartButtonRead(1, '1') == 1 && DecodeStartButtonRead(1, '0') == 0,
            "ordinary one-byte ASCII reads are accepted");
    require(DecodeStartButtonRead(0, 255) == -1 && DecodeStartButtonRead(-1, 0) == -1 &&
            DecodeStartButtonRead(1, 9) == -1,
            "EOF without data, read errors and invalid bytes cannot look pressed");
    {
        StartButtonController b;
        b.Update(0, 0); b.Update(0, 30); b.Update(0, 5000);
        require(!b.IsPending() && !b.IsRunning(), "held key at boot never starts");
        queue(b, 6000);
        require(b.Update(0, 8069) == StartButtonEvent::None && !b.IsRunning(),
                "start cannot happen before two seconds");
        require(b.Update(0, 8070) == StartButtonEvent::Started && b.IsRunning(),
                "single press starts at two seconds");
        require(b.Update(0, 12000) == StartButtonEvent::None, "held key does not repeat");
        b.SetRunning(false);
        b.Update(0, 12010); b.Update(0, 12040); b.Update(0, 16000);
        require(!b.IsRunning() && !b.IsPending(), "STOP with key held never restarts");
        queue(b, 17000);
        b.Update(0, 19070);
        require(b.IsRunning(), "fresh release and press works after STOP");
    }
    {
        StartButtonController b;
        b.Update(1, 0); b.Update(1, 30);
        b.Update(0, 40); b.Update(1, 49); b.Update(0, 55); b.Update(1, 60);
        b.Update(1, 90);
        require(!b.IsPending(), "short contact bounce cannot arm start");
        b.Update(0, 100);
        require(b.Update(0, 130) == StartButtonEvent::Queued, "stable press survives bounce");
        b.SetRunning(false);
        b.Update(0, 2130);
        require(!b.IsPending() && !b.IsRunning(), "STOP cancels countdown");
    }
    {
        StartButtonController b;
        queue(b, 0);
        b.SetRunning(true);
        require(b.IsRunning() && !b.IsPending(), "web START is immediate and cancels countdown");
        b.SetRunning(false);
        b.Update(0, 3000);
        require(!b.IsRunning(), "old countdown cannot restart after web START then STOP");
        b.SetRunning(true);
        b.Update(1, 4000); b.Update(1, 4030); b.Update(0, 4040); b.Update(0, 4070);
        require(b.IsRunning() && !b.IsPending(), "key press while running is ignored");
    }
    {
        StartButtonController b;
        b.Update(-1, 0); b.Update(-1, 5000);
        require(!b.IsRunning() && !b.IsPending(), "read error at boot cannot start");
        queue(b, 6000);
        require(b.Update(-1, 6100) == StartButtonEvent::Cancelled, "read error cancels pending key start");
        b.Update(0, 9000); b.Update(0, 9030);
        require(!b.IsRunning(), "read recovery with held key cannot start");
        queue(b, 10000);
        b.Update(0, 12070);
        require(b.IsRunning(), "fresh press works after read recovery");
        b.Update(-1, 13000);
        require(b.IsRunning(), "key read error does not introduce a new driving fault mode");
    }
    // This targets the old check-then-start race: regardless of scheduling,
    // STOP either invalidates the delayed CAS or follows it and stops the car.
    for(int i = 0; i < 1000; ++i) {
        StartButtonController b;
        queue(b, 0);
        std::atomic<int> ready{0};
        std::atomic<bool> go{false};
        std::thread key([&] {
            ready.fetch_add(1);
            while(!go.load()) std::this_thread::yield();
            b.Update(0, 2070);
        });
        std::thread stop([&] {
            ready.fetch_add(1);
            while(!go.load()) std::this_thread::yield();
            b.SetRunning(false);
        });
        while(ready.load() != 2) std::this_thread::yield();
        go.store(true);
        key.join(); stop.join();
        require(!b.IsRunning() && !b.IsPending(), "STOP wins racing countdown expiration");
        b.Update(0, 2100); b.Update(0, 5000);
        require(!b.IsRunning(), "racing STOP leaves no delayed restart");
    }
    std::cout << "PASS: delay, debounce, boot-held key, STOP cancellation, web START, "
                 "read failures, running-key ignore, and 1000 expiration/STOP races\n";
}
