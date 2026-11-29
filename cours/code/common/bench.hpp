// Petit utilitaire de mesure, volontairement minimal (pas de dépendance).
// Pour des mesures sérieuses : Google Benchmark, Tracy, Superluminal, VTune.
#pragma once
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <limits>

// Exécute f() `runs` fois et affiche le meilleur temps (le minimum est le moins bruité).
template <typename F>
inline double bench(const char* name, F&& f, int runs = 3)
{
    double best = std::numeric_limits<double>::max();
    for (int i = 0; i < runs; ++i)
    {
        auto t0 = std::chrono::steady_clock::now();
        f();
        auto t1 = std::chrono::steady_clock::now();
        best = std::min(best, std::chrono::duration<double, std::milli>(t1 - t0).count());
    }
    std::printf("%-45s %10.3f ms\n", name, best);
    return best;
}
