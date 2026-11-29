// Publication d'une donnée avec acquire / release ("message passing").
//
// Le producteur écrit une donnée ORDINAIRE (non atomique), puis lève un drapeau
// atomique avec memory_order_release. Le consommateur lit le drapeau avec
// memory_order_acquire : s'il voit `true`, il est GARANTI de voir la donnée.
//   store(release)  "synchronizes-with"  load(acquire) qui lit cette valeur
//   => tout ce qui précède le store "happens-before" tout ce qui suit le load.
//
// Avec memory_order_relaxed sur le drapeau, cette garantie disparaît :
// c'est une data race sur `payload` (ThreadSanitizer la signale).
#include <atomic>
#include <cassert>
#include <cstdio>
#include <string>
#include <thread>

struct Message
{
    int id;
    std::string text;
};

Message payload;                 // donnée ordinaire
std::atomic<bool> ready{false};  // drapeau de publication

int main()
{
    std::jthread producer([] {
        payload.id = 7;
        payload.text = "hello from producer";
        ready.store(true, std::memory_order_release); // "publie" tout ce qui précède
    });

    std::jthread consumer([] {
        while (!ready.load(std::memory_order_acquire))
            ; // spin (ou ready.wait(false) en C++20 pour dormir)
        assert(payload.id == 7);
        std::printf("[consumer] %d : %s\n", payload.id, payload.text.c_str());
    });
}
