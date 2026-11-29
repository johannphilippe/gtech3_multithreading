// Mini job system à vol de travail.
//
// Chaque worker possède une WorkStealingDeque. Un job peut créer des sous-jobs
// (ici : un parallel_for récursif qui coupe un intervalle en deux). Le worker
// pousse les sous-jobs dans SA deque ; les workers inoccupés viennent voler.
//
// Vérification : la somme de 0..N-1 calculée en parallèle doit être exacte,
// et on affiche combien de jobs chaque worker a exécuté (équilibrage).
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <thread>
#include <vector>

#include "bench.hpp"
#include "work_stealing_deque.hpp"

struct Job
{
    int64_t begin, end;
};

constexpr int64_t N = 50'000'000;
constexpr int64_t GRAIN = 4096; // en dessous : on calcule au lieu de découper

class JobSystem
{
public:
    explicit JobSystem(int workers) : queues_(workers), executed_(workers)
    {
        for (auto& q : queues_)
            q = std::make_unique<WorkStealingDeque<Job*>>(1 << 16);
    }

    long long run(Job* root)
    {
        pending_.store(1);
        queues_[0]->push(root);
        std::vector<std::jthread> threads;
        for (int i = 1; i < static_cast<int>(queues_.size()); ++i)
            threads.emplace_back([this, i] { worker_loop(i); });
        worker_loop(0); // le thread appelant est le worker 0
        return result_.load();
    }

    const std::vector<long long>& executed() const { return executed_; }

private:
    void worker_loop(int me)
    {
        std::minstd_rand rng(me + 1);
        const int n = static_cast<int>(queues_.size());
        long long local_executed = 0;
        while (pending_.load(std::memory_order_acquire) > 0)
        {
            std::optional<Job*> job = queues_[me]->pop(); // 1. mon propre travail d'abord (LIFO)
            if (!job)
            {
                int victim = static_cast<int>(rng() % n);   // 2. sinon, voler une victime au hasard
                if (victim != me)
                    job = queues_[victim]->steal();
            }
            if (job)
            {
                execute(me, *job);
                ++local_executed;
            }
            else
            {
                std::this_thread::yield();
            }
        }
        executed_[me] = local_executed;
    }

    void execute(int me, Job* job)
    {
        if (job->end - job->begin > GRAIN)
        {
            const int64_t mid = job->begin + (job->end - job->begin) / 2;
            auto* left = new Job{job->begin, mid};
            auto* right = new Job{mid, job->end};
            pending_.fetch_add(2, std::memory_order_relaxed);
            if (!queues_[me]->push(right)) execute(me, right); // pleine : on l'exécute nous-mêmes
            if (!queues_[me]->push(left)) execute(me, left);
        }
        else
        {
            long long sum = 0;
            for (int64_t i = job->begin; i < job->end; ++i)
                sum += i;
            result_.fetch_add(sum, std::memory_order_relaxed);
        }
        delete job;
        pending_.fetch_sub(1, std::memory_order_release);
    }

    std::vector<std::unique_ptr<WorkStealingDeque<Job*>>> queues_;
    std::vector<long long> executed_;
    std::atomic<long long> pending_{0};
    std::atomic<long long> result_{0};
};

int main()
{
    const int W = static_cast<int>(std::max(2u, std::thread::hardware_concurrency()));
    long long result = 0;
    std::vector<long long> executed;
    bench("job system, somme 0..N-1", [&] {
        JobSystem js(W);
        result = js.run(new Job{0, N});
        executed = js.executed();
    }, 1);

    const long long expected = N * (N - 1) / 2;
    std::printf("resultat %lld, attendu %lld -> %s\n", result, expected, result == expected ? "OK" : "ERREUR");
    for (int i = 0; i < W; ++i)
        std::printf("  worker %2d : %lld jobs\n", i, executed[i]);
    return result == expected ? 0 : 1;
}
