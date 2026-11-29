---
title: 2 - Créer et gérer des threads (Win32 et STL)
author: Johann Philippe
---

# 2. Créer et gérer des threads : Win32 et STL

> On passe à la pratique : créer un thread, lui passer des données, l'attendre, l'arrêter proprement, récupérer un résultat. On le fait deux fois : avec l'**API Win32**, parce que c'est ce qu'utilisent les moteurs sous Windows et ce qui se cache sous la STL de MSVC, puis avec la **STL** (`std::thread`, `std::jthread`, `std::async`), qui est portable (Windows, Linux, macOS, consoles).
> Code de démonstration : [code/02_threads](https://github.com/johannphilippe/gtech3_multithreading/tree/master/cours/code/02_threads).

## Objectifs de la partie

À la fin, vous devez savoir :

1. Créer un thread avec `CreateThread` et avec `std::thread`, lui passer des paramètres, l'attendre, fermer ses ressources.
2. Expliquer les règles de **durée de vie** : qui possède les données qu'utilise un thread, et quand elles sont détruites.
3. Utiliser `std::jthread` et le mécanisme d'**annulation coopérative** (`std::stop_token`).
4. Récupérer un résultat ou une exception avec `std::future`, `std::promise`, `std::async`, `std::packaged_task`.
5. Utiliser le **stockage local de thread** (`thread_local`, `TlsAlloc`).
6. Connaître (et savoir quand ne pas toucher) la priorité et l'affinité des threads.

---

# 2.1 Le cycle de vie d'un thread

Quelle que soit l'API, un thread passe par les mêmes étapes :

```
   création ──> prêt ──> en exécution ──> terminé ──> ressources libérées
                  ^          |    ^
                  |          v    |
                  └──── bloqué / endormi   (verrou, Sleep, E/S, wait)
```

1. **Création** : l'OS alloue une pile (1 Mo par défaut sous Windows, 8 Mo sous Linux), un contexte (registres) et un identifiant.
2. **Exécution** : le thread exécute sa **fonction d'entrée** (*entry point*). L'ordonnanceur le fait passer de *prêt* à *en exécution* et inversement, sans prévenir.
3. **Fin** : la fonction d'entrée retourne. C'est la **seule** manière propre de terminer un thread.
4. **Récupération** : un autre thread doit **attendre** la fin (*join*) et libérer les ressources. Un thread terminé mais jamais attendu garde ses ressources (sous Windows, tant que le `HANDLE` est ouvert).

Une règle traverse tout ce chapitre : **un thread ne doit jamais survivre aux données qu'il utilise**. C'est la source numéro un de crashs « aléatoires ».

---

# 2.2 L'API Win32

## `CreateThread`

```cpp
HANDLE CreateThread(
    LPSECURITY_ATTRIBUTES  lpThreadAttributes, // nullptr : sécurité par défaut, handle non héritable
    SIZE_T                 dwStackSize,        // 0 : taille de pile par défaut (1 Mo)
    LPTHREAD_START_ROUTINE lpStartAddress,     // fonction d'entrée : DWORD WINAPI f(LPVOID)
    LPVOID                 lpParameter,        // pointeur passé tel quel à la fonction d'entrée
    DWORD                  dwCreationFlags,    // 0 : démarre tout de suite ; CREATE_SUSPENDED : suspendu
    LPDWORD                lpThreadId          // reçoit l'identifiant du thread (ou nullptr)
);
```

- La fonction d'entrée a **toujours** la signature `DWORD WINAPI f(LPVOID param)`. Pour passer plusieurs valeurs, on passe un pointeur vers une `struct`.
- La fonction renvoie un **`HANDLE`** : une poignée vers un objet noyau. Elle sert à attendre le thread, le suspendre, changer sa priorité... et elle **doit être fermée** avec `CloseHandle`, même si le thread est terminé.
- En cas d'échec, `CreateThread` renvoie `nullptr` ; `GetLastError()` donne la raison.

**`CreateThread` ou `_beginthreadex` ?** La CRT (la bibliothèque C de MSVC) conserve un état par thread (`errno`, `strtok`...). Historiquement, il fallait utiliser `_beginthreadex` (`<process.h>`) pour qu'il soit correctement initialisé et libéré. Avec la CRT universelle moderne (Visual Studio 2015+), `CreateThread` ne fuit plus, mais `_beginthreadex` reste le choix recommandé dans du code qui utilise la CRT. C'est d'ailleurs lui qu'appelle `std::thread` sous MSVC.

## Attendre un thread : `WaitForSingleObject`

```cpp
DWORD WaitForSingleObject(HANDLE hHandle, DWORD dwMilliseconds); // INFINITE : sans limite
DWORD WaitForMultipleObjects(DWORD nCount, const HANDLE* lpHandles,
                             BOOL bWaitAll, DWORD dwMilliseconds); // 64 handles maximum
```

Un `HANDLE` de thread devient **signalé** quand le thread se termine. `WaitForSingleObject` bloque le thread appelant jusque-là (ou jusqu'au timeout). Valeurs de retour : `WAIT_OBJECT_0` (le thread est terminé), `WAIT_TIMEOUT`, `WAIT_FAILED`. Ces fonctions d'attente servent pour **tous** les objets noyau : threads, processus, mutex, events, sémaphores (chapitre 3).

**Attention** : la valeur de retour de `WaitForSingleObject` n'est pas le code de sortie du thread. Pour ça :

```cpp
BOOL GetExitCodeThread(HANDLE hThread, LPDWORD lpExitCode); // STILL_ACTIVE (259) si le thread tourne encore
```

## Exemple complet

```cpp
#include <windows.h>
#include <cstdio>

struct ThreadParams
{
    int id;
    int iterations;
};

DWORD WINAPI ThreadRoutine(LPVOID param)
{
    auto* p = static_cast<ThreadParams*>(param);
    long long sum = 0;
    for (int i = 0; i < p->iterations; ++i)
        sum += i;
    std::printf("[thread %d] sum=%lld\n", p->id, sum);
    return static_cast<DWORD>(p->id); // code de sortie
}

int main()
{
    ThreadParams params{1, 1'000'000}; // vit plus longtemps que le thread : on l'attend avant la fin de main

    DWORD thread_id = 0;
    HANDLE thread = CreateThread(nullptr, 0, ThreadRoutine, &params, 0, &thread_id);
    if (thread == nullptr)
    {
        std::printf("CreateThread a echoue : %lu\n", GetLastError());
        return 1;
    }

    // Sans cette attente, main retourne, le processus se termine et le thread est tué en plein travail.
    WaitForSingleObject(thread, INFINITE);

    DWORD exit_code = 0;
    GetExitCodeThread(thread, &exit_code);
    std::printf("exit code : %lu\n", exit_code);

    CloseHandle(thread); // toujours
}
```

Version plus complète (plusieurs threads, création suspendue, nom, TLS) : [win32_threads.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/02_threads/win32_threads.cpp).

## Terminer un thread

- **La bonne façon** : la fonction d'entrée retourne. Pour demander à un thread de s'arrêter, on lui envoie un signal qu'il vérifie régulièrement : un `std::atomic<bool>`, un *event* Win32 (chapitre 3), ou un `stop_token` (section 2.4).
- `ExitThread(code)` : termine le thread **appelant** immédiatement. Les destructeurs C++ des objets de la pile **ne sont pas appelés**. À éviter en C++.
- `TerminateThread(handle, code)` : tue un **autre** thread de force. Ne l'utilisez jamais : le thread peut détenir un verrou (y compris celui du tas : plus aucune allocation possible dans le processus), être au milieu d'une écriture, et sa pile n'est pas libérée. La documentation Microsoft la qualifie elle-même de « dangerous function ».

## Suspendre et reprendre

```cpp
DWORD SuspendThread(HANDLE hThread); // renvoie le compteur de suspension précédent, (DWORD)-1 en cas d'échec
DWORD ResumeThread(HANDLE hThread);  // décrémente le compteur ; le thread repart quand il atteint 0
```

Un thread créé avec `CREATE_SUSPENDED` démarre avec un compteur à 1. C'est utile pour configurer le thread (nom, priorité, affinité) **avant** qu'il ne s'exécute. En revanche, **ne suspendez jamais un thread en cours d'exécution pour le synchroniser** : il peut être suspendu en tenant un verrou, et c'est l'interblocage assuré. `SuspendThread` est fait pour les débogueurs et les profileurs.

## Nommer les threads

```cpp
SetThreadDescription(thread, L"Audio");                // Windows 10 1607+
SetThreadDescription(GetCurrentThread(), L"Worker 3"); // depuis le thread lui-même
```

Le nom apparaît dans le débogueur de Visual Studio (fenêtre *Threads*), dans PIX, Superluminal, Tracy, les dumps de crash. Dans un moteur avec 30 threads, **nommez-les tous** : c'est gratuit et ça change la vie en débogage.

## Identifiants

`GetCurrentThreadId()` renvoie l'identifiant (`DWORD`) du thread appelant ; `GetCurrentThread()` renvoie un **pseudo-handle** (une constante qui veut dire « moi »), qu'il ne faut pas transmettre à un autre thread.

---

# 2.3 `std::thread` (C++11)

## Créer un thread

`std::thread` (`<thread>`) prend **n'importe quel appelable** et ses arguments. Le thread démarre **immédiatement** dans le constructeur.

```cpp
#include <thread>

void task(int a, double b);
struct Worker { void run(int iterations); };

std::thread t1(task, 12, 1.53);                       // fonction libre + arguments
std::thread t2([] { /* ... */ });                     // lambda
Worker w;
std::thread t3(&Worker::run, &w, 100);                // méthode : pointeur sur membre, puis l'objet
```

## Le piège des arguments : copie par défaut

Les arguments sont **copiés** (ou déplacés) dans un stockage interne au thread, **même si la fonction prend une référence**. Pour passer une vraie référence, il faut l'envelopper dans `std::ref` ou `std::cref` :

```cpp
void fill(std::vector<int>& out);

std::vector<int> v;
std::thread t(fill, v);            // ne compile pas : on ne lie pas une copie temporaire à une référence non-const
std::thread t(fill, std::ref(v));  // correct : le thread modifie v
```

Ce comportement est voulu : il force à écrire explicitement qu'on partage une donnée avec un autre thread. **Avec `std::ref` ou une lambda qui capture par référence `[&]`, c'est à vous de garantir que la donnée vit plus longtemps que le thread.** Exemple de bug classique :

```cpp
std::thread start_loading()
{
    std::string path = "level1.pak";
    return std::thread([&] { load(path); }); // BUG : path est détruit au retour de la fonction
}                                            // le thread lit une chaîne détruite
```

Correction : capturer **par valeur** (`[path]` ou `[path = std::move(path)]`).

## `join`, `detach`, `joinable`

- `t.join()` : bloque jusqu'à la fin du thread (l'équivalent de `WaitForSingleObject` + `CloseHandle`). Après, `t` n'est plus associé à aucun thread.
- `t.detach()` : sépare l'objet `std::thread` du thread réel, qui continue seul. On ne peut plus l'attendre. À la fin de `main`, le processus se termine et les threads détachés sont tués en plein travail.
- `t.joinable()` : vrai si `t` est associé à un thread qui n'a été ni joint ni détaché.

**Règle stricte** : si un `std::thread` est détruit alors qu'il est encore `joinable()`, son destructeur appelle **`std::terminate()`** : le programme s'arrête. Il faut donc *toujours* appeler `join` ou `detach` avant la destruction, **y compris quand une exception est levée** entre la création et le `join` :

```cpp
std::thread t(work);
do_something_that_may_throw(); // si ça lève : t est détruit joinable -> std::terminate
t.join();
```

C'est exactement le problème que `std::jthread` résout (section 2.4).

## `std::thread` est déplaçable, pas copiable

Un thread a **un seul propriétaire**. On peut le déplacer (le mettre dans un `std::vector`, le retourner d'une fonction), pas le copier :

```cpp
std::vector<std::thread> pool;
for (int i = 0; i < 8; ++i)
    pool.emplace_back(work, i);
for (auto& t : pool)
    t.join();
```

## Informations utiles

```cpp
unsigned n = std::thread::hardware_concurrency(); // nombre de threads matériels (0 si inconnu)
std::thread::id id = std::this_thread::get_id(); // identifiant du thread courant (comparable, hachable)
std::this_thread::sleep_for(std::chrono::milliseconds(10));
std::this_thread::sleep_until(deadline);
std::this_thread::yield();                        // "je laisse ma place si quelqu'un attend"
t.native_handle();                                // HANDLE sous Windows, pthread_t sous Linux
```

`native_handle()` est le pont entre les deux mondes : pour nommer un `std::thread` ou changer sa priorité, on appelle l'API de l'OS sur son handle natif.

Sur la précision de `sleep_for` : sous Windows, la granularité par défaut du timer système est d'environ 1 à 15,6 ms. `sleep_for(1ms)` peut dormir 15 ms. Ne comptez jamais sur `sleep` pour cadencer quelque chose de précis (et encore moins pour « synchroniser » deux threads).

Démonstration : [std_thread_basics.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/02_threads/std_thread_basics.cpp).

## Correspondance Win32 / STL

| Win32 | STL |
|-------|-----|
| `CreateThread` / `_beginthreadex` | constructeur de `std::thread` |
| `WaitForSingleObject(h, INFINITE)` + `CloseHandle` | `t.join()` |
| `CloseHandle` sans attendre | `t.detach()` |
| `GetExitCodeThread` | `std::future::get()` (section 2.5) |
| `GetCurrentThreadId` | `std::this_thread::get_id()` |
| `Sleep(ms)` | `std::this_thread::sleep_for` |
| `SwitchToThread` | `std::this_thread::yield()` |
| `GetSystemInfo` / `GetLogicalProcessorInformationEx` | `std::thread::hardware_concurrency()` |
| `TlsAlloc` / `TlsGetValue` | `thread_local` (section 2.6) |
| `SetThreadPriority`, `SetThreadAffinityMask`, `SetThreadDescription` | pas d'équivalent : `native_handle()` + API de l'OS |

---

# 2.4 `std::jthread` et l'annulation coopérative (C++20)

## Un thread qui se joint tout seul

`std::jthread` (*joining thread*) est un `std::thread` dont le destructeur **demande l'arrêt puis fait `join()`** au lieu d'appeler `std::terminate`. C'est le RAII appliqué aux threads : plus d'oubli, plus de problème avec les exceptions.

```cpp
{
    std::jthread t(work);
    do_something_that_may_throw(); // si ça lève, le destructeur de t attend la fin du thread
}                                  // join automatique ici
```

**Utilisez `std::jthread` par défaut.** `std::thread` n'a plus d'intérêt dans du code neuf, sauf contrainte de compatibilité (C++17).

## Demander à un thread de s'arrêter

On ne tue pas un thread : on lui **demande** de s'arrêter, et c'est lui qui vérifie régulièrement s'il doit le faire. C'est l'**annulation coopérative**. Avant C++20, on l'écrivait à la main avec un `std::atomic<bool>`. `std::jthread` l'intègre :

- si la fonction du thread prend un **`std::stop_token`** en premier paramètre, `jthread` lui en fournit un automatiquement ;
- `t.request_stop()` (ou le destructeur) positionne la demande d'arrêt ;
- le thread teste `st.stop_requested()`.

```cpp
std::jthread worker([](std::stop_token st) {
    while (!st.stop_requested())
    {
        process_next_chunk();
    }
    // nettoyage, puis retour : le thread se termine proprement
});

// ... plus tard, ou implicitement dans le destructeur :
worker.request_stop();
```

Les trois classes du mécanisme (`<stop_token>`) :

| Classe | Rôle |
|--------|------|
| `std::stop_source` | **émet** la demande d'arrêt (`request_stop()`). `jthread` en possède une (`get_stop_source()`). On peut en créer pour annuler un groupe de tâches. |
| `std::stop_token` | **observe** la demande (`stop_requested()`). Copiable, léger, se passe aux fonctions. |
| `std::stop_callback` | enregistre une fonction appelée **au moment** de la demande d'arrêt (dans le thread qui appelle `request_stop`). Utile pour débloquer une attente : fermer un socket, signaler une condition. |

## Interrompre une attente

Un thread qui dort sur une variable de condition ne voit pas la demande d'arrêt. `std::condition_variable_any` accepte un `stop_token` : l'attente se termine dès que le prédicat est vrai **ou** que l'arrêt est demandé, sans qu'on ait besoin d'appeler `notify` :

```cpp
std::mutex m;
std::condition_variable_any cv;
std::queue<Job> jobs;

std::jthread consumer([&](std::stop_token st) {
    std::unique_lock lock(m);
    while (cv.wait(lock, st, [&] { return !jobs.empty(); })) // false si arrêt demandé
    {
        Job j = std::move(jobs.front());
        jobs.pop();
        lock.unlock();
        run(j);
        lock.lock();
    }
});
```

Démonstration complète : [jthread_stop.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/02_threads/jthread_stop.cpp). Les variables de condition elles-mêmes sont expliquées au chapitre 3.

---

# 2.5 Récupérer un résultat : futures et promesses

Un thread ne « retourne » rien à celui qui l'a créé : la valeur de retour de la fonction passée à `std::thread` est ignorée. Pour récupérer un résultat, la STL fournit un **canal à usage unique** : une **promesse** (`std::promise`, le côté écriture) et un **futur** (`std::future`, le côté lecture), partageant un *état partagé* alloué sur le tas.

```
 thread producteur                     thread consommateur
 std::promise<T> ──── état partagé ──── std::future<T>
   set_value(v)       (valeur ou          get()  -> bloque jusqu'à la valeur,
   set_exception(e)    exception)                    puis la renvoie (ou relance l'exception)
```

## `std::async`

La façon la plus simple de lancer un calcul et d'en récupérer le résultat :

```cpp
#include <future>

std::future<long long> f = std::async(std::launch::async, partial_sum, std::cref(data), 0, half);
long long other_half = partial_sum(data, half, data.size()); // on travaille en parallèle
long long total = f.get() + other_half;                     // get() attend si nécessaire
```

Trois pièges :

1. **Toujours préciser `std::launch::async`.** Sans politique, l'implémentation peut choisir `std::launch::deferred` : la fonction s'exécute alors... **au moment du `get()`, dans le thread appelant**. Aucun parallélisme.
2. **Le destructeur d'un `std::future` issu de `std::async` bloque** jusqu'à la fin de la tâche. `std::async(std::launch::async, f);` sans garder le résultat n'est donc **pas** du *fire-and-forget* : le temporaire est détruit tout de suite, et la ligne attend la fin de `f`.
3. `get()` ne peut être appelé **qu'une seule fois** (la valeur est déplacée). Pour plusieurs lecteurs : `std::shared_future` (`f.share()`).

## `std::promise`

Quand la valeur est produite « au milieu » d'un thread, et pas comme valeur de retour :

```cpp
std::promise<Texture*> p;
std::future<Texture*> f = p.get_future();

std::jthread loader([&p] {
    Texture* t = load_texture("hero.dds");
    p.set_value(t);       // réveille celui qui attend dans get()
    // ... le thread peut continuer à faire autre chose
});

Texture* t = f.get();
```

## Les exceptions traversent les threads

Une exception qui sort de la fonction d'un `std::thread` appelle `std::terminate`. Avec un future, elle est **capturée** dans l'état partagé et **relancée** par `get()` dans le thread qui attend :

```cpp
auto f = std::async(std::launch::async, [] { throw std::runtime_error("fichier introuvable"); return 0; });
try { f.get(); }
catch (const std::exception& e) { /* on la récupère ici, dans le thread principal */ }
```

## `std::packaged_task`

Une fonction emballée avec son futur. On la crée à un endroit, on l'exécute ailleurs (typiquement : la file d'un pool de threads) :

```cpp
std::packaged_task<int(int, int)> task([](int a, int b) { return a * b; });
std::future<int> result = task.get_future();
job_queue.push(std::move(task)); // un worker l'exécutera : task(6, 7)
// ...
int v = result.get();
```

## Ce qu'on en pense en moteur

Les futures de la STL sont pratiques pour des outils, des chargements ponctuels, des tests. Dans le cœur d'un moteur, on les utilise peu : chaque `std::future` alloue un état partagé sur le tas, contient un mutex et une variable de condition, et `get()` **bloque** le thread (un worker de job system qui bloque, c'est un cœur perdu). Les job systems utilisent à la place des **compteurs** atomiques de dépendances (chapitre 6).

Démonstration : [async_future.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/02_threads/async_future.cpp).

---

# 2.6 Le stockage local de thread (TLS)

Une variable **locale au thread** existe en un exemplaire **par thread** : chaque thread lit et écrit sa propre copie, sans aucune synchronisation.

## `thread_local` (C++11)

```cpp
thread_local int worker_index = -1;            // une copie par thread, initialisée à la première utilisation
thread_local std::mt19937 rng{std::random_device{}()}; // un générateur aléatoire par thread : pas de verrou
thread_local LinearAllocator frame_allocator;  // un allocateur temporaire par thread
```

- Durée de vie : créée au premier accès dans chaque thread (ou au démarrage du thread), **détruite à la fin du thread**.
- Utilisations typiques en moteur : index du worker courant, allocateur de frame par thread, buffers de profiling, générateurs aléatoires, cache d'un résultat coûteux.
- Coût : un accès `thread_local` est un peu plus cher qu'une globale (une indirection via un registre de segment, `gs` sous Windows x64, `fs` sous Linux), mais bien moins cher qu'un verrou.
- Piège : un pointeur vers une variable `thread_local` passé à un autre thread désigne la copie **du thread d'origine**, qui sera détruite avec lui.

Démonstration : [thread_local_demo.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/02_threads/thread_local_demo.cpp).

## L'API Win32 : `TlsAlloc`

Avant `thread_local`, et toujours utile pour du code C ou des DLL chargées dynamiquement :

```cpp
DWORD  TlsAlloc();                                   // réserve un index (une "case" dans chaque thread)
BOOL   TlsSetValue(DWORD index, LPVOID value);       // écrit la case du thread appelant
LPVOID TlsGetValue(DWORD index);                     // lit la case du thread appelant
BOOL   TlsFree(DWORD index);                         // libère l'index
```

Chaque case contient un `LPVOID` : pour stocker plusieurs choses, on y range un pointeur vers une `struct` allouée par thread (et c'est au thread de la libérer avant de se terminer). Le nombre d'index est limité (1088 par processus).

## Exercice : *Whack-a-thread*

Créer un jeu console qui fait apparaître des threads aléatoirement ; le joueur doit appuyer sur la bonne touche pour les « tuer ».

- Chaque thread apparaît avec une durée de vie aléatoire (de 0,5 à quelques secondes) et une touche aléatoire (différente à chaque fois) qu'il affiche.
- Si le joueur appuie à temps, le thread se termine **proprement** (pas de `TerminateThread` !) et le joueur gagne un point ; sinon il en perd un.
- Un réglage de difficulté fait apparaître les threads plus vite et pour moins longtemps.
- Version 1 en Win32 (`CreateThread`, events ou `std::atomic` pour l'arrêt), version 2 avec `std::jthread` et `stop_token`. Comparez la quantité de code et le nombre de bugs possibles.
- Bonus : nommer chaque thread, et observer leur apparition dans la fenêtre *Threads* du débogueur de Visual Studio.

---

# 2.7 Priorité et affinité

## La priorité des threads (Win32)

Sous Windows, la priorité effective d'un thread (de 0 à 31) combine la **classe de priorité du processus** et la **priorité relative du thread** :

```cpp
BOOL SetPriorityClass(HANDLE hProcess, DWORD dwPriorityClass);
// IDLE_PRIORITY_CLASS, BELOW_NORMAL_..., NORMAL_..., ABOVE_NORMAL_..., HIGH_..., REALTIME_PRIORITY_CLASS

BOOL SetThreadPriority(HANDLE hThread, int nPriority);
// THREAD_PRIORITY_IDLE, _LOWEST, _BELOW_NORMAL, _NORMAL, _ABOVE_NORMAL, _HIGHEST, _TIME_CRITICAL
```

- [SetThreadPriority](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreadpriority), [SetPriorityClass](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setpriorityclass), [Scheduling Priorities](https://learn.microsoft.com/en-us/windows/win32/procthread/scheduling-priorities).
- L'ordonnanceur exécute toujours un thread prêt de la plus haute priorité ; les priorités dynamiques (*boosts*) aident les threads qui viennent de se réveiller ou la fenêtre au premier plan.

**On touche rarement à la priorité.** Les cas légitimes dans un jeu :

- **thread audio** : priorité haute (`THREAD_PRIORITY_TIME_CRITICAL`, ou mieux, le service MMCSS : `AvSetMmThreadCharacteristics(L"Pro Audio", ...)`), parce qu'un buffer audio manqué s'entend ;
- **threads de fond** (streaming, compression, compilation de shaders) : priorité *basse*, pour ne pas voler de temps aux threads de la frame.

Ne mettez jamais un thread de calcul en `TIME_CRITICAL` ou un processus en `REALTIME_PRIORITY_CLASS` « pour aller plus vite » : il peut affamer les threads du système (entrées, pilotes) et figer la machine. Et souvenez-vous de l'**inversion de priorité** (chapitre 1) : un thread prioritaire qui attend un verrou détenu par un thread de fond ne va pas plus vite que lui.

## L'affinité

```cpp
DWORD_PTR SetThreadAffinityMask(HANDLE hThread, DWORD_PTR mask);  // bit i = cœur logique i autorisé
BOOL SetThreadIdealProcessor(...);                                  // préférence, pas une contrainte
```

L'affinité **épingle** un thread sur certains cœurs. Sur console (cœurs fixes, OS minimal), les moteurs épinglent souvent un worker par cœur. Sur PC, c'est généralement une **mauvaise idée** : vous ne savez pas ce que font les autres programmes, ni quels cœurs sont des cœurs *P* ou *E*, ni lesquels partagent un cache L3. Laissez l'ordonnanceur faire, sauf mesure qui prouve le contraire.

---

# 2.8 Et ailleurs : POSIX

Sous Linux, macOS, et sur la plupart des consoles, l'API native est **pthreads** (`<pthread.h>`). Les concepts sont les mêmes, et `std::thread` l'utilise sous le capot :

| Win32 | pthreads |
|-------|----------|
| `CreateThread` | `pthread_create` |
| `WaitForSingleObject` + `CloseHandle` | `pthread_join` |
| `CloseHandle` sans attendre | `pthread_detach` |
| `SetThreadDescription` | `pthread_setname_np` |
| `TlsAlloc` / `TlsGetValue` | `pthread_key_create` / `pthread_getspecific` |
| `SetThreadPriority` | `pthread_setschedparam` |

C'est la raison d'être de la STL : écrire `std::jthread` une fois, compiler partout, et ne descendre à l'API native que pour ce que la STL ne couvre pas (nom, priorité, affinité).

---

# 2.9 Pièges et questions fréquentes

- **« Mon programme crashe à la fermeture. »** Un thread détaché (ou jamais attendu) utilise encore des globales ou des objets détruits par la fin de `main`. Rejoignez tous vos threads avant de détruire ce qu'ils utilisent.
- **« `std::terminate` appelé sans raison. »** Un `std::thread` détruit sans `join`/`detach`, ou une exception sortie de la fonction d'un thread. Passez à `std::jthread` ; capturez les exceptions dans le thread ou utilisez un future.
- **« Mon thread ne voit pas la modification de mon `bool stop`. »** Data race : le compilateur garde la valeur dans un registre. Utilisez `std::atomic<bool>` ou un `stop_token`.
- **« J'ai passé une référence, mais le thread modifie une copie. »** Les arguments de `std::thread` sont copiés : `std::ref`.
- **« Mon `std::async` ne s'exécute pas en parallèle. »** Politique par défaut, ou future détruit immédiatement : `std::launch::async` et gardez le future.
- **« Je crée un thread par tâche. »** Créer un thread coûte des dizaines de microsecondes et 1 Mo de pile réservée. Au-delà de quelques threads longue durée, utilisez un pool (chapitre 3, exercice SafeQueue, et chapitre 6).

---

# 2.10 Références

- Microsoft, *Processes and Threads* (Win32) : [learn.microsoft.com](https://learn.microsoft.com/en-us/windows/win32/procthread/processes-and-threads)
- Microsoft, *CreateThread* : [learn.microsoft.com](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createthread)
- Microsoft, *Thread Local Storage* : [learn.microsoft.com](https://learn.microsoft.com/en-us/windows/win32/procthread/thread-local-storage)
- cppreference, *Concurrency support library* : [en.cppreference.com](https://en.cppreference.com/w/cpp/thread)
- cppreference, `std::jthread` : [en.cppreference.com](https://en.cppreference.com/w/cpp/thread/jthread)
- Nicolai Josuttis, *C++20 - The Complete Guide*, 2022 : chapitres sur `jthread` et `stop_token`
- Anthony Williams, *C++ Concurrency in Action*, 2e éd. : chapitres 2 (gérer les threads) et 4 (futures)
- Raymond Chen, *The Old New Thing* (blog), nombreux articles sur `TerminateThread`, `SuspendThread` et pourquoi ne pas s'en servir
