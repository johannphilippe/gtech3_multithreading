// std::thread : les bases.
// - lancer une fonction libre, une lambda, une méthode
// - passer des arguments par valeur et par référence (std::ref)
// - join, detach, joinable, hardware_concurrency, this_thread
#include <chrono>
#include <cstdio>
#include <functional>
#include <thread>
#include <vector>

void free_function(int a, double b)
{
    std::printf("[free_function] a=%d b=%.2f\n", a, b);
}

void fill(std::vector<int>& out, int n)
{
    for (int i = 0; i < n; ++i)
        out.push_back(i * i);
}

struct Worker
{
    int id = 0;
    void run(int iterations)
    {
        for (int i = 0; i < iterations; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        std::printf("[Worker %d] termine\n", id);
    }
};

int main()
{
    std::printf("hardware_concurrency = %u threads materiels\n", std::thread::hardware_concurrency());

    // 1. Fonction libre + arguments copiés dans le stockage interne du thread
    std::thread t1(free_function, 12, 1.53);

    // 2. Passage par référence : std::ref est OBLIGATOIRE (sinon le vector est copié
    //    et le code ne compile même pas, car fill attend une référence non-const)
    std::vector<int> squares;
    std::thread t2(fill, std::ref(squares), 10);

    // 3. Méthode : pointeur sur membre + pointeur sur l'objet
    Worker w{7};
    std::thread t3(&Worker::run, &w, 5);

    // 4. Lambda : attention à ce que l'on capture par référence (durée de vie !)
    int local = 42;
    std::thread t4([&local] { std::printf("[lambda] local=%d\n", local); });

    // Un std::thread n'est pas copiable, mais il est déplaçable
    std::thread moved = std::move(t4);
    std::printf("t4.joinable()=%d moved.joinable()=%d\n", t4.joinable(), moved.joinable());

    t1.join();
    t2.join();
    t3.join();
    moved.join();
    std::printf("squares.size() = %zu (lu APRES join : pas de data race)\n", squares.size());

    // detach : le thread vit sa vie, on perd tout moyen de l'attendre.
    // À éviter : s'il touche des données détruites à la fin de main -> UB.
    std::thread fire_and_forget([] { /* ... */ });
    fire_and_forget.detach();

    // Si on oublie join() ou detach() : le destructeur appelle std::terminate().
    // std::jthread (C++20) corrige ce défaut, voir jthread_stop.cpp.
}
