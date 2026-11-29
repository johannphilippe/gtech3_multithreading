// Test de SpmcQueue : 1 producteur, C consommateurs.
// Chaque valeur 0..N-1 doit être reçue exactement une fois.
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

#include "bench.hpp"
#include "spmc_queue.hpp"

int main()
{
    constexpr int N = 2'000'000;
    const int C = static_cast<int>(std::max(2u, std::thread::hardware_concurrency()) - 1);
    std::vector<std::atomic<unsigned char>> seen(N);
    std::atomic<int> received{0};

    bench("SpmcQueue 1 producteur", [&] {
        for (auto& s : seen) s.store(0, std::memory_order_relaxed);
        received = 0;
        SpmcQueue<int> q(4096);
        std::vector<std::jthread> consumers;
        for (int c = 0; c < C; ++c)
            consumers.emplace_back([&] {
                while (received.load(std::memory_order_relaxed) < N)
                {
                    if (auto v = q.pop())
                    {
                        seen[*v].fetch_add(1, std::memory_order_relaxed);
                        received.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            });
        for (int i = 0; i < N; ++i)
            while (!q.push(i)) {}
    }, 1);

    int errors = 0;
    for (auto& s : seen)
        errors += s.load() != 1;
    std::printf("%d consommateurs, %d valeurs, erreurs : %d -> %s\n", C, N, errors, errors ? "ERREUR" : "OK");
    return errors ? 1 : 0;
}
