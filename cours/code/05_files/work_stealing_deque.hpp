// Deque de vol de travail (work-stealing) de Chase et Lev (2005), version
// "C11" de Lê, Pop, Cohen et Zappa Nardelli (PPoPP 2013), à capacité fixe.
//
// C'est une structure SPMC particulière, au cœur de tous les job systems :
//   - le PROPRIÉTAIRE (un seul thread) fait push() et pop() par le bas  -> LIFO, cache chaud
//   - les VOLEURS (tous les autres threads) font steal() par le haut    -> FIFO, gros morceaux
// Le seul conflit possible : propriétaire et voleur veulent le DERNIER élément.
// Il est arbitré par un CAS sur `top_`.
//
// T doit être trivialement copiable (en pratique : un pointeur ou un index de job).
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>

template <typename T>
class WorkStealingDeque
{
    static_assert(std::is_trivially_copyable_v<T>);
    static constexpr size_t CACHE_LINE = 64;

public:
    explicit WorkStealingDeque(int64_t capacity_pow2)
        : mask_(capacity_pow2 - 1), buffer_(std::make_unique<std::atomic<T>[]>(capacity_pow2))
    {
        if (capacity_pow2 < 2 || (capacity_pow2 & mask_) != 0)
            throw std::invalid_argument("WorkStealingDeque : capacite non puissance de 2");
    }

    // --- Propriétaire uniquement ---------------------------------------------------
    bool push(T item)
    {
        const int64_t b = bottom_.load(std::memory_order_relaxed);
        const int64_t t = top_.load(std::memory_order_acquire);
        if (b - t > mask_)
            return false; // pleine (la version complète réalloue un buffer plus grand)
        buffer_[b & mask_].store(item, std::memory_order_relaxed);
        bottom_.store(b + 1, std::memory_order_release); // publie l'élément aux voleurs
        return true;
    }

    std::optional<T> pop()
    {
        const int64_t b = bottom_.load(std::memory_order_relaxed) - 1;
        bottom_.store(b, std::memory_order_relaxed);       // "je réserve le bas"
        std::atomic_thread_fence(std::memory_order_seq_cst); // l'écriture de bottom doit être vue AVANT la lecture de top
        int64_t t = top_.load(std::memory_order_relaxed);

        if (t > b)
        {
            bottom_.store(b + 1, std::memory_order_relaxed); // vide : on annule
            return std::nullopt;
        }
        T item = buffer_[b & mask_].load(std::memory_order_relaxed);
        if (t == b)
        {
            // Dernier élément : course possible avec un voleur, le CAS tranche
            const bool won = top_.compare_exchange_strong(t, t + 1, std::memory_order_seq_cst,
                                                          std::memory_order_relaxed);
            bottom_.store(b + 1, std::memory_order_relaxed);
            if (!won)
                return std::nullopt; // un voleur l'a eu
        }
        return item;
    }

    // --- N'importe quel autre thread -----------------------------------------------
    // nullopt : vide OU vol raté à cause d'une course (on peut réessayer ailleurs)
    std::optional<T> steal()
    {
        int64_t t = top_.load(std::memory_order_acquire);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        const int64_t b = bottom_.load(std::memory_order_acquire);
        if (t >= b)
            return std::nullopt;
        T item = buffer_[t & mask_].load(std::memory_order_relaxed);
        if (!top_.compare_exchange_strong(t, t + 1, std::memory_order_seq_cst, std::memory_order_relaxed))
            return std::nullopt; // un autre voleur ou le propriétaire est passé avant
        return item;
    }

private:
    const int64_t mask_;
    std::unique_ptr<std::atomic<T>[]> buffer_;
    alignas(CACHE_LINE) std::atomic<int64_t> top_{0};    // voleurs (+ propriétaire sur le dernier)
    alignas(CACHE_LINE) std::atomic<int64_t> bottom_{0}; // propriétaire
};
