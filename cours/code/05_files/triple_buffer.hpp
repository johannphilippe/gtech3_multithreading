// Triple buffer : SPSC "dernière valeur seulement".
//
// Le producteur (ex. thread de simulation) publie des états complets ; le
// consommateur (ex. thread de rendu) veut toujours le PLUS RÉCENT, et peut
// sauter des états intermédiaires. Personne n'attend jamais personne (wait-free).
//
// 3 buffers : un en écriture (au producteur), un en lecture (au consommateur),
// un "au milieu". On échange les rôles par un exchange atomique sur un octet
// qui contient l'index du buffer du milieu + un bit "nouveau".
#pragma once
#include <atomic>
#include <cstdint>

template <typename T>
class TripleBuffer
{
    static constexpr uint8_t NEW_BIT = 0x4; // bits 0-1 : index, bit 2 : donnée fraîche

public:
    // --- Producteur ---
    T& write_buffer() { return buffers_[write_]; }
    void publish()
    {
        // Je dépose mon buffer au milieu (marqué "nouveau") et je récupère l'ancien milieu
        const uint8_t old = middle_.exchange(static_cast<uint8_t>(write_ | NEW_BIT), std::memory_order_acq_rel);
        write_ = old & 0x3;
    }

    // --- Consommateur ---
    // Retourne true si un nouvel état a été récupéré depuis le dernier appel
    bool update()
    {
        if ((middle_.load(std::memory_order_relaxed) & NEW_BIT) == 0)
            return false;
        const uint8_t old = middle_.exchange(read_, std::memory_order_acq_rel); // je rends mon buffer (pas "nouveau")
        read_ = old & 0x3;
        return true;
    }
    const T& read_buffer() const { return buffers_[read_]; }

private:
    T buffers_[3]{};
    uint8_t write_ = 0;                 // producteur uniquement
    uint8_t read_ = 1;                  // consommateur uniquement
    std::atomic<uint8_t> middle_{2};    // partagé
};
