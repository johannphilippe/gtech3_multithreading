// Pile lock-free de Treiber (1986), version "pool + index étiqueté".
//
// Le problème ABA : un thread lit head = A, est préempté ; pendant ce temps
// A est dépilé, B est dépilé, A est ré-empilé. Le CAS "head == A ?" réussit
// alors que A->next n'est plus le bon : la pile est corrompue.
//
// Solution utilisée ici : les nœuds viennent d'un tableau fixe, et la tête est
// un mot de 64 bits {étiquette 32 bits, index 32 bits}. Chaque modification
// incrémente l'étiquette : un CAS sur une tête "recyclée" échoue.
// Bonus : on ne libère jamais de mémoire pendant l'exécution, donc pas de
// problème de récupération mémoire (hazard pointers, epochs...).
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <thread>
#include <vector>

template <typename T>
class TreiberStack
{
    static constexpr uint32_t NIL = 0xFFFFFFFFu;

    struct Node
    {
        T value{};
        std::atomic<uint32_t> next{NIL}; // atomique : un autre thread peut le lire pendant qu'on le réécrit
    };

    static uint64_t pack(uint32_t tag, uint32_t index) { return (uint64_t(tag) << 32) | index; }
    static uint32_t index_of(uint64_t h) { return uint32_t(h); }
    static uint32_t tag_of(uint64_t h) { return uint32_t(h >> 32); }

    std::vector<Node> nodes_;
    std::atomic<uint64_t> head_{pack(0, NIL)}; // pile des valeurs
    std::atomic<uint64_t> free_{pack(0, NIL)}; // pile des nœuds libres (même algorithme)

    void push_node(std::atomic<uint64_t>& list, uint32_t idx)
    {
        uint64_t old = list.load(std::memory_order_relaxed);
        do
        {
            nodes_[idx].next.store(index_of(old), std::memory_order_relaxed);
        } while (!list.compare_exchange_weak(old, pack(tag_of(old) + 1, idx),
                                             std::memory_order_release, std::memory_order_relaxed));
    }

    uint32_t pop_node(std::atomic<uint64_t>& list)
    {
        uint64_t old = list.load(std::memory_order_acquire);
        for (;;)
        {
            uint32_t idx = index_of(old);
            if (idx == NIL)
                return NIL;
            uint32_t next = nodes_[idx].next.load(std::memory_order_relaxed);
            if (list.compare_exchange_weak(old, pack(tag_of(old) + 1, next),
                                           std::memory_order_acquire, std::memory_order_acquire))
                return idx;
            // échec : `old` contient la nouvelle tête, on recommence
        }
    }

public:
    explicit TreiberStack(uint32_t capacity) : nodes_(capacity)
    {
        for (uint32_t i = 0; i < capacity; ++i)
            push_node(free_, i);
    }

    bool push(const T& v)
    {
        uint32_t idx = pop_node(free_);
        if (idx == NIL)
            return false; // pile pleine
        nodes_[idx].value = v;
        push_node(head_, idx); // release : publie value
        return true;
    }

    std::optional<T> pop()
    {
        uint32_t idx = pop_node(head_); // acquire : voit value
        if (idx == NIL)
            return std::nullopt;
        T v = nodes_[idx].value;
        push_node(free_, idx);
        return v;
    }
};

int main()
{
    constexpr int T = 4, PER_THREAD = 200'000;
    TreiberStack<int> stack(1024);
    std::atomic<long long> pushed{0}, popped{0};

    {
        std::vector<std::jthread> threads;
        for (int t = 0; t < T; ++t)
            threads.emplace_back([&, t] {
                for (int i = 0; i < PER_THREAD; ++i)
                {
                    int v = t * PER_THREAD + i;
                    while (!stack.push(v)) {}
                    pushed += v;
                    if (auto x = stack.pop())
                        popped += *x;
                }
            });
    }
    while (auto x = stack.pop())
        popped += *x;

    std::printf("somme empilee %lld, somme depilee %lld -> %s\n", pushed.load(), popped.load(),
                pushed.load() == popped.load() ? "OK" : "ERREUR");
    std::printf("atomic<uint64_t> lock-free : %d\n", std::atomic<uint64_t>::is_always_lock_free);
    return pushed.load() == popped.load() ? 0 : 1;
}
