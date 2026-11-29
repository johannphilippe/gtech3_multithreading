// L'algorithme de Peterson (1981) : exclusion mutuelle entre 2 threads,
// sans aucune instruction spéciale, juste des lectures et écritures.
//
// Sur le papier il est correct. Sur un CPU moderne il ne l'est QUE si les
// lectures/écritures sont séquentiellement cohérentes (seq_cst). Avec
// acquire/release (ou pire, des variables ordinaires), le CPU laisse la lecture
// de flag[other] passer devant l'écriture de flag[me] (exactement le litmus test
// store_buffer.cpp) : les deux threads entrent en section critique en même temps.
//
// Version historique (pour comprendre), PAS pour la production : utilisez std::mutex.
#include <atomic>
#include <cstdio>
#include <thread>

template <std::memory_order Store, std::memory_order Load>
struct Peterson
{
    std::atomic<bool> flag[2] = {false, false};
    std::atomic<int> turn{0};

    void lock(int me)
    {
        const int other = 1 - me;
        flag[me].store(true, Store); // "je veux entrer"
        turn.store(other, Store);    // "mais je te laisse la priorité"
        while (flag[other].load(Load) && turn.load(Load) == other)
        {
            // attente active : l'autre veut entrer ET c'est son tour
        }
    }
    void unlock(int me) { flag[me].store(false, std::memory_order_release); }
};

template <typename Mutex>
void test(const char* name)
{
    constexpr int N = 2'000'000;
    Mutex mtx;
    std::atomic<int> inside{0};      // combien de threads sont en section critique
    std::atomic<int> violations{0};  // combien de fois on y a été à deux
    auto work = [&](int me) {
        for (int i = 0; i < N; ++i)
        {
            mtx.lock(me);
            if (inside.fetch_add(1, std::memory_order_relaxed) != 0)
                violations.fetch_add(1, std::memory_order_relaxed);
            inside.fetch_sub(1, std::memory_order_relaxed);
            mtx.unlock(me);
        }
    };
    std::thread a(work, 0), b(work, 1);
    a.join();
    b.join();
    std::printf("%-16s : %d violations de l'exclusion mutuelle sur %d entrees\n", name, violations.load(), 2 * N);
}

int main()
{
    test<Peterson<std::memory_order_seq_cst, std::memory_order_seq_cst>>("seq_cst");
    test<Peterson<std::memory_order_release, std::memory_order_acquire>>("acquire/release");
}
