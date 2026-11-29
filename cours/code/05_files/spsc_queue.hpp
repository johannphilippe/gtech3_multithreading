// File SPSC (Single Producer, Single Consumer) lock-free et wait-free, bornée.
//
// - Un seul thread appelle push(), un seul thread appelle pop() : c'est un CONTRAT,
//   rien ne le vérifie. Deux producteurs = data race.
// - Capacité puissance de 2 : l'index dans le tableau est `i & mask` (pas de modulo).
// - Les index sont des compteurs 64 bits qui ne font qu'augmenter : plein <=> write - read == capacité,
//   vide <=> write == read. Pas de case "sacrifiée", pas d'ambiguïté plein/vide.
// - Chaque thread garde une copie locale (cache) de l'index de l'autre : il ne relit
//   l'atomique partagé (et donc ne provoque de trafic de cohérence) que lorsque sa
//   copie lui dit que la file est pleine (producteur) ou vide (consommateur).
// - Chaque groupe de variables est sur sa propre cache line : pas de false sharing.
#pragma once
#include <atomic>
#include <cstddef>
#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>

template <typename T>
class SpscQueue
{
    static_assert(std::is_nothrow_move_constructible_v<T>);
    static constexpr size_t CACHE_LINE = 64;

public:
    explicit SpscQueue(size_t capacity_pow2)
        : capacity_(capacity_pow2), mask_(capacity_pow2 - 1),
          slots_(std::make_unique<std::optional<T>[]>(capacity_pow2))
    {
        // capacity doit être une puissance de 2
        if (capacity_pow2 == 0 || (capacity_pow2 & mask_) != 0)
            throw std::invalid_argument("SpscQueue : capacite non puissance de 2");
    }

    // --- Thread producteur uniquement ---------------------------------------------
    bool push(T value)
    {
        const size_t w = write_.load(std::memory_order_relaxed); // seul le producteur l'écrit
        if (w - read_cache_ == capacity_)                         // pleine d'après notre copie ?
        {
            read_cache_ = read_.load(std::memory_order_acquire);  // (A) voir les cases libérées
            if (w - read_cache_ == capacity_)
                return false;                                     // vraiment pleine
        }
        slots_[w & mask_].emplace(std::move(value));              // écriture ordinaire
        write_.store(w + 1, std::memory_order_release);           // (B) publie la case
        return true;
    }

    // --- Thread consommateur uniquement -------------------------------------------
    std::optional<T> pop()
    {
        const size_t r = read_.load(std::memory_order_relaxed);   // seul le consommateur l'écrit
        if (r == write_cache_)                                    // vide d'après notre copie ?
        {
            write_cache_ = write_.load(std::memory_order_acquire); // (C) synchronise avec (B)
            if (r == write_cache_)
                return std::nullopt;                              // vraiment vide
        }
        auto& slot = slots_[r & mask_];
        std::optional<T> v(std::move(*slot));
        slot.reset();
        read_.store(r + 1, std::memory_order_release);            // (D) rend la case, synchronise avec (A)
        return v;
    }

    size_t capacity() const { return capacity_; }

private:
    // Constantes, lues par les deux threads, jamais écrites : peuvent partager une ligne
    const size_t capacity_;
    const size_t mask_;
    std::unique_ptr<std::optional<T>[]> slots_;

    // Côté producteur : son index + sa copie de l'index du consommateur
    alignas(CACHE_LINE) std::atomic<size_t> write_{0};
    size_t read_cache_ = 0;

    // Côté consommateur : son index + sa copie de l'index du producteur
    alignas(CACHE_LINE) std::atomic<size_t> read_{0};
    size_t write_cache_ = 0;

};
