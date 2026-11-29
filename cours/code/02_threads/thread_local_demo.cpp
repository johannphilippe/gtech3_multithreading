// thread_local : une variable par thread (équivalent portable du TLS Win32).
// Usage typique en moteur : allocateur temporaire par thread, générateur aléatoire,
// compteur de profiling, identifiant de worker.
#include <cstdio>
#include <random>
#include <thread>
#include <vector>

thread_local int tls_worker_id = -1;              // une copie par thread
thread_local std::mt19937 tls_rng{std::random_device{}()}; // pas de verrou pour tirer un nombre

int global_counter = 0; // partagé : un seul exemplaire pour tout le programme

void work(int id)
{
    tls_worker_id = id;
    int roll = std::uniform_int_distribution<int>(1, 6)(tls_rng);
    std::printf("thread %d : tls_worker_id=%d, adresse=%p, de=%d\n",
                id, tls_worker_id, static_cast<void*>(&tls_worker_id), roll);
}

int main()
{
    std::vector<std::jthread> threads;
    for (int i = 0; i < 4; ++i)
        threads.emplace_back(work, i);
    threads.clear(); // join de tous les threads
    std::printf("main : tls_worker_id=%d (jamais modifie dans ce thread)\n", tls_worker_id);
}
