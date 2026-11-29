// Litmus test "Store Buffering" (SB) : le réordonnancement matériel, en vrai.
//
//   Thread 1          Thread 2
//   x = 1;            y = 1;
//   r1 = y;           r2 = x;
//
// Intuitivement (cohérence séquentielle), au moins un des deux threads voit
// l'écriture de l'autre : r1 == 0 && r2 == 0 est "impossible".
// Pourtant, même sur x86 (le modèle le plus "fort" du marché, TSO), chaque
// écriture part d'abord dans le *store buffer* du cœur : la lecture qui suit
// peut passer devant. Résultat : r1 == r2 == 0 arrive.
//
// Avec memory_order_seq_cst, le compilateur insère une barrière (mfence ou
// xchg sur x86) et le cas devient réellement impossible.
#include <atomic>
#include <cstdio>
#include <thread>

std::atomic<int> x, y, r1, r2;
std::atomic<int> go{0};
std::atomic<int> done{0};

template <std::memory_order Store, std::memory_order Load>
int run(int iterations)
{
    int both_zero = 0;
    for (int it = 1; it <= iterations; ++it)
    {
        x.store(0); y.store(0);
        go.store(0); done.store(0);

        std::thread t1([&] {
            while (go.load(std::memory_order_acquire) != 1) {}
            x.store(1, Store);
            r1.store(y.load(Load), std::memory_order_relaxed);
            done.fetch_add(1, std::memory_order_release);
        });
        std::thread t2([&] {
            while (go.load(std::memory_order_acquire) != 1) {}
            y.store(1, Store);
            r2.store(x.load(Load), std::memory_order_relaxed);
            done.fetch_add(1, std::memory_order_release);
        });
        go.store(1, std::memory_order_release); // les deux threads démarrent "en même temps"
        t1.join();
        t2.join();
        if (r1.load() == 0 && r2.load() == 0)
            ++both_zero;
    }
    return both_zero;
}

int main()
{
    constexpr int iterations = 20000;
    int relaxed = run<std::memory_order_release, std::memory_order_acquire>(iterations);
    int seq_cst = run<std::memory_order_seq_cst, std::memory_order_seq_cst>(iterations);
    std::printf("acquire/release : r1 == r2 == 0 observe %d fois sur %d\n", relaxed, iterations);
    std::printf("seq_cst         : r1 == r2 == 0 observe %d fois sur %d (doit etre 0)\n", seq_cst, iterations);
}
