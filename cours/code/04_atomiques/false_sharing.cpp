// False sharing : deux threads écrivent dans des variables DIFFÉRENTES...
// mais situées sur la même cache line (64 octets). Le protocole de cohérence
// (MESI) fait alors "ping-pong" la ligne entre les cœurs.
#include <atomic>
#include <cstdio>
#include <new>
#include <thread>
#include <vector>

#include "bench.hpp"

// std::hardware_destructive_interference_size (C++17) vaut 64 sur x86-64,
// mais n'est pas fourni par toutes les versions de GCC/Clang : on fixe 64.
constexpr size_t CACHE_LINE = 64;

struct Packed
{
    std::atomic<long long> value{0}; // 8 octets : 8 compteurs par cache line
};

struct alignas(CACHE_LINE) Padded
{
    std::atomic<long long> value{0}; // chaque compteur a sa propre cache line
};

static_assert(sizeof(Padded) == CACHE_LINE);

template <typename Counter>
void run(const char* name, int threads)
{
    std::vector<Counter> counters(threads);
    bench(name, [&] {
        std::vector<std::jthread> pool;
        for (int t = 0; t < threads; ++t)
            pool.emplace_back([&counters, t] {
                for (int i = 0; i < 20'000'000; ++i)
                    counters[t].value.fetch_add(1, std::memory_order_relaxed);
            });
    }, 1);
}

int main()
{
    const int T = static_cast<int>(std::min(8u, std::max(2u, std::thread::hardware_concurrency())));
    std::printf("%d threads, chacun incremente SON propre compteur\n", T);
    run<Packed>("compteurs contigus (false sharing)", T);
    run<Padded>("compteurs alignes sur 64 octets", T);
}
