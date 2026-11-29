---
title: Cours Multithreading
author: Johann Philippe
---

# Cours Multithreading

> Bachelor 3 GTECH (spécialité moteur). Théorie de la concurrence → threads Win32 et STL → verrous → atomiques et lock-free → files SPSC / SPMC → job system d'un moteur de jeu.

Site du cours : [johannphilippe.github.io/gtech3_multithreading](https://johannphilippe.github.io/gtech3_multithreading/)

## Contenu

| Chapitre | Sujet |
|----------|-------|
| [1_Theorie.md](1_Theorie.md) | histoire (Dekker, Dijkstra, Peterson, Lamport), matériel (SMT, caches, MESI), OS et ordonnanceur, concurrence vs parallélisme, Amdahl et Gustafson, familles de bugs, modèle mémoire et *happens-before*, garanties de progression |
| [2_Threads.md](2_Threads.md) | Win32 (`CreateThread`, attente, TLS, priorité), `std::thread`, `std::jthread` et `stop_token`, `std::async` / `future` / `promise`, `thread_local` |
| [3_Verrous.md](3_Verrous.md) | `std::mutex` et gardes RAII, `shared_mutex`, `CRITICAL_SECTION`, `SRWLOCK`, variables de condition, events, sémaphores, `latch`, `barrier`, interblocages, exercice SafeQueue |
| [4_Atomiques.md](4_Atomiques.md) | `std::atomic`, `Interlocked*`, CAS, ordres mémoire (`relaxed`, `acquire`, `release`, `seq_cst`), spinlocks, `atomic::wait`, false sharing, pile de Treiber, ABA, récupération mémoire |
| [5_SPSC_SPMC.md](5_SPSC_SPMC.md) | ring buffer, file SPSC lock-free pas à pas, triple buffer, file SPMC (Vyukov), deque de vol de travail (Chase-Lev), tester une structure concurrente |
| [6_Moteur.md](6_Moteur.md) | architectures de threads d'un moteur, job system et dépendances, fibres (Naughty Dog), coroutines, algorithmes parallèles, temps réel, outils de débogage et de profilage |

## Compiler les exemples

Tous les exemples sont en C++20 standard et compilent sous MSVC, GCC et Clang (les exemples Win32 uniquement sous Windows).

**Visual Studio (recommandé)** : *File → Open → Folder* sur `code/`, sélectionner **x64-Release**, puis *Build All*.

**Ligne de commande** :

```
cmake -S code -B build
cmake --build build --config Release
```

**ThreadSanitizer** (Clang ou GCC, Linux / macOS / WSL) :

```
cmake -S code -B build-tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMT_TSAN=ON -DCMAKE_CXX_COMPILER=clang++
cmake --build build-tsan
```

## Organisation

- Chaque chapitre est autonome : objectifs, histoire, théorie, démonstrations mesurées, pièges fréquents, références.
- Chaque notion de l'API Windows est donnée avec son équivalent STL (et inversement).
- Les démonstrations de [code/](code/) affichent ce qu'elles mesurent et **vérifient** leur résultat (somme, ordre, unicité) : un test concurrent qui ne vérifie rien ne prouve rien.
- Les mesures citées ont été faites sur un Ryzen 9 (16 cœurs / 32 threads) sous Linux avec GCC 13 en Release (`-O3`) ; les ordres de grandeur sont les mêmes sous MSVC.
- Les anciens projets Visual Studio (exercices Win32 des années précédentes) sont dans [../code/](../code/).
