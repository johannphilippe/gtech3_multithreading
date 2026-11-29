---
title: 3 - Synchronisation par verrous
author: Johann Philippe
---

# 3. Synchronisation par verrous

> Le problème central du multithreading est le partage de la mémoire. Ce chapitre présente la première famille de solutions, la plus simple et la plus utilisée : les **verrous** (*locks*), et les outils pour **attendre** efficacement (variables de condition, sémaphores, barrières). Pour chaque outil, on donne la version **STL** (portable) et la version **Win32**.
> Code de démonstration : [code/03_verrous](https://github.com/johannphilippe/gtech3_multithreading/tree/master/cours/code/03_verrous).

## Objectifs de la partie

À la fin, vous devez savoir :

1. Protéger une donnée partagée avec `std::mutex` et les gardes RAII (`lock_guard`, `unique_lock`, `scoped_lock`, `shared_lock`).
2. Expliquer la différence entre **attente active** (spin) et **attente passive** (sommeil), et ce que fait réellement un mutex.
3. Choisir entre mutex, `shared_mutex`, sémaphore, `latch`, `barrier`, et leurs équivalents Win32 (`CRITICAL_SECTION`, `SRWLOCK`, events).
4. Utiliser correctement une **variable de condition** : prédicat, réveils intempestifs, notifications perdues.
5. **Éviter les interblocages** par conception.
6. Écrire une **file thread-safe** bloquante, base de tout pool de threads.

---

# 3.1 Principe d'un verrou

Un verrou garantit l'**exclusion mutuelle** : entre `lock()` et `unlock()`, un seul thread s'exécute. Le code entre les deux est la **section critique**.

```cpp
std::mutex m;
int shared_counter = 0; // protégé par m : TOUT accès doit se faire sous m

void increment()
{
    m.lock();
    ++shared_counter; // section critique
    m.unlock();
}
```

Un verrou fait **deux** choses, et la seconde est souvent oubliée :

1. **Exclusion** : un seul thread à la fois dans la section critique.
2. **Visibilité / ordre** : `unlock()` est une opération de **libération** (*release*), le `lock()` suivant est une **acquisition** (*acquire*). Tout ce que le thread A a écrit avant `unlock()` est **visible** par le thread B après son `lock()` (relation *happens-before*, chapitre 1). C'est ce qui rend le code sous verrou « séquentiellement cohérent » sans que vous ayez à penser au réordonnancement.

**Une donnée est protégée par un verrou si et seulement si *tous* ses accès, lectures comprises, se font sous ce verrou.** Protéger les écritures et lire sans verrou « parce que c'est juste une lecture », c'est une data race.

## Attente active, attente passive

Que fait un thread qui essaie de prendre un verrou déjà pris ?

- **Attente active** (*spin*, *busy waiting*) : il reboucle sur une instruction atomique jusqu'à ce que le verrou se libère. Réactif (quelques dizaines de nanosecondes), mais il brûle un cœur pendant ce temps, et il est catastrophique si le détenteur du verrou a été suspendu par l'OS.
- **Attente passive** (*blocking*, *sleeping*) : il demande à l'OS de l'endormir jusqu'à la libération du verrou. Il ne consomme rien, mais s'endormir et se réveiller passe par le noyau : quelques **microsecondes**, plus un changement de contexte.

Tous les mutex modernes sont **hybrides** : un chemin rapide sans appel système (une instruction atomique quand le verrou est libre : ~20 ns), un peu de spin, puis le sommeil via une primitive du noyau (`WaitOnAddress` / *keyed events* sous Windows, `futex` sous Linux).

---

# 3.2 Les verrous de la STL

## `std::mutex` et les gardes RAII

On n'appelle presque jamais `lock()` / `unlock()` à la main : si une exception est levée ou qu'on fait un `return` au milieu, le verrou n'est jamais relâché, et le programme se fige au prochain `lock()`. On utilise une **garde** (*lock guard*) : un objet qui verrouille dans son constructeur et déverrouille dans son destructeur.

```cpp
#include <mutex>

std::mutex m;

void safe_increment()
{
    std::lock_guard lock(m);   // lock() ici
    ++shared_counter;
}                              // unlock() ici, même en cas d'exception
```

| Garde | Usage |
|-------|-------|
| `std::lock_guard` | la plus simple : verrouille pour toute la portée. Ni copiable, ni déplaçable, pas de déverrouillage anticipé. |
| `std::unique_lock` | plus flexible : `unlock()` / `lock()` en cours de route, verrouillage différé (`std::defer_lock`), `try_lock`, timeout, déplaçable. **Obligatoire avec les variables de condition.** |
| `std::scoped_lock` (C++17) | verrouille **plusieurs** mutex d'un coup, **sans interblocage** (section 3.5). Avec un seul mutex, équivaut à `lock_guard`. C'est le choix par défaut moderne. |
| `std::shared_lock` | verrouillage **partagé** (lecture) d'un `std::shared_mutex`. |

```cpp
std::unique_lock lock(m, std::defer_lock); // pas encore verrouillé
if (lock.try_lock()) { /* ... */ }

std::unique_lock lock2(m);
prepare();
lock2.unlock();     // relâcher pendant un calcul long qui n'a pas besoin du verrou
heavy_compute();
lock2.lock();
```

## Les variantes de mutex

| Type | Particularité |
|------|---------------|
| `std::mutex` | le mutex standard. Non récursif : le reprendre dans le même thread est un comportement indéfini (en pratique : interblocage). |
| `std::recursive_mutex` | le même thread peut le reprendre plusieurs fois (il doit le relâcher autant de fois). Souvent le signe d'une conception floue (« je ne sais plus si j'ai déjà le verrou »). |
| `std::timed_mutex` | ajoute `try_lock_for(durée)` et `try_lock_until(instant)`. |
| `std::shared_mutex` (C++17) | lecteurs/écrivain : `lock()` exclusif, `lock_shared()` partagé. |

## `std::shared_mutex` : plusieurs lecteurs, un écrivain

Pour une donnée **lue très souvent et écrite rarement** (table d'assets, configuration, cache) :

```cpp
#include <shared_mutex>

class AssetCache
{
public:
    int find(const std::string& name) const
    {
        std::shared_lock lock(m_);   // plusieurs threads peuvent lire en même temps
        auto it = assets_.find(name);
        return it == assets_.end() ? -1 : it->second;
    }
    void insert(const std::string& name, int id)
    {
        std::unique_lock lock(m_);   // exclusif : attend que tous les lecteurs soient sortis
        assets_[name] = id;
    }
private:
    mutable std::shared_mutex m_;    // mutable : on verrouille aussi dans les méthodes const
    std::map<std::string, int> assets_;
};
```

Attention : un `shared_mutex` est plus lourd qu'un `mutex` (il compte les lecteurs, et ce compteur est lui-même une donnée partagée en écriture). Si les sections critiques sont très courtes, un simple `std::mutex` est souvent **plus rapide**. Mesurez.

## Le coût de la contention

La démonstration [mutex_counter.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/03_verrous/mutex_counter.cpp) fait incrémenter un compteur 2 millions de fois par 32 threads (Ryzen 9, 16 cœurs / 32 threads) :

| Stratégie | Temps |
|-----------|-------|
| `std::mutex` à chaque incrément | ~2 250 ms |
| `std::atomic::fetch_add` à chaque incrément | ~1 000 ms |
| accumulation locale, **un seul** verrou par thread à la fin | **< 1 ms** |

Un verrou non contendu est bon marché. Un verrou **contendu** (beaucoup de threads qui le veulent en même temps) est très cher : la cache line du mutex fait le tour des cœurs, et les threads s'endorment et se réveillent en boucle. **Le meilleur verrou est celui qu'on ne prend pas** : on réduit le partage (données par thread, accumulation locale, découpage des données) avant d'optimiser le verrou.

Règles pratiques :

- **Sections critiques courtes** : pas d'E/S, pas d'allocation lourde, pas d'appel à du code inconnu (un callback peut prendre un autre verrou : interblocage) sous un verrou.
- **Granularité** : un verrou global pour tout le moteur sérialise tout ; un verrou par élément coûte de la mémoire et multiplie les risques d'interblocage. On cherche le bon niveau (par exemple : un verrou par file, par *bucket* de table de hachage, par chunk de monde).
- **Ne jamais retourner une référence** ou un pointeur vers une donnée protégée hors de la section critique : l'appelant l'utilisera sans verrou.

---

# 3.3 Les verrous Win32

[Synchronization Objects (Microsoft)](https://learn.microsoft.com/en-us/windows/win32/sync/synchronization-objects)

## `CRITICAL_SECTION`

La section critique de l'API Windows est le verrou historique des moteurs sous Windows. Malgré son nom, c'est bien un **mutex** (au sens général) : un verrou hybride limité à **un seul processus**, qui spin un moment puis attend via le noyau.

```cpp
CRITICAL_SECTION cs; // objet partagé par les threads (global ou membre)

InitializeCriticalSection(&cs);
InitializeCriticalSectionAndSpinCount(&cs, 4000); // ou : spin jusqu'à 4000 fois avant de dormir

EnterCriticalSection(&cs);        // bloque si un autre thread la détient
BOOL ok = TryEnterCriticalSection(&cs); // n'attend pas : TRUE si acquise
LeaveCriticalSection(&cs);

DeleteCriticalSection(&cs);       // quand plus aucun thread ne l'utilise
```

- Elle est **récursive** : le même thread peut y entrer plusieurs fois (et doit en sortir autant de fois).
- Elle est assez grosse (40 octets sur x64) et doit être initialisée et détruite explicitement.
- Pour l'utiliser en C++, on l'enveloppe dans une petite classe RAII, compatible avec `std::lock_guard` si elle expose `lock()` / `unlock()`.

## `SRWLOCK` : *Slim Reader/Writer lock*

Le verrou moderne de Windows (depuis Vista) : la taille d'un pointeur, aucune initialisation dynamique, ni destruction, deux modes.

```cpp
SRWLOCK lock = SRWLOCK_INIT;

AcquireSRWLockExclusive(&lock);   // un seul écrivain
ReleaseSRWLockExclusive(&lock);

AcquireSRWLockShared(&lock);      // plusieurs lecteurs en même temps
ReleaseSRWLockShared(&lock);

TryAcquireSRWLockExclusive(&lock); // et TryAcquireSRWLockShared
```

- **Non récursif** (le reprendre dans le même thread : interblocage) et **pas équitable** (pas d'ordre FIFO garanti).
- C'est sur lui que reposent `std::mutex` et `std::shared_mutex` dans la STL de MSVC.
- Pour un nouveau code Windows, c'est le meilleur choix natif, en mode exclusif comme simple mutex.

## Le mutex noyau

```cpp
HANDLE mtx = CreateMutexW(nullptr, FALSE, L"Global\\MonJeu_Instance"); // nommé : visible par d'autres processus
WaitForSingleObject(mtx, INFINITE); // acquérir
ReleaseMutex(mtx);
CloseHandle(mtx);
```

C'est un **objet noyau** : chaque acquisition est un appel système (~1 µs au lieu de ~20 ns), mais il fonctionne **entre processus**, et il détecte l'abandon (le détenteur s'est terminé sans le relâcher : `WAIT_ABANDONED`). Usage typique : empêcher de lancer deux instances du jeu. Jamais dans une boucle de jeu.

## Correspondance

| Besoin | STL | Win32 |
|--------|-----|-------|
| Mutex dans un processus | `std::mutex` | `SRWLOCK` (exclusif), `CRITICAL_SECTION` |
| Mutex récursif | `std::recursive_mutex` | `CRITICAL_SECTION` |
| Lecteurs / écrivain | `std::shared_mutex` | `SRWLOCK` |
| Mutex entre processus | (aucun) | `CreateMutex` |
| Variable de condition | `std::condition_variable` | `CONDITION_VARIABLE` |
| Sémaphore | `std::counting_semaphore` | `CreateSemaphore` |
| Événement | (aucun : `atomic::wait`, sémaphore binaire) | `CreateEvent` |
| Initialisation unique | `std::call_once`, statiques locales | `InitOnceExecuteOnce` |
| Barrière | `std::barrier` | `SYNCHRONIZATION_BARRIER` |

Démonstration Win32 : [win32_sync.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/03_verrous/win32_sync.cpp).

---

# 3.4 Attendre une condition

## Le problème

Un thread consommateur doit attendre qu'il y ait du travail. Les mauvaises solutions :

```cpp
while (queue_empty()) {}            // brûle un cœur à 100 %
while (queue_empty()) Sleep(10);    // gaspille jusqu'à 10 ms de latence, et se réveille pour rien
```

La bonne solution est la **variable de condition** (*condition variable*) : le thread s'endort, et un autre thread le **réveille** quand l'état change. C'est le moniteur de Hoare (chapitre 1).

## `std::condition_variable`

```cpp
#include <condition_variable>

std::mutex m;
std::condition_variable cv;
bool data_ready = false; // l'état partagé, protégé par m
int payload = 0;

// Consommateur
{
    std::unique_lock lock(m);
    cv.wait(lock, [] { return data_ready; }); // dort tant que le prédicat est faux
    use(payload);                             // ici : on détient m, et data_ready == true
}

// Producteur
{
    {
        std::lock_guard lock(m);
        payload = 1234;
        data_ready = true;  // on modifie l'état SOUS le verrou
    }
    cv.notify_one();        // puis on réveille un thread en attente
}
```

Ce que fait `cv.wait(lock, pred)`, en détail :

```cpp
while (!pred())
{
    // 1. déverrouille m ET s'endort, de manière atomique (aucune notification ne peut se glisser entre les deux)
    // 2. ... réveil (notification, ou réveil intempestif) ...
    // 3. reverrouille m avant de revenir
    cv.wait(lock);
}
```

## Les trois règles des variables de condition

**Règle 1 : toujours attendre avec un prédicat.** La variable de condition ne retient rien : ce n'est **pas** un compteur de notifications. Deux raisons :

- les **réveils intempestifs** (*spurious wakeups*) : le standard autorise `wait` à revenir sans notification (c'est le cas sur certains systèmes, pour des raisons d'implémentation). Sans prédicat, le consommateur croit qu'il y a des données.
- les **notifications perdues** (*lost wakeups*) : si le producteur appelle `notify_one()` **avant** que le consommateur ne commence à attendre, la notification est perdue. Le consommateur s'endort pour toujours. Avec un prédicat, il voit `data_ready == true` et ne s'endort même pas.

**Règle 2 : modifier l'état partagé sous le verrou**, même si c'est un `std::atomic<bool>`. Sinon, le scénario suivant perd la notification :

```
Consommateur                         Producteur
lock(m)
pred() -> false
                                     data_ready = true   (sans verrou)
                                     notify_one()        (personne n'attend encore : perdu)
déverrouille et s'endort             
... pour toujours
```

**Règle 3 : `notify` peut se faire après avoir relâché le verrou.** Notifier sous le verrou est correct, mais le thread réveillé essaiera immédiatement de prendre le verrou... encore détenu par le notifieur, et se rendormira aussitôt. Notifier **après** le `unlock` évite cet aller-retour (sauf cas particulier où la variable de condition pourrait être détruite entre-temps).

## `notify_one` ou `notify_all` ?

- `notify_one()` : réveille **un** thread en attente. Pour « un élément a été ajouté à la file ».
- `notify_all()` : réveille **tous** les threads en attente. Pour « l'état a changé pour tout le monde » : fermeture de la file, arrêt du programme, fin d'une phase. Ils se battront pour le verrou, et ceux dont le prédicat est faux se rendormiront.

## Attente avec timeout

```cpp
std::unique_lock lock(m);
if (cv.wait_for(lock, std::chrono::milliseconds(100), [] { return data_ready; }))
    use(payload);      // prédicat vrai
else
    handle_timeout();  // 100 ms écoulées, prédicat toujours faux
```

Démonstration : [condition_variable.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/03_verrous/condition_variable.cpp). Pour interrompre une attente avec un `stop_token`, voir `std::condition_variable_any` au chapitre 2.

## `CONDITION_VARIABLE` (Win32)

[Condition Variables (Microsoft)](https://learn.microsoft.com/en-us/windows/win32/sync/condition-variables)

```cpp
CONDITION_VARIABLE cv = CONDITION_VARIABLE_INIT;

// Libère le verrou, dort, reprend le verrou au réveil. FALSE + ERROR_TIMEOUT en cas de timeout.
BOOL SleepConditionVariableCS(PCONDITION_VARIABLE cv, PCRITICAL_SECTION cs, DWORD ms);
BOOL SleepConditionVariableSRW(PCONDITION_VARIABLE cv, PSRWLOCK lock, DWORD ms,
                               ULONG flags /* 0 : exclusif, CONDITION_VARIABLE_LOCKMODE_SHARED */);

VOID WakeConditionVariable(PCONDITION_VARIABLE cv);    // = notify_one
VOID WakeAllConditionVariable(PCONDITION_VARIABLE cv); // = notify_all
```

Il n'y a pas de version « avec prédicat » : c'est à vous d'écrire la boucle `while (!condition) SleepConditionVariable...(...)`. Les mêmes trois règles s'appliquent.

## Les *events* Win32

L'event est un objet noyau qui a deux états, **signalé** ou **non signalé**, et sur lequel on attend avec `WaitForSingleObject`. Contrairement à la variable de condition, **il retient son état** : un `SetEvent` fait avant l'attente n'est pas perdu.

```cpp
HANDLE ev = CreateEventW(nullptr,
                         TRUE,   // bManualReset : TRUE = reste signalé jusqu'à ResetEvent
                         FALSE,  // état initial : non signalé
                         nullptr);

WaitForSingleObject(ev, INFINITE); // un thread attend...
SetEvent(ev);                      // ...jusqu'à ce qu'un autre le signale
ResetEvent(ev);                    // repasse en non signalé (manual reset uniquement)
CloseHandle(ev);
```

- **Manual reset** : `SetEvent` libère **tous** les threads en attente, et l'event reste signalé jusqu'à `ResetEvent`. Usage : « le chargement est fini », « arrêtez-vous tous ».
- **Auto reset** : `SetEvent` libère **un seul** thread, et l'event repasse automatiquement en non signalé.
- `WaitForMultipleObjects` permet d'attendre plusieurs events à la fois (« du travail **ou** l'ordre de s'arrêter »), ce que les variables de condition ne savent pas faire.

C'est un objet noyau : chaque opération est un appel système. Parfait pour des événements rares, pas pour une file qui reçoit 100 000 éléments par seconde.

---

# 3.5 Les autres primitives (C++20)

## Sémaphore : `std::counting_semaphore`

Le sémaphore de Dijkstra : un compteur, `acquire()` le décrémente (ou attend s'il vaut 0), `release()` l'incrémente (et réveille un thread en attente).

```cpp
#include <semaphore>

std::counting_semaphore<4> io_slots(4); // au plus 4 lectures disque simultanées

void load(const Asset& a)
{
    io_slots.acquire();
    read_from_disk(a);
    io_slots.release();
}

std::binary_semaphore signal(0);        // = counting_semaphore<1> : un "event" auto reset léger
// thread A : signal.release();  thread B : signal.acquire();
```

Différences avec un mutex : un sémaphore n'a **pas de propriétaire** (le thread qui fait `release` n'est pas forcément celui qui a fait `acquire`), et il **retient** les `release` (contrairement à une variable de condition). C'est pour ça qu'un `binary_semaphore` est un excellent moyen de **signaler** un autre thread.

Win32 : `CreateSemaphoreW(nullptr, initial, max, nullptr)`, `WaitForSingleObject` pour acquérir, `ReleaseSemaphore(h, n, nullptr)` pour libérer.

## Compte à rebours : `std::latch`

Un compteur à **usage unique** : les threads le décrémentent (`count_down()`), d'autres attendent qu'il atteigne zéro (`wait()`).

```cpp
#include <latch>

std::latch ready(worker_count);
// chaque worker, après son initialisation :  ready.count_down();
// le thread principal :                       ready.wait();   // tous les workers sont prêts
```

## Rendez-vous : `std::barrier`

Un point de rendez-vous **réutilisable** : N threads appellent `arrive_and_wait()`, aucun ne repart avant que les N soient arrivés. Une fonction de *complétion* optionnelle s'exécute une fois par phase, quand le dernier arrive. Idéal pour une simulation découpée en étapes :

```cpp
#include <barrier>

std::barrier sync(thread_count, []() noexcept { swap_buffers(); }); // complétion : 1 fois par phase

void system_thread()
{
    for (int frame = 0; frame < frames; ++frame)
    {
        update_my_part(frame);
        sync.arrive_and_wait(); // tout le monde a fini l'étape avant qu'on ne commence la suivante
    }
}
```

## Initialisation unique : `std::call_once` et statiques locales

```cpp
std::once_flag flag;
std::call_once(flag, [] { init_subsystem(); }); // exécuté une seule fois, même si 8 threads arrivent ensemble

Logger& get_logger()
{
    static Logger instance; // C++11 : initialisation thread-safe garantie ("magic statics")
    return instance;
}
```

Démonstration de toutes ces primitives : [sync_primitives.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/03_verrous/sync_primitives.cpp).

---

# 3.6 Éviter les interblocages

Rappel du chapitre 1 : un interblocage demande quatre conditions (Coffman). En pratique, on en casse une **par conception**, avec ces techniques :

**1. Ne tenir qu'un verrou à la fois.** Si c'est possible, c'est la solution la plus robuste. On copie ce dont on a besoin, on relâche, puis on prend l'autre verrou.

**2. Prendre plusieurs verrous d'un coup avec `std::scoped_lock`.** L'exemple classique du transfert bancaire :

```cpp
void transfer(Account& from, Account& to, int amount)
{
    std::lock_guard l1(from.m);   // transfer(a, b) prend a puis b
    std::lock_guard l2(to.m);     // transfer(b, a) prend b puis a  -> interblocage
    // ...
}

void transfer_safe(Account& from, Account& to, int amount)
{
    std::scoped_lock lock(from.m, to.m); // algorithme d'évitement (try_lock + recul) : jamais d'interblocage
    // ...
}
```

[deadlock.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/03_verrous/deadlock.cpp) : lancez-le avec l'argument `deadlock` pour le voir se figer, sans argument pour la version corrigée.

**3. Ordre global d'acquisition.** Quand on ne peut pas tout prendre d'un coup, on définit un ordre (par adresse, par identifiant, par « niveau ») et **tout le code** le respecte. Une variante robuste est le **verrou hiérarchique** : chaque mutex a un niveau, et en Debug on vérifie (avec une variable `thread_local`) qu'un thread ne prend jamais un verrou de niveau supérieur ou égal à celui qu'il détient déjà. L'erreur est détectée au premier test, et non au millième.

**4. Ne jamais appeler de code inconnu sous un verrou.** Un callback, une fonction virtuelle, un *event* de gameplay peuvent prendre d'autres verrous, dans un ordre que vous ne contrôlez pas.

**5. Timeout comme filet de sécurité.** `try_lock_for` permet de détecter (et journaliser) un interblocage en développement. Ce n'est pas une solution : c'est un détecteur.

En débogage sous Visual Studio : quand le jeu se fige, *Debug → Break All*, puis la fenêtre **Parallel Stacks** montre où chaque thread est bloqué. Deux threads chacun dans un `lock()`, chacun détenant ce que l'autre attend : c'est un interblocage.

---

# 3.7 Exercice : la SafeQueue

En programmation multithread, on a **très** souvent besoin d'une file thread-safe. Elle répond à deux besoins fondamentaux :

- **Distribuer du travail** : une file de tâches lourdes en FIFO. Chaque worker vient piocher une nouvelle tâche quand il a fini la précédente, pendant que d'autres threads en ajoutent.
- **Communiquer entre threads** : chaque thread possède une file de **messages**. Les autres threads y déposent des ordres (charger tel niveau, jouer tel son, s'arrêter) au lieu de modifier directement ses données.

## Cahier des charges

1. Une classe **template** `SafeQueue<T>`, de taille dynamique (ou statique en bonus).
2. Toute la synchronisation est **à l'intérieur** de la classe : l'utilisateur ne voit jamais le verrou.
3. Opérations : `push(T)`, `try_pop()` (non bloquant), `wait_pop()` (bloquant, sans attente active), `close()` (réveille tous les consommateurs, qui sortent une fois la file vide).
4. Version 1 en Win32 (`CRITICAL_SECTION` ou `SRWLOCK` + `CONDITION_VARIABLE`), version 2 en STL (`std::mutex` + `std::condition_variable`).
5. Un test avec plusieurs producteurs et plusieurs consommateurs qui **vérifie** que chaque élément est reçu exactement une fois (une somme suffit).

## Questions de conception

- Pourquoi `try_pop()` renvoie-t-il un `std::optional<T>` (ou un `bool` + paramètre de sortie) plutôt que d'avoir séparément `empty()` puis `front()` puis `pop()` ? *(Indice : check-then-act, chapitre 1.)*
- Pourquoi une méthode `size()` est-elle à peu près inutile pour la logique du programme ?
- Que se passe-t-il si un consommateur attend dans `wait_pop()` au moment où le programme veut s'arrêter ? Comment `close()` résout-il le problème ?
- Que se passe-t-il si les producteurs vont plus vite que les consommateurs ? Comment ajouter une capacité maximale (*back-pressure*) avec une seconde variable de condition ?

Une solution de référence en STL : [safe_queue.hpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/03_verrous/safe_queue.hpp), et son test [safe_queue_test.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/03_verrous/safe_queue_test.cpp). Ne la regardez qu'après avoir écrit la vôtre.

## Prolongement : un pool de threads

Avec une `SafeQueue<std::function<void()>>` et N `std::jthread` qui bouclent sur `wait_pop()`, on obtient un **pool de threads** en quelques dizaines de lignes. Ajoutez une méthode `submit(f)` qui renvoie un `std::future` (via `std::packaged_task`, chapitre 2). C'est la première étape vers le job system du chapitre 6 — et c'est aussi là qu'on découvre la limite de cette approche : **une seule file, un seul verrou, que tous les workers se disputent**. Les chapitres 4 et 5 montrent comment s'en passer.

---

# 3.8 Pièges et questions fréquentes

- **« Je protège les écritures, les lectures n'ont pas besoin du verrou. »** Si : sans verrou, la lecture est une data race avec l'écriture (comportement indéfini, valeurs déchirées, invariants brisés).
- **« Mon `wait` revient alors que personne n'a notifié. »** Réveil intempestif : utilisez la version avec prédicat.
- **« Mon consommateur dort pour toujours. »** Notification perdue : l'état n'est pas modifié sous le verrou, ou on attend sans prédicat.
- **« J'ai reverrouillé le même `std::mutex` dans une fonction appelée. »** Comportement indéfini (en pratique, interblocage avec soi-même). Restructurez : une fonction publique qui verrouille, une fonction privée `_unlocked` qui suppose le verrou pris.
- **« Mon `shared_mutex` est plus lent que mon `mutex`. »** Normal pour des sections critiques très courtes. Il n'est rentable que si les lectures sont longues et nombreuses.
- **« Je mets un `Sleep(1)` pour laisser le temps à l'autre thread. »** Ce n'est pas de la synchronisation : sur une machine chargée, l'autre thread peut ne pas s'exécuter pendant 50 ms.
- **« `printf` fait disparaître le bug. »** `printf` prend un verrou interne et ralentit le thread : le timing change, le bug se cache. Voir les heisenbugs, chapitre 1.

---

# 3.9 Références

- Microsoft, *Synchronization* : [learn.microsoft.com](https://learn.microsoft.com/en-us/windows/win32/sync/synchronization)
- Microsoft, *Critical Section Objects* : [learn.microsoft.com](https://learn.microsoft.com/fr-fr/windows/win32/sync/critical-section-objects)
- Microsoft, *Slim Reader/Writer (SRW) Locks* : [learn.microsoft.com](https://learn.microsoft.com/en-us/windows/win32/sync/slim-reader-writer--srw--locks)
- cppreference, *Mutual exclusion*, *Condition variables*, *Semaphores*, *Latches and Barriers* : [en.cppreference.com](https://en.cppreference.com/w/cpp/thread)
- Anthony Williams, *C++ Concurrency in Action*, 2e éd. : chapitres 3 (partager des données) et 4 (synchroniser)
- C. A. R. Hoare, *Monitors: An Operating System Structuring Concept*, 1974
- Ulrich Drepper, *Futexes Are Tricky*, 2011 : comment un mutex est réellement implémenté sous Linux
- Raymond Chen, *The Old New Thing* : série sur `WaitOnAddress` et l'implémentation des verrous Windows
