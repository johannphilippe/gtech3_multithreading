// Récupérer un résultat d'un autre thread : std::async, std::future,
// std::promise, std::packaged_task.
#include <cstdio>
#include <future>
#include <numeric>
#include <stdexcept>
#include <thread>
#include <vector>

long long partial_sum(const std::vector<int>& v, size_t begin, size_t end)
{
    return std::accumulate(v.begin() + begin, v.begin() + end, 0LL);
}

int main()
{
    std::vector<int> data(10'000'000, 1);
    const size_t half = data.size() / 2;

    // 1. std::async : la façon la plus simple. TOUJOURS préciser std::launch::async,
    //    sinon l'implémentation a le droit d'exécuter la tâche... au moment du get().
    std::future<long long> f1 = std::async(std::launch::async, partial_sum, std::cref(data), 0, half);
    long long second = partial_sum(data, half, data.size());
    std::printf("async : %lld\n", f1.get() + second);

    // 2. std::promise : le thread écrit la valeur "à la main"
    std::promise<int> p;
    std::future<int> f2 = p.get_future();
    std::thread t([&p] { p.set_value(42); });
    std::printf("promise : %d\n", f2.get()); // bloque jusqu'à set_value
    t.join();

    // 3. Les exceptions traversent le future
    auto f3 = std::async(std::launch::async, []() -> int { throw std::runtime_error("echec dans le thread"); });
    try
    {
        f3.get();
    }
    catch (const std::exception& e)
    {
        std::printf("exception recuperee : %s\n", e.what());
    }

    // 4. std::packaged_task : une fonction emballée avec son future, pratique pour un thread pool
    std::packaged_task<int(int, int)> task([](int a, int b) { return a * b; });
    std::future<int> f4 = task.get_future();
    std::jthread worker(std::move(task), 6, 7);
    std::printf("packaged_task : %d\n", f4.get());

    // Piège : le destructeur d'un future issu de std::async BLOQUE jusqu'à la fin de la tâche.
    // std::async(std::launch::async, f);  // <- résultat ignoré : ce n'est PAS du fire-and-forget
}
