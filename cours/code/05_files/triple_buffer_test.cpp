// Triple buffer : un thread "simulation" publie des états à haute fréquence,
// un thread "rendu" lit le plus récent. On vérifie qu'un état lu est toujours
// cohérent (jamais à moitié écrit) et que le numéro de frame ne recule jamais.
#include <atomic>
#include <cstdio>
#include <thread>

#include "triple_buffer.hpp"

struct GameState
{
    long long frame = 0;
    float positions[64] = {};
};

int main()
{
    TripleBuffer<GameState> tb;
    std::atomic<bool> stop{false};
    constexpr long long FRAMES = 2'000'000;

    std::jthread simulation([&] {
        for (long long f = 1; f <= FRAMES; ++f)
        {
            GameState& s = tb.write_buffer();
            s.frame = f;
            for (float& p : s.positions)
                p = static_cast<float>(f); // toutes les positions = numéro de frame
            tb.publish();
        }
        stop = true;
    });

    long long renders = 0, last_frame = 0, torn = 0, backwards = 0;
    while (!stop.load() || last_frame != FRAMES)
    {
        if (!tb.update())
            continue;
        const GameState& s = tb.read_buffer();
        for (float p : s.positions)
            torn += p != static_cast<float>(s.frame);
        backwards += s.frame < last_frame;
        last_frame = s.frame;
        ++renders;
    }
    std::printf("%lld frames simulees, %lld rendues, derniere = %lld\n", FRAMES, renders, last_frame);
    std::printf("etats incoherents : %lld, retours en arriere : %lld -> %s\n", torn, backwards,
                torn + backwards == 0 ? "OK" : "ERREUR");
    return torn + backwards == 0 ? 0 : 1;
}
