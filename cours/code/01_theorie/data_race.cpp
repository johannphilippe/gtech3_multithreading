// Démonstration : une data race sur un compteur.
// Deux threads incrémentent N fois le même entier. Résultat attendu : 2N.
// Résultat obtenu : presque toujours moins (mises à jour perdues).
//
// ATTENTION : ce programme a un comportement indéfini (UB) par construction.
// C'est le but : voir ce qui se passe "en vrai". Lancez-le plusieurs fois,
// en Debug puis en Release : le résultat change (en Release, le compilateur
// peut même fusionner la boucle en une seule addition... et masquer le bug).
#include <atomic>
#include <cstdio>
#include <thread>

constexpr int N = 1'000'000;

// volatile empêche seulement le compilateur de fusionner la boucle :
// cela ne rend PAS l'incrément atomique (voir chapitre 4).
volatile int racy_counter = 0;
std::atomic<int> atomic_counter{0};

int main()
{
    auto racy = [] {
        for (int i = 0; i < N; ++i)
            racy_counter = racy_counter + 1; // lecture, addition, écriture : 3 étapes
    };
    auto safe = [] {
        for (int i = 0; i < N; ++i)
            atomic_counter.fetch_add(1, std::memory_order_relaxed); // 1 seule opération indivisible
    };

    {
        std::thread a(racy), b(racy);
        a.join();
        b.join();
    }
    {
        std::thread a(safe), b(safe);
        a.join();
        b.join();
    }

    std::printf("attendu          : %d\n", 2 * N);
    std::printf("int (data race)  : %d  (%d mises a jour perdues)\n", racy_counter, 2 * N - racy_counter);
    std::printf("std::atomic<int> : %d\n", atomic_counter.load());
}
