// Les autres primitives de la STL :
//   std::shared_mutex       : plusieurs lecteurs OU un seul écrivain
//   std::counting_semaphore : N accès simultanés (C++20)
//   std::latch              : compte à rebours à usage unique (C++20)
//   std::barrier            : point de rendez-vous réutilisable, avec phase (C++20)
//   std::call_once          : initialisation unique thread-safe
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdio>
#include <latch>
#include <map>
#include <mutex>
#include <semaphore>
#include <shared_mutex>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

// --- shared_mutex : un cache d'assets lu très souvent, écrit rarement -----------------
class AssetCache
{
public:
    int find(const std::string& name) const
    {
        std::shared_lock lock(m_); // lecture partagée
        auto it = assets_.find(name);
        return it == assets_.end() ? -1 : it->second;
    }
    void insert(const std::string& name, int id)
    {
        std::unique_lock lock(m_); // écriture exclusive
        assets_[name] = id;
    }

private:
    mutable std::shared_mutex m_;
    std::map<std::string, int> assets_;
};

int main()
{
    // shared_mutex
    AssetCache cache;
    cache.insert("hero.png", 1);
    {
        std::vector<std::jthread> readers;
        for (int i = 0; i < 4; ++i)
            readers.emplace_back([&] { for (int k = 0; k < 1000; ++k) (void)cache.find("hero.png"); });
        readers.emplace_back([&] { cache.insert("enemy.png", 2); });
    }
    std::printf("[shared_mutex] enemy.png -> %d\n", cache.find("enemy.png"));

    // counting_semaphore : au plus 2 "téléchargements" simultanés
    {
        std::counting_semaphore<2> slots(2);
        std::atomic<int> inside{0}, max_inside{0};
        std::vector<std::jthread> downloads;
        for (int i = 0; i < 6; ++i)
            downloads.emplace_back([&] {
                slots.acquire();
                int now = ++inside;
                int prev = max_inside.load();
                while (now > prev && !max_inside.compare_exchange_weak(prev, now)) {}
                std::this_thread::sleep_for(5ms);
                --inside;
                slots.release();
            });
        downloads.clear();
        std::printf("[semaphore] max simultanes = %d (<= 2)\n", max_inside.load());
    }

    // latch : le thread principal attend que 4 workers aient fini leur initialisation
    {
        std::latch ready(4);
        std::vector<std::jthread> workers;
        for (int i = 0; i < 4; ++i)
            workers.emplace_back([&ready, i] {
                std::this_thread::sleep_for(std::chrono::milliseconds(2 * i));
                ready.count_down(); // ne bloque pas
                // ... le worker continue son travail ici
            });
        ready.wait();
        std::printf("[latch] les 4 workers sont initialises\n");
    }

    // barrier : simulation par frames, chaque phase attend tout le monde
    {
        int frame = 0;
        std::barrier sync(3, [&]() noexcept { ++frame; }); // completion : exécutée une fois par phase
        std::vector<std::jthread> systems;
        for (int s = 0; s < 3; ++s)
            systems.emplace_back([&] {
                for (int f = 0; f < 5; ++f)
                {
                    // ... mise à jour du système (physique, IA, animation)
                    sync.arrive_and_wait();
                }
            });
        systems.clear();
        std::printf("[barrier] %d frames simulees\n", frame);
    }

    // call_once
    {
        std::once_flag once;
        std::vector<std::jthread> threads;
        for (int i = 0; i < 4; ++i)
            threads.emplace_back([&] { std::call_once(once, [] { std::printf("[call_once] init unique\n"); }); });
    }
    // NB : depuis C++11, l'initialisation d'une variable locale "static" est aussi thread-safe
    // (magic statics) : c'est souvent plus simple que call_once.
}
