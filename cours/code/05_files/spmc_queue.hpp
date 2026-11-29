// File SPMC (Single Producer, Multiple Consumers) bornée, lock-free.
// Chaque élément est consommé par EXACTEMENT UN consommateur (distribution de travail).
//
// Algorithme : file bornée de Dmitry Vyukov, simplifiée côté producteur.
// Chaque case porte un numéro de séquence `seq` qui dit à qui elle appartient :
//   seq == pos           -> case libre, le producteur peut écrire l'élément n° pos
//   seq == pos + 1       -> case pleine, un consommateur peut lire l'élément n° pos
//   seq == pos + capacité-> case libérée, prête pour le tour suivant
// Les consommateurs se disputent `head_` par CAS ; celui qui gagne possède la case
// jusqu'à ce qu'il la rende en écrivant seq.
//
// Pourquoi pas simplement "CAS sur head, puis lire la case" ? Parce que dès que head
// a avancé, le producteur croit la case libre et peut l'écraser AVANT que le
// consommateur gagnant ne l'ait lue. Le `seq` par case ferme cette fenêtre.
#pragma once
#include <atomic>
#include <cstddef>
#include <memory>
#include <optional>
#include <stdexcept>

template <typename T>
class SpmcQueue
{
    static constexpr size_t CACHE_LINE = 64;

    struct Slot
    {
        std::atomic<size_t> seq;
        std::optional<T> value;
    };

public:
    explicit SpmcQueue(size_t capacity_pow2)
        : mask_(capacity_pow2 - 1), slots_(std::make_unique<Slot[]>(capacity_pow2))
    {
        if (capacity_pow2 < 2 || (capacity_pow2 & mask_) != 0)
            throw std::invalid_argument("SpmcQueue : capacite non puissance de 2");
        for (size_t i = 0; i < capacity_pow2; ++i)
            slots_[i].seq.store(i, std::memory_order_relaxed);
    }

    // --- Producteur unique ---------------------------------------------------------
    bool push(T value)
    {
        const size_t pos = tail_; // pas atomique : un seul thread le lit et l'écrit
        Slot& s = slots_[pos & mask_];
        if (s.seq.load(std::memory_order_acquire) != pos) // un consommateur n'a pas encore rendu la case
            return false;                                  // pleine
        s.value.emplace(std::move(value));
        s.seq.store(pos + 1, std::memory_order_release);   // publie l'élément
        tail_ = pos + 1;
        return true;
    }

    // --- N'importe quel consommateur -----------------------------------------------
    std::optional<T> pop()
    {
        size_t pos = head_.load(std::memory_order_relaxed);
        for (;;)
        {
            Slot& s = slots_[pos & mask_];
            const size_t seq = s.seq.load(std::memory_order_acquire);
            const auto diff = static_cast<std::ptrdiff_t>(seq - (pos + 1));
            if (diff == 0)
            {
                // La case contient l'élément n° pos : on tente de le réserver
                if (head_.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed))
                {
                    std::optional<T> v(std::move(*s.value));
                    s.value.reset();
                    s.seq.store(pos + mask_ + 1, std::memory_order_release); // rend la case au producteur
                    return v;
                }
                // CAS raté : un autre consommateur a pris pos, `pos` a été rechargé
            }
            else if (diff < 0)
            {
                return std::nullopt; // le producteur n'a pas encore écrit : vide
            }
            else
            {
                pos = head_.load(std::memory_order_relaxed); // on est en retard d'un tour
            }
        }
    }

private:
    const size_t mask_;
    std::unique_ptr<Slot[]> slots_;
    alignas(CACHE_LINE) size_t tail_ = 0;              // producteur
    alignas(CACHE_LINE) std::atomic<size_t> head_{0};  // consommateurs
};
