// Trois spinlocks, du plus naïf au plus raisonnable, comparés à std::mutex.
//   1. TAS  (test-and-set)        : exchange en boucle -> la cache line fait du ping-pong
//   2. TTAS (test-and-test-and-set) + pause : on lit (cache partagé) avant d'écrire
//   3. TTAS + atomic::wait (C++20) : on finit par dormir au lieu de brûler le CPU
#include <atomic>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

#include "bench.hpp"

#if defined(_MSC_VER)
#include <intrin.h>
inline void cpu_relax() { _mm_pause(); }
#elif defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
inline void cpu_relax() { _mm_pause(); }
#elif defined(__aarch64__)
inline void cpu_relax() { asm volatile("yield"); }
#else
inline void cpu_relax() {}
#endif

class TasSpinlock
{
    std::atomic<bool> locked_{false};

public:
    void lock()
    {
        while (locked_.exchange(true, std::memory_order_acquire)) {} // écrit à chaque tour !
    }
    void unlock() { locked_.store(false, std::memory_order_release); }
};

class TtasSpinlock
{
    std::atomic<bool> locked_{false};

public:
    void lock()
    {
        for (;;)
        {
            if (!locked_.exchange(true, std::memory_order_acquire))
                return;
            while (locked_.load(std::memory_order_relaxed)) // lecture seule : reste dans le cache local
                cpu_relax();                                 // indique au cœur qu'on attend (SMT, énergie)
        }
    }
    bool try_lock()
    {
        return !locked_.load(std::memory_order_relaxed) && !locked_.exchange(true, std::memory_order_acquire);
    }
    void unlock() { locked_.store(false, std::memory_order_release); }
};

class HybridSpinlock
{
    std::atomic<bool> locked_{false};

public:
    void lock()
    {
        for (int spins = 0;; ++spins)
        {
            if (!locked_.exchange(true, std::memory_order_acquire))
                return;
            if (spins < 64)
                cpu_relax();
            else
                locked_.wait(true, std::memory_order_relaxed); // dort tant que la valeur vaut true
        }
    }
    void unlock()
    {
        locked_.store(false, std::memory_order_release);
        locked_.notify_one(); // un vrai verrou éviterait cet appel s'il n'y a aucun dormeur
    }
};

template <typename Lock>
void contend(const char* name, int threads, int iterations)
{
    Lock lock;
    long long counter = 0;
    bench(name, [&] {
        counter = 0;
        std::vector<std::jthread> pool;
        for (int t = 0; t < threads; ++t)
            pool.emplace_back([&] {
                for (int i = 0; i < iterations; ++i)
                {
                    std::lock_guard g(lock);
                    ++counter;
                }
            });
    }, 1);
    if (counter != static_cast<long long>(threads) * iterations)
        std::printf("  ERREUR : %lld\n", counter);
}

int main()
{
    constexpr int N = 500'000;
    const int hw = static_cast<int>(std::max(2u, std::thread::hardware_concurrency()));
    for (int T : {2, hw})
    {
        std::printf("\n%d threads x %d sections critiques tres courtes\n", T, N);
        contend<TasSpinlock>("TAS spinlock", T, N);
        contend<TtasSpinlock>("TTAS spinlock + pause", T, N);
        contend<HybridSpinlock>("spin puis atomic::wait", T, N);
        contend<std::mutex>("std::mutex", T, N);
    }
}
