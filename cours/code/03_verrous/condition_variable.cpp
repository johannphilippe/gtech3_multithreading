// std::condition_variable : dormir jusqu'à ce qu'une condition soit vraie.
// Les trois règles :
//   1. on modifie l'état partagé SOUS le mutex (même si c'est un simple bool) ;
//   2. on attend TOUJOURS avec un prédicat (réveils intempestifs + notifications perdues) ;
//   3. notify_one / notify_all peuvent être appelés après avoir relâché le verrou.
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>

using namespace std::chrono_literals;

std::mutex m;
std::condition_variable cv;
bool data_ready = false; // l'état partagé : c'est LUI qui compte, pas la notification
int payload = 0;

int main()
{
    std::jthread consumer([] {
        std::unique_lock lock(m); // unique_lock : wait() doit pouvoir déverrouiller/reverrouiller
        // Équivaut à : while (!data_ready) cv.wait(lock);
        cv.wait(lock, [] { return data_ready; });
        std::printf("[consumer] payload = %d\n", payload);
    });

    std::this_thread::sleep_for(20ms); // simule un calcul
    {
        std::lock_guard lock(m);
        payload = 1234;
        data_ready = true;
    }
    cv.notify_one();

    // Variante avec timeout : wait_for renvoie la valeur du prédicat
    std::unique_lock lock(m);
    bool ok = cv.wait_for(lock, 10ms, [] { return payload == 0; });
    std::printf("[main] wait_for -> %s\n", ok ? "predicat vrai" : "timeout");
}
