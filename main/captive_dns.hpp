#pragma once

#include <atomic>

// Captive-portal DNS for the setup access point: answers every A query with
// the access point's own address, so a phone that joins it opens the Web App
// in its captive-portal sheet.
class CaptiveDns {
public:
    void start();
    void stop();

private:
    static void task(void* arg);
    void serve();

    std::atomic<bool> running_{false};
    std::atomic<bool> taskAlive_{false};
};
