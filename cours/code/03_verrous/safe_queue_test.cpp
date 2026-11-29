// Test de SafeQueue : P producteurs, C consommateurs.
// Vérifie que chaque élément est consommé exactement une fois.
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

#include "safe_queue.hpp"

int main()
{
    constexpr int P = 4, C = 4, PER_PRODUCER = 100'000;
    SafeQueue<int> q;
    std::atomic<long long> sum{0};
    std::atomic<int> count{0};

    {
        std::vector<std::jthread> consumers;
        for (int c = 0; c < C; ++c)
            consumers.emplace_back([&] {
                while (auto v = q.wait_pop())
                {
                    sum.fetch_add(*v, std::memory_order_relaxed);
                    count.fetch_add(1, std::memory_order_relaxed);
                }
            });

        {
            std::vector<std::jthread> producers;
            for (int p = 0; p < P; ++p)
                producers.emplace_back([&, p] {
                    for (int i = 0; i < PER_PRODUCER; ++i)
                        q.push(p * PER_PRODUCER + i);
                });
        } // join des producteurs
        q.close(); // les consommateurs vident la file puis sortent
    }

    const long long n = static_cast<long long>(P) * PER_PRODUCER;
    const long long expected = n * (n - 1) / 2;
    std::printf("elements : %d / %lld\n", count.load(), n);
    std::printf("somme    : %lld / %lld -> %s\n", sum.load(), expected, sum.load() == expected ? "OK" : "ERREUR");
    return sum.load() == expected ? 0 : 1;
}
