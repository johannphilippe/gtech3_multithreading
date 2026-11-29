---
title: 6 - Le multithreading dans un moteur
author: Johann Philippe
---

# 6. Le multithreading dans un moteur de jeu

> Les chapitres précédents ont fourni les briques : threads, verrous, atomiques, files. Ce dernier chapitre montre comment elles s'assemblent dans l'architecture d'un moteur (threads dédiés, pipeline de frames, **job system**, fibres), présente les autres outils du C++ moderne (algorithmes parallèles, coroutines), un mot des systèmes temps réel, et les **outils** pour déboguer et profiler un programme multithread.

## Objectifs de la partie

À la fin, vous devez savoir :

1. Décrire les architectures de threads d'un moteur : threads dédiés, *pipelining* de la simulation et du rendu, job system.
2. Concevoir un job system : workers, vol de travail, **dépendances** par compteurs, graphe de tâches.
3. Expliquer ce qu'apportent les **fibres** (Naughty Dog, GDC 2015), et en quoi elles diffèrent des threads et des coroutines.
4. Utiliser les **algorithmes parallèles** de la STL, et connaître leurs limites.
5. Choisir les bons **outils** pour déboguer (ThreadSanitizer, Parallel Stacks) et profiler (Tracy, Superluminal, PIX, Concurrency Visualizer).

---

# 6.1 Architectures de threads d'un moteur

## Génération 1 : un thread par système

La première réponse au multi-cœur (Xbox 360, PS3, 2005-2006) a été de donner un thread à chaque grand système :

```
 thread principal : entrées, gameplay, IA
 thread rendu     : construction des listes de commandes GPU
 thread audio     : mixage (haute priorité)
 thread physique
 thread streaming : chargement d'assets (E/S)
```

C'est simple à comprendre, mais ça ne passe pas à l'échelle : le nombre de threads utiles est fixé par le nombre de systèmes, pas par le nombre de cœurs ; la charge est déséquilibrée (la physique peut prendre 6 ms et l'audio 0,5 ms) ; et les systèmes se synchronisent à chaque frame, donc s'attendent. On garde néanmoins des **threads dédiés** pour ce qui a des contraintes particulières : l'**audio** (échéance stricte, haute priorité), le **streaming** et le réseau (E/S bloquantes), et souvent le **thread de rendu / soumission GPU**.

## Le pipeline simulation / rendu

Pour que le rendu et la simulation travaillent **en même temps** sans se marcher dessus, on les décale d'une frame :

```
 temps ──────────────────────────────────────────────────────>
 thread jeu   : [ simu frame N   ][ simu frame N+1 ][ simu frame N+2 ]
 thread rendu :                   [ rendu frame N  ][ rendu frame N+1 ]
 GPU          :                                     [ GPU frame N    ]
```

Le thread de jeu produit pour chaque frame un **état de rendu** (*render state*, *render proxy* : transformations, matériaux, lumières, caméra) que le thread de rendu consomme pendant que la simulation calcule la frame suivante. On le transmet par **double ou triple buffering** (chapitre 5) ou par une **file de commandes** SPSC. Unreal Engine fonctionne ainsi (*Game Thread*, *Render Thread*, *RHI Thread*). Le prix : une à deux frames de **latence** supplémentaire entre l'entrée du joueur et l'image.

## Génération 2 : le job system

L'architecture moderne découpe **tout** le travail de la frame en petits **jobs** (quelques dizaines de microsecondes à quelques millisecondes) exécutés par un **pool de workers**, un par cœur. Ce n'est plus « un thread fait la physique », mais « la physique se découpe en 64 jobs que tous les cœurs exécutent ». C'est le parallélisme de **données** (chapitre 1), et c'est ce qui passe à l'échelle avec le nombre de cœurs.

Exemples : le job system de Naughty Dog (*The Last of Us Remastered*, *Uncharted 4*), Unity **C# Job System** et **DOTS**, Unreal **Task Graph** puis **UE::Tasks**, Frostbite (*Parallel Graphics in Frostbite*, Johan Andersson, 2009), Intel **TBB**, **enkiTS**, **Taskflow**.

---

# 6.2 Concevoir un job system

## Les briques

1. **Workers** : `hardware_concurrency() - 1` threads (le thread principal travaille aussi), créés **une seule fois** au démarrage, nommés, éventuellement épinglés sur console.
2. **Files de jobs** : une deque de vol de travail par worker (chapitre 5). Les jobs poussés par un worker vont dans sa propre deque ; les jobs soumis depuis un thread extérieur passent par une file MPSC ou MPMC à part.
3. **Jobs** : une fonction et ses données, **sans allocation** si possible (pool de jobs préalloué par frame, données copiées dans le job ou pointeurs vers des tableaux).
4. **Dépendances** : un moyen d'exprimer « ce job ne commence qu'après ceux-là ».
5. **Sommeil** : quand il n'y a plus de travail, les workers dorment (sémaphore, `atomic::wait`) au lieu de spinner, pour ne pas voler de cœurs aux autres threads du système (et à la batterie sur portable).

La démonstration [work_stealing_test.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/05_files/work_stealing_test.cpp) du chapitre 5 contient les briques 1 à 3.

## Les dépendances par compteurs

Plutôt que des `std::future` (allocation, mutex, blocage), les job systems utilisent un **compteur atomique** par groupe de jobs :

```cpp
struct Counter { std::atomic<int> remaining; };

// Lancer N jobs liés au même compteur
Counter physics_done{N};
for (int i = 0; i < N; ++i)
    job_system.push(Job{update_physics_chunk, i, &physics_done});
// À la fin de chaque job : physics_done.remaining.fetch_sub(1, std::memory_order_release);

// Attendre : au lieu de bloquer, le thread exécute d'autres jobs en attendant
while (physics_done.remaining.load(std::memory_order_acquire) > 0)
    job_system.run_one_job_or_yield();
```

Le point clé est la dernière boucle : **un worker qui attend ne dort pas, il exécute d'autres jobs**. Sinon, un job qui en attend d'autres immobiliserait un cœur entier. (Le `release` du `fetch_sub` et l'`acquire` du `load` publient les résultats des jobs : c'est le motif du chapitre 4.)

## Le graphe de tâches

En généralisant, la frame entière devient un **graphe orienté acyclique** (DAG) de tâches : chaque nœud est un job (ou un groupe de jobs), chaque arête une dépendance.

```
 entrées ──> gameplay ──> animation ──┬──> physique ──> transformations finales ──> préparation rendu
                    └───> IA ─────────┘                         └──> audio (positions des sources)
```

Le moteur lance un nœud dès que **tous ses parents** sont terminés (chaque nœud a un compteur de parents restants, décrémenté par chaque parent qui finit). L'enjeu devient alors le **chemin critique** : la plus longue chaîne de dépendances fixe la durée minimale de la frame, quel que soit le nombre de cœurs (c'est la partie séquentielle d'Amdahl, chapitre 1). Optimiser un moteur multithread, c'est d'abord **raccourcir le chemin critique**.

## Les pièges classiques

- **Granularité** : un job de 1 µs coûte plus cher à ordonnancer qu'à exécuter ; un job de 5 ms empêche d'équilibrer la charge. Visez quelques dizaines à quelques centaines de microsecondes, et découpez les boucles par **lots** (*batches*) plutôt qu'un job par élément.
- **Accès aux données** : deux jobs qui s'exécutent en parallèle ne doivent pas écrire les mêmes données. On structure les données (chapitre DOD de votre cours d'accélération matérielle) pour que chaque job écrive **sa** tranche, et on exprime les conflits par des dépendances plutôt que par des verrous. Unity DOTS vérifie même automatiquement les accès en lecture/écriture déclarés par chaque job.
- **Jobs qui bloquent** : un job qui fait une E/S ou attend un verrou immobilise un worker. Les E/S vont sur des threads dédiés.
- **False sharing** entre jobs qui écrivent des éléments voisins d'un même tableau : découpez sur des frontières de 64 octets.

---

# 6.3 Les fibres

## Le problème

Avec un job system à compteurs, un job qui doit attendre ses enfants **au milieu** de son code est embarrassant : soit il bloque son worker, soit il exécute d'autres jobs **sur la même pile** (et la pile grandit, et l'ordre d'exécution devient imprévisible). Il faudrait pouvoir **suspendre** le job, libérer le worker, et **reprendre** le job plus tard, éventuellement sur un autre worker.

## Fibres et changement de contexte en espace utilisateur

Une **fibre** est un fil d'exécution avec **sa propre pile**, comme un thread, mais **ordonnancé par le programme** et non par l'OS : on passe d'une fibre à l'autre explicitement (ordonnancement **coopératif**, chapitre 1). Changer de fibre revient à sauvegarder une poignée de registres et à changer de pointeur de pile : ~50 à 100 ns, sans appel système, contre plusieurs microsecondes pour un changement de contexte de thread.

```cpp
// API Win32
LPVOID main_fiber = ConvertThreadToFiber(nullptr);             // le thread devient une fibre
LPVOID job_fiber  = CreateFiber(64 * 1024, FiberProc, param);  // nouvelle fibre, pile de 64 Ko
SwitchToFiber(job_fiber);                                      // exécute la fibre jusqu'à ce qu'elle rende la main
DeleteFiber(job_fiber);
// Linux : ucontext (makecontext / swapcontext), ou une petite routine en assembleur ; Boost.Context
```

## Le job system de Naughty Dog (GDC 2015)

Christian Gyrling, *Parallelizing the Naughty Dog Engine Using Fibers* (GDC 2015), décrit le portage de *The Last of Us* sur PS4 :

- 6 workers, **un par cœur**, épinglés ;
- ~160 fibres préallouées (des pools de petites et de grandes piles) ;
- un job s'exécute **sur une fibre** ; quand il attend un compteur (`WaitForCounter`), sa fibre est mise dans une **liste d'attente**, et le worker prend une **autre fibre** pour exécuter un autre job ; quand le compteur atteint zéro, la fibre en attente est reprise par n'importe quel worker ;
- **tout** le moteur est un job, y compris le gameplay et le rendu, et les frames se chevauchent (le jeu calcule la frame N+1 pendant que le rendu prépare la N et que le GPU affiche la N-1).

Les fibres ont des pièges : le **stockage local de thread** (`thread_local`) devient faux, puisqu'une fibre peut reprendre sur un autre thread ; certains verrous de l'OS supposent qu'ils sont relâchés par le thread qui les a pris ; les débogueurs et profileurs les voient mal ; une pile trop petite déborde sans prévenir.

## Coroutines C++20

Les **coroutines** (`co_await`, `co_yield`, `co_return`) sont des fonctions qui peuvent se suspendre et reprendre, comme les fibres, mais **sans pile propre** (*stackless*) : le compilateur transforme la fonction en machine à états dont les variables locales vivent dans un *frame* alloué (souvent sur le tas, parfois optimisé). Elles sont plus légères que les fibres, mais on ne peut se suspendre **qu'au niveau de la coroutine elle-même**, pas au fond d'une fonction ordinaire qu'elle appelle.

C++20 ne fournit que le **mécanisme** : aucune bibliothèque de tâches. Il faut l'écrire soi-même, ou utiliser une bibliothèque (cppcoro, libunifex, concurrencpp, ou `std::execution` en C++26). En jeu, elles servent surtout au **gameplay asynchrone** (« attends 2 secondes, puis joue l'animation, puis attends la fin du dialogue ») et au chargement, plus rarement au cœur du job system.

| | Thread OS | Fibre | Coroutine C++20 |
|-|-----------|-------|-----------------|
| Ordonnancement | préemptif (OS) | coopératif (programme) | coopératif (programme) |
| Pile | propre (1 Mo) | propre (choisie : 16-256 Ko) | aucune (frame de la coroutine) |
| Changement | ~1-5 µs, appel système | ~50-100 ns | ~quelques ns |
| Suspension possible | partout | partout | seulement aux `co_await` de la coroutine |
| Parallélisme | oui | via les threads qui les exécutent | via les threads qui les exécutent |

---

# 6.4 Les algorithmes parallèles de la STL (C++17)

La plupart des algorithmes de `<algorithm>` et `<numeric>` acceptent une **politique d'exécution** en premier argument :

```cpp
#include <algorithm>
#include <execution>

std::sort(std::execution::par, v.begin(), v.end());
std::for_each(std::execution::par_unseq, particles.begin(), particles.end(),
              [](Particle& p) { p.position += p.velocity * dt; });
double total = std::reduce(std::execution::par, v.begin(), v.end(), 0.0);
std::transform_reduce(std::execution::par, a.begin(), a.end(), b.begin(), 0.0); // produit scalaire
```

| Politique | Signification |
|-----------|---------------|
| `seq` | séquentiel |
| `par` | parallèle sur plusieurs threads ; la fonction ne doit pas provoquer de data race |
| `par_unseq` | parallèle **et** vectorisé (SIMD) : la fonction ne doit même pas prendre de verrou |
| `unseq` (C++20) | vectorisé sur un seul thread |

C'est le moyen le plus simple de paralléliser une boucle de données indépendantes. Mais :

- sous **MSVC**, c'est disponible directement (pool de threads Windows) ; sous **GCC/Clang** (libstdc++), il faut lier **Intel TBB** (`-ltbb`), sinon l'exécution est séquentielle ;
- l'appel est **bloquant** et ne s'intègre pas au job system du moteur : il crée sa propre concurrence et peut entrer en compétition avec vos workers ;
- on ne contrôle ni la granularité, ni les threads utilisés.

Usage typique : outils, pipeline d'assets, prototypes, code hors frame. Dans le moteur, on écrit plutôt un `parallel_for` au-dessus de son propre job system.

---

# 6.5 Les systèmes temps réel

Windows, macOS et Linux sont des OS **généralistes** : ils ne garantissent ni l'ordre ni le délai d'exécution des threads. Un système d'exploitation **temps réel** (RTOS : FreeRTOS, Zephyr, VxWorks, QNX) offre au contraire des garanties strictes : à priorité égale, l'ordonnancement est prévisible, et une tâche de priorité plus haute qui devient prête **préempte immédiatement** une tâche de priorité plus basse. On peut alors garantir qu'une tâche critique s'exécutera dans un délai borné.

Exemple, [FreeRTOS](https://www.freertos.org) sur ESP32 (deux cœurs) :

```cpp
TaskHandle_t handle;
xTaskCreatePinnedToCore(
    audio_task,      // fonction de la tâche
    "audio",         // nom
    4096,            // taille de pile (en mots)
    nullptr,         // paramètre
    10,              // priorité (plus grand = plus prioritaire)
    &handle,
    1                // cœur sur lequel épingler la tâche
);
```

Quand on crée une tâche, on lui assigne un cœur et une priorité. Lorsque plusieurs tâches veulent s'exécuter sur le même cœur, la priorité s'applique **strictement**. Aucune autre tâche que celles du programme ne s'exécute (OS minimal) : c'est ainsi qu'on écrit des programmes réellement *time critical* (contrôle moteur, audio embarqué, instruments). C'est aussi dans ce monde que l'**inversion de priorité** (Mars Pathfinder, chapitre 1) et l'**héritage de priorité** des mutex sont des sujets quotidiens.

Les consoles sont entre les deux : un OS complet, mais des cœurs réservés au jeu et un ordonnanceur beaucoup plus prévisible que sur PC.

---

# 6.6 Outils : déboguer et profiler

## Déboguer

- **ThreadSanitizer** (`-fsanitize=thread`, Clang/GCC, Linux/macOS, WSL) : détecte les data races à l'exécution, **même quand elles ne provoquent aucun bug visible**, et indique les deux accès en conflit avec leur pile d'appels. C'est l'outil le plus important de ce cours. Coût : 5 à 15 fois plus lent, 5 à 10 fois plus de mémoire. Il n'existe pas (encore) de TSan pour MSVC : utilisez WSL ou Clang sous Linux pour vos tests de structures concurrentes. Le dossier [code](https://github.com/johannphilippe/gtech3_multithreading/tree/master/cours/code) se configure avec `-DMT_TSAN=ON`.
- **Visual Studio** : fenêtre *Threads* (liste des threads, nom, emplacement ; *Freeze* / *Thaw* pour forcer un entrelacement), fenêtre **Parallel Stacks** (toutes les piles d'appels d'un coup : l'outil pour comprendre un interblocage), *Parallel Watch*, points d'arrêt conditionnels sur l'identifiant de thread.
- **Static analysis** : les annotations de Clang (*Thread Safety Analysis*, `-Wthread-safety` : `GUARDED_BY(mutex)`, `REQUIRES(mutex)`) vérifient à la **compilation** qu'une donnée n'est accédée que sous son verrou. MSVC propose des annotations SAL similaires (`_Guarded_by_`, `_Requires_lock_held_`).
- **Assertions de propriété** : enregistrez l'identifiant du thread autorisé (« seul le thread de rendu appelle cette fonction », « un seul producteur ») et vérifiez-le en Debug. Peu coûteux, et attrape des bugs que rien d'autre n'attrape.

## Profiler

Un programme multithread lent est rarement lent parce qu'un calcul est lent : il est lent parce que des threads **attendent** (un verrou, un autre thread, une dépendance) ou parce que des cœurs sont **inoccupés**. Il faut donc un profileur qui montre une **ligne de temps** par thread.

- **Tracy** (open source) : profileur par instrumentation, temps réel, très utilisé en jeu. On annote les zones (`ZoneScoped;`), les verrous (`TracyLockable`), et on voit chaque thread sur une ligne de temps, les attentes de verrous, les frames. [github.com/wolfpld/tracy](https://github.com/wolfpld/tracy)
- **Superluminal** (Windows, commercial) : profileur par échantillonnage, montre les threads, leurs états (en exécution, en attente, prêt mais sans cœur libre) et **pourquoi** ils attendent.
- **PIX** (Windows / Xbox, gratuit) : captures de timing CPU et GPU, lignes de temps par cœur.
- **Visual Studio Concurrency Visualizer** (extension) et **Windows Performance Analyzer** (ETW) : lignes de temps des threads, changements de contexte, chaînes de blocage.
- **Intel VTune**, **AMD uProf** : contention de verrous, false sharing (accès *HITM* : une ligne trouvée modifiée dans le cache d'un autre cœur), efficacité du parallélisme.
- Sous Linux : `perf` (`perf c2c` pour le false sharing), `perf sched`.

Ce qu'on cherche sur une ligne de temps : des **trous** (cœurs inoccupés : manque de travail, dépendances trop sérialisées), des **attentes** de verrous longues ou fréquentes, un **chemin critique** dominé par un seul thread, et des jobs trop petits ou trop gros.

---

# 6.7 Proposition de projet de fin de module

Un projet qui reprend toutes les briques du cours dans un programme mesurable :

- un **job system** à vol de travail, avec dépendances par compteurs et workers qui dorment quand il n'y a pas de travail ;
- au moins une **file SPSC** pour communiquer avec un thread dédié (audio, chargement, log) ;
- une **démonstration** qui en tire parti (simulation de particules, boids, pathfinding de nombreux agents, génération procédurale...), avec un **avant / après mesuré** (temps de frame, nombre d'entités à 60 Hz) et une capture de profileur ;
- des tests de stress, et un passage sous ThreadSanitizer (via WSL ou Linux) ;
- un court rapport : architecture, justification des ordres mémoire, analyse du chemin critique au regard de la loi d'Amdahl.

---

# 6.8 Références

- Christian Gyrling, *Parallelizing the Naughty Dog Engine Using Fibers*, GDC 2015 : [GDC Vault](https://www.gdcvault.com/play/1022186/Parallelizing-the-Naughty-Dog-Engine)
- Johan Andersson, *Parallel Futures of a Game Engine*, DICE, 2010, et *Parallel Graphics in Frostbite*, SIGGRAPH 2009
- Jason Gregory, *Game Engine Architecture*, 3e éd. : chapitres *Parallelism and Concurrent Programming* et *The Game Loop and Real-Time Simulation*
- Stefan Reinalter, *Job System 2.0: Lock-Free Work Stealing* (série de 5 articles, Molecular Matters) : [blog.molecular-matters.com](https://blog.molecular-matters.com/2015/08/24/job-system-2-0-lock-free-work-stealing-part-1-basics/)
- Charles Bloom, série d'articles sur les job systems et le threading (cbloom rants)
- Unity, *C# Job System* : [docs.unity3d.com](https://docs.unity3d.com/Manual/JobSystem.html)
- Epic Games, *Tasks System* d'Unreal Engine : [dev.epicgames.com](https://dev.epicgames.com/documentation/en-us/unreal-engine/tasks-systems-in-unreal-engine)
- Bibliothèques : [enkiTS](https://github.com/dougbinks/enkiTS), [Taskflow](https://github.com/taskflow/taskflow), [oneTBB](https://github.com/oneapi-src/oneTBB), [marl](https://github.com/google/marl) (fibres, Google)
- Microsoft, *Fibers* : [learn.microsoft.com](https://learn.microsoft.com/en-us/windows/win32/procthread/fibers)
- Lewis Baker, série d'articles sur les coroutines C++ : [lewissbaker.github.io](https://lewissbaker.github.io/)
- cppreference, *Execution policies* : [en.cppreference.com](https://en.cppreference.com/w/cpp/algorithm/execution_policy_tag_t)
- Clang, *Thread Safety Analysis* : [clang.llvm.org](https://clang.llvm.org/docs/ThreadSafetyAnalysis.html)
- FreeRTOS : [freertos.org](https://www.freertos.org)
