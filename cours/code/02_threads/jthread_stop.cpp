// std::jthread (C++20) : join automatique + annulation coopérative.
// - std::stop_token  : "dois-je m'arrêter ?" (lu par le thread)
// - std::stop_source : "arrête-toi" (utilisé par le propriétaire)
// - std::stop_callback : code exécuté au moment de la demande d'arrêt
// - std::condition_variable_any::wait(lock, stop_token, pred) : un wait que l'on peut interrompre
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <queue>
#include <thread>

using namespace std::chrono_literals;

int main()
{
    // 1. Boucle de travail interrompue proprement
    {
        std::jthread worker([](std::stop_token st) {
            int ticks = 0;
            while (!st.stop_requested())
            {
                ++ticks;
                std::this_thread::sleep_for(5ms);
            }
            std::printf("[worker] arret demande apres %d ticks\n", ticks);
        });

        std::stop_callback cb(worker.get_stop_token(), [] {
            std::printf("[callback] stop demande (execute dans le thread qui appelle request_stop)\n");
        });

        std::this_thread::sleep_for(50ms);
        // Pas besoin d'appeler request_stop() + join() : le destructeur de jthread le fait.
    }

    // 2. Un consommateur endormi sur une condition variable, réveillé par l'arrêt
    {
        std::mutex m;
        std::condition_variable_any cv; // _any : seule cette version accepte un stop_token
        std::queue<int> jobs;

        std::jthread consumer([&](std::stop_token st) {
            std::unique_lock lock(m);
            while (true)
            {
                // Retourne false si l'arrêt a été demandé avant que le prédicat ne soit vrai
                if (!cv.wait(lock, st, [&] { return !jobs.empty(); }))
                    break;
                int job = jobs.front();
                jobs.pop();
                std::printf("[consumer] job %d\n", job);
            }
            std::printf("[consumer] reveille par request_stop, je sors\n");
        });

        for (int i = 0; i < 3; ++i)
        {
            {
                std::lock_guard lock(m);
                jobs.push(i);
            }
            cv.notify_one();
            std::this_thread::sleep_for(10ms);
        }
        consumer.request_stop(); // réveille le wait, sans notify_one
    }
}
