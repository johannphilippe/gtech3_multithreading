// SafeQueue : une file FIFO MPMC (multi-producteurs, multi-consommateurs)
// protégée par un mutex, avec attente bloquante et fermeture propre.
// C'est la structure de base de tout thread pool "simple".
#pragma once
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>

template <typename T>
class SafeQueue
{
public:
    // Retourne false si la file est fermée
    bool push(T value)
    {
        {
            std::lock_guard lock(m_);
            if (closed_)
                return false;
            q_.push_back(std::move(value));
        }
        cv_.notify_one(); // notifier HORS du verrou évite de réveiller un thread qui se rebloque aussitôt
        return true;
    }

    // Non bloquant
    std::optional<T> try_pop()
    {
        std::lock_guard lock(m_);
        if (q_.empty())
            return std::nullopt;
        T v = std::move(q_.front());
        q_.pop_front();
        return v;
    }

    // Bloquant : attend un élément, ou la fermeture (renvoie alors nullopt)
    std::optional<T> wait_pop()
    {
        std::unique_lock lock(m_);
        cv_.wait(lock, [&] { return !q_.empty() || closed_; });
        if (q_.empty())
            return std::nullopt; // fermée et vide
        T v = std::move(q_.front());
        q_.pop_front();
        return v;
    }

    // Réveille tous les consommateurs ; les éléments restants peuvent encore être lus
    void close()
    {
        {
            std::lock_guard lock(m_);
            closed_ = true;
        }
        cv_.notify_all();
    }

    size_t size() const
    {
        std::lock_guard lock(m_);
        return q_.size(); // valeur déjà potentiellement fausse au retour : à n'utiliser que pour du debug
    }

private:
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::deque<T> q_;
    bool closed_ = false;
};
