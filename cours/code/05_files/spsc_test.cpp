// Test + benchmark : SpscQueue (lock-free) contre SafeQueue (mutex).
// Un producteur envoie N entiers consécutifs, un consommateur vérifie l'ordre.
#include <cstdio>
#include <thread>

#include "../03_verrous/safe_queue.hpp"
#include "bench.hpp"
#include "spsc_queue.hpp"

constexpr long long N = 10'000'000;

int main()
{
    bool ok = true;

    bench("SpscQueue (lock-free, 1024 cases)", [&] {
        SpscQueue<long long> q(1024);
        std::jthread producer([&] {
            for (long long i = 0; i < N; ++i)
                while (!q.push(i)) {} // pleine : on réessaie (spin)
        });
        for (long long expected = 0; expected < N;)
        {
            if (auto v = q.pop())
            {
                if (*v != expected)
                    ok = false;
                ++expected;
            }
        }
    }, 3);

    bench("SafeQueue (mutex + condition_variable)", [&] {
        SafeQueue<long long> q;
        std::jthread producer([&] {
            for (long long i = 0; i < N; ++i)
                q.push(i);
        });
        for (long long expected = 0; expected < N; ++expected)
        {
            auto v = q.wait_pop();
            if (!v || *v != expected)
                ok = false;
        }
    }, 3);

    std::printf("ordre FIFO respecte : %s\n", ok ? "OK" : "ERREUR");
    return ok ? 0 : 1;
}
