// Protéger une donnée partagée avec un mutex, et mesurer le prix de la contention.
//   1. std::mutex + std::lock_guard autour de chaque incrément (contention maximale)
//   2. chaque thread accumule localement, puis UN seul verrou à la fin
//   3. std::atomic::fetch_add
// Morale : le meilleur verrou est celui qu'on ne prend pas.
#include <atomic>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

#include "bench.hpp"

constexpr int N = 2'000'000;

template <typename F>
void run_threads(int count, F f)
{
    std::vector<std::jthread> threads;
    for (int i = 0; i < count; ++i)
        threads.emplace_back(f);
}

int main()
{
    const int T = static_cast<int>(std::max(2u, std::thread::hardware_concurrency()));
    std::printf("%d threads, %d increments chacun\n", T, N);

    long long counter = 0;
    std::mutex m;

    bench("mutex a chaque increment", [&] {
        counter = 0;
        run_threads(T, [&] {
            for (int i = 0; i < N; ++i)
            {
                std::lock_guard lock(m); // lock() ici, unlock() à la fin du scope (RAII)
                ++counter;
            }
        });
    }, 1);
    std::printf("  -> %lld\n", counter);

    std::atomic<long long> acounter{0};
    bench("atomic fetch_add a chaque increment", [&] {
        acounter = 0;
        run_threads(T, [&] {
            for (int i = 0; i < N; ++i)
                acounter.fetch_add(1, std::memory_order_relaxed);
        });
    }, 1);
    std::printf("  -> %lld\n", acounter.load());

    bench("accumulation locale + 1 verrou", [&] {
        counter = 0;
        run_threads(T, [&] {
            long long local = 0;
            for (int i = 0; i < N; ++i)
                ++local;
            std::lock_guard lock(m);
            counter += local;
        });
    }, 1);
    std::printf("  -> %lld\n", counter);
}
