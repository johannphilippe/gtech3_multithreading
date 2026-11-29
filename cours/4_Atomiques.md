---
title: 4 - Atomiques, ordres mémoire et lock-free
author: Johann Philippe
---

# 4. Atomiques, ordres mémoire et programmation lock-free

> Les verrous du chapitre 3 sont construits **au-dessus** d'opérations atomiques fournies par le processeur. Ce chapitre descend d'un étage : on utilise directement ces opérations avec `std::atomic` (et `Interlocked*` sous Win32), on apprend à choisir l'**ordre mémoire** de chaque opération, et on construit nos premières structures **sans verrou**. C'est la base indispensable du chapitre 5 (files SPSC / SPMC).
> Code de démonstration : [code/04_atomiques](https://github.com/johannphilippe/gtech3_multithreading/tree/master/cours/code/04_atomiques). Relisez la section 1.6 (modèle mémoire) avant de commencer.

## Objectifs de la partie

À la fin, vous devez savoir :

1. Utiliser `std::atomic<T>` : `load`, `store`, `exchange`, `fetch_add`, `compare_exchange_weak/strong`, `wait/notify`.
2. Expliquer ce que fait le matériel (préfixe `lock`, cohérence de cache) et ce que coûte une opération atomique.
3. Choisir un **ordre mémoire** (`relaxed`, `acquire`, `release`, `acq_rel`, `seq_cst`) et le **justifier** avec la relation *happens-before*.
4. Écrire une **boucle CAS** correcte.
5. Écrire un spinlock raisonnable, et savoir quand ne **pas** en utiliser.
6. Reconnaître et corriger le **false sharing**.
7. Expliquer le **problème ABA** et le problème de la **récupération mémoire** dans les structures lock-free.

---

# 4.1 `std::atomic` : les opérations

`std::atomic<T>` (`<atomic>`) garantit que chaque opération sur la variable est **indivisible** (aucun thread ne voit une valeur à moitié écrite) et **sans data race** (on peut y accéder depuis plusieurs threads sans verrou).

```cpp
#include <atomic>

std::atomic<int>  counter{0};
std::atomic<bool> running{true};
std::atomic<Node*> head{nullptr};
```

| Opération | Effet | Valeur renvoyée |
|-----------|-------|-----------------|
| `a.load()` | lit | la valeur |
| `a.store(v)` | écrit | rien |
| `a.exchange(v)` | écrit `v` | l'**ancienne** valeur |
| `a.fetch_add(n)`, `fetch_sub`, `fetch_and`, `fetch_or`, `fetch_xor` | lecture-modification-écriture indivisible | l'**ancienne** valeur |
| `a.compare_exchange_weak(expected, desired)` / `_strong` | si `a == expected` : `a = desired` et renvoie `true` ; sinon : `expected = a` et renvoie `false` | `bool` |
| `a.wait(old)` (C++20) | dort tant que `a == old` | rien |
| `a.notify_one()`, `a.notify_all()` (C++20) | réveille les threads dans `wait` | rien |
| `a.is_lock_free()`, `T::is_always_lock_free` | l'opération est-elle une instruction matérielle ? | `bool` |

Les opérateurs sont surchargés : `counter++`, `counter += 5`, `running = false`, `int x = counter;` sont atomiques (et `seq_cst`). Mais attention :

```cpp
counter = counter + 1;  // DEUX opérations atomiques (load, puis store) : pas atomique dans son ensemble !
counter += 1;           // UNE opération atomique (fetch_add)
```

## Quels types ?

- Les entiers, les pointeurs, `bool` : toujours, et lock-free sur toutes les plateformes courantes.
- `float`, `double` : oui ; `fetch_add` sur les flottants depuis C++20.
- Une `struct` à vous : oui si elle est **trivialement copiable**. Si elle fait 8 octets ou moins (16 sur x86-64 avec `cmpxchg16b`, selon le compilateur), elle peut être lock-free ; au-delà, la bibliothèque utilise un **verrou caché**. Vérifiez avec `static_assert(std::atomic<MyStruct>::is_always_lock_free);`.
- `std::atomic<std::shared_ptr<T>>` (C++20) existe mais n'est lock-free dans aucune implémentation courante.
- `std::atomic_ref<T>` (C++20) : applique des opérations atomiques à une variable **ordinaire** existante (par exemple, un élément d'un tableau qu'on ne peut pas changer de type).
- `std::atomic_flag` : le seul type garanti lock-free par le standard ; `test_and_set()`, `clear()`, `test()` (C++20).

## `compare_exchange` : l'opération universelle

Le CAS (*compare-and-swap*) est l'opération de base de **toute** la programmation lock-free (Herlihy, chapitre 1). Il permet d'écrire n'importe quelle mise à jour atomique sous forme de **boucle CAS** :

```cpp
// Garder le maximum d'un atomique, de manière atomique (il n'existe pas de fetch_max)
void atomic_max(std::atomic<int>& a, int value)
{
    int current = a.load();
    while (current < value && !a.compare_exchange_weak(current, value))
    {
        // échec : `current` a été mis à jour avec la valeur actuelle de a, on recommence
    }
}
```

Le motif est toujours le même :

1. lire la valeur actuelle ;
2. calculer la nouvelle valeur **à partir d'elle** ;
3. CAS : « si personne n'a changé la valeur entre-temps, j'écris la mienne » ;
4. en cas d'échec, recommencer avec la valeur fraîche (fournie par le CAS lui-même).

**`weak` ou `strong` ?** `compare_exchange_weak` a le droit d'échouer **même si** les valeurs sont égales (*spurious failure*) : sur ARM, il se compile en une paire d'instructions LL/SC (*load-linked / store-conditional*) qui peut échouer si la cache line a été touchée. Dans une **boucle**, utilisez `weak` (plus efficace sur ARM, identique sur x86). Pour un CAS **isolé** (pas de boucle), utilisez `strong`.

---

# 4.2 Ce que fait le matériel

Sur x86-64, voici en quoi se compilent les opérations atomiques (avec l'ordre par défaut `seq_cst`) :

| C++ | x86-64 | ARM64 (ARMv8.1+) |
|-----|--------|-------|
| `a.load()` | `mov` (une lecture ordinaire !) | `ldar` |
| `a.store(v)` | `xchg` (ou `mov` + `mfence`) | `stlr` |
| `a.store(v, release)` | `mov` | `stlr` |
| `a.fetch_add(n)` | `lock xadd` | `ldaddal` |
| `a.exchange(v)` | `xchg` | `swpal` |
| `a.compare_exchange_strong(e, d)` | `lock cmpxchg` | `casal` |

Le préfixe **`lock`** demande au cœur d'obtenir la cache line en **exclusivité** (état *Modified* du protocole MESI, chapitre 1) et de la garder pendant toute l'opération : aucun autre cœur ne peut la lire ni l'écrire entre la lecture et l'écriture. Ce n'est plus un verrou sur le bus mémoire entier comme sur les vieux processeurs, mais un « verrou » sur une seule ligne de cache.

Ordres de grandeur sur un processeur récent :

| Opération | Coût |
|-----------|------|
| `load` atomique (ligne dans le cache L1) | ~1 ns, comme une lecture ordinaire |
| `fetch_add` non contendu (la ligne est déjà à nous) | ~5-10 ns (~20 cycles) |
| `fetch_add` contendu (la ligne est chez un autre cœur) | ~50-200 ns : la ligne traverse la puce |

D'où la leçon de [mutex_counter.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/03_verrous/mutex_counter.cpp) : 32 threads qui font `fetch_add` sur le même compteur sont **plus lents** qu'un seul thread. L'atomique est correct, mais la **contention** sur une même cache line sérialise tout. Un atomique ne supprime pas le coût du partage.

## L'interface Win32 : `Interlocked*`

L'API Windows expose les mêmes instructions sous forme de fonctions (ou d'intrinsèques MSVC `_InterlockedXxx`) :

```cpp
volatile LONG counter = 0;

InterlockedIncrement(&counter);                     // = fetch_add(1) + 1 (renvoie la NOUVELLE valeur)
InterlockedDecrement(&counter);
InterlockedAdd(&counter, 5);
InterlockedExchange(&counter, 42);                  // = exchange
InterlockedCompareExchange(&counter, desired, expected); // = CAS : renvoie l'ANCIENNE valeur (attention à l'ordre des arguments !)
InterlockedCompareExchangePointer(&ptr, desired, expected);
InterlockedIncrement64(&counter64);                 // versions 64 bits
```

Ce sont toutes des barrières complètes (équivalent `seq_cst`). Des variantes `Acquire`, `Release`, `NoFence` existent pour ARM. Pièges : `InterlockedIncrement` renvoie la nouvelle valeur alors que `fetch_add` renvoie l'ancienne, et `InterlockedCompareExchange` prend `(destination, nouvelle, attendue)` dans cet ordre. Dans du code neuf, préférez `std::atomic` : portable, typé, et l'ordre mémoire est explicite.

---

# 4.3 Les ordres mémoire

Chaque opération atomique prend un paramètre `std::memory_order` qui précise les **garanties d'ordre** qu'elle apporte vis-à-vis des **autres** accès mémoire (atomiques ou non). Par défaut, c'est `memory_order_seq_cst`, le plus fort et le plus simple.

| Ordre | S'applique à | Garantie |
|-------|--------------|----------|
| `relaxed` | tout | atomicité seulement. Aucun ordre vis-à-vis des autres variables. |
| `acquire` | lectures (`load`, et partie lecture d'un RMW) | aucune lecture/écriture **qui suit** ne peut être déplacée **avant** |
| `release` | écritures (`store`, et partie écriture d'un RMW) | aucune lecture/écriture **qui précède** ne peut être déplacée **après** |
| `acq_rel` | lecture-modification-écriture (`fetch_add`, `exchange`, CAS) | les deux |
| `seq_cst` | tout | `acq_rel` + un **ordre total unique** de toutes les opérations `seq_cst`, vu identiquement par tous les threads |
| `consume` | lectures | version affaiblie d'`acquire` limitée aux dépendances de données. Jamais implémentée telle quelle (tous les compilateurs la traitent comme `acquire`), et en voie de dépréciation. Ignorez-la. |

## `relaxed` : juste l'atomicité

```cpp
std::atomic<long long> frames_rendered{0};
frames_rendered.fetch_add(1, std::memory_order_relaxed); // statistique : seule la valeur finale compte
```

`relaxed` garantit qu'aucune incrémentation n'est perdue et que chaque variable a un **ordre de modification** unique (tous les threads voient ses valeurs successives dans le même ordre). Rien de plus : ça ne **publie** aucune autre donnée. Usages : compteurs, statistiques, identifiants uniques, drapeaux dont on ne déduit rien d'autre.

## `release` / `acquire` : publier une donnée

C'est l'ordre le plus important en pratique : celui de **toutes** les structures du chapitre 5.

```cpp
Message payload;                 // donnée ORDINAIRE, non atomique
std::atomic<bool> ready{false};

// Producteur
payload.id = 7;
payload.text = "hello";
ready.store(true, std::memory_order_release);     // (A) publie tout ce qui précède

// Consommateur
while (!ready.load(std::memory_order_acquire)) {} // (B) si (B) lit la valeur écrite par (A)...
use(payload.text);                                //     ... alors (A) synchronizes-with (B) : payload est entièrement visible
```

Le raisonnement, à refaire à chaque fois :

1. Les écritures dans `payload` sont *sequenced-before* (A) dans le producteur.
2. (A) est un `store` *release* ; (B) est un `load` *acquire* qui **lit la valeur écrite par (A)** : (A) *synchronizes-with* (B).
3. (B) est *sequenced-before* la lecture de `payload` dans le consommateur.
4. Par transitivité, les écritures de `payload` *happen-before* sa lecture : pas de data race, et le consommateur voit la valeur complète.

Avec `relaxed` à la place, l'étape 2 disparaît : le consommateur peut voir `ready == true` **et** un `payload` à moitié écrit. ThreadSanitizer le signale comme data race. Démonstration : [message_passing.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/04_atomiques/message_passing.cpp).

Visuellement, une opération *acquire* est une barrière à sens unique « vers le bas », une *release* une barrière « vers le haut » :

```
     lectures/écritures précédentes      lectures/écritures précédentes
              |                                     |   (ne peuvent pas descendre sous le release)
  ════════ load(acquire) ════════       ════════ store(release) ════════
              |   (ne peuvent pas monter au-dessus de l'acquire)
     lectures/écritures suivantes        lectures/écritures suivantes
```

C'est exactement la sémantique d'un mutex : `lock()` est un *acquire* (rien de la section critique ne remonte au-dessus), `unlock()` est un *release* (rien de la section critique ne descend en dessous).

## `seq_cst` : quand acquire/release ne suffit pas

Acquire/release ordonne les opérations **entre deux threads qui communiquent par la même variable**. Il ne garantit pas que tous les threads voient les opérations sur **des variables différentes** dans le même ordre. Le litmus test *Store Buffering* du chapitre 1 en est l'exemple :

```
Thread 1                          Thread 2
x.store(1, release);              y.store(1, release);
r1 = y.load(acquire);             r2 = x.load(acquire);
```

Aucune opération ne lit ce que l'autre a écrit **avant** de lire : aucune synchronisation, et `r1 == r2 == 0` est permis (et observé : [store_buffer.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/01_theorie/store_buffer.cpp)). Avec `seq_cst`, il existe un ordre total unique de ces quatre opérations : l'un des deux `store` est le premier, et l'autre thread le voit. C'est ce qui casse ou répare l'algorithme de Peterson ([peterson.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/01_theorie/peterson.cpp) : quelques violations par million avec acquire/release, aucune avec `seq_cst`). Le *pop* de la deque de Chase-Lev (chapitre 5) a besoin du même ordre total.

## Comment choisir ?

1. **Par défaut : `seq_cst`** (ne rien écrire). C'est correct dans tous les cas où acquire/release l'est, et le surcoût n'existe que sur les `store` (sur x86) et sur ARM.
2. Pour un **compteur** ou une **statistique** dont on ne déduit rien : `relaxed`.
3. Pour **publier** une donnée (drapeau, index de file, pointeur vers un objet construit) : `release` côté écrivain, `acquire` côté lecteur. **Écrivez en commentaire quelle opération se synchronise avec laquelle**, comme dans les files du chapitre 5.
4. N'affaiblissez un ordre que si vous savez **prouver** pourquoi c'est correct, et si une **mesure** montre que c'est utile. Sur x86, `acquire` et `release` sont gratuits (un `mov`) ; le gain d'affaiblir se voit surtout sur ARM.

## Les barrières (*fences*)

`std::atomic_thread_fence(order)` est une barrière **autonome**, qui n'est pas attachée à une variable. Une barrière *release* suivie d'un `store` *relaxed* se comporte comme un `store` *release* (et symétriquement pour *acquire*) ; elle permet de publier plusieurs variables avec un seul coût, ou de placer la barrière seulement dans la branche où elle est nécessaire. La barrière `seq_cst` (`mfence` sur x86) est la seule manière d'interdire le réordonnancement *store → load* : on la trouve dans la deque de Chase-Lev. `std::atomic_signal_fence` ne contraint que le compilateur (pour les gestionnaires de signaux).

---

# 4.4 Attendre sur un atomique

## Attente active : le spinlock

Un **spinlock** est un verrou dont l'attente est active. La version naïve, le *test-and-set* (TAS) :

```cpp
class TasSpinlock
{
    std::atomic<bool> locked_{false};
public:
    void lock()   { while (locked_.exchange(true, std::memory_order_acquire)) {} }
    void unlock() { locked_.store(false, std::memory_order_release); }
};
```

Défaut : `exchange` est une **écriture**. Chaque thread qui attend demande la cache line en exclusivité à chaque tour : la ligne fait le ping-pong entre tous les cœurs en attente, et le détenteur du verrou a du mal à la récupérer pour le relâcher.

La version correcte est le *test-and-test-and-set* (TTAS) : on attend en **lisant** (la ligne reste en état *Shared* dans le cache de chaque attente, sans trafic), et on ne tente l'`exchange` que quand le verrou semble libre :

```cpp
void lock()
{
    for (;;)
    {
        if (!locked_.exchange(true, std::memory_order_acquire))
            return;                                    // acquis
        while (locked_.load(std::memory_order_relaxed)) // lecture seule : reste dans notre cache
            _mm_pause();                                // "je spin" : libère des ressources pour l'autre thread SMT
    }
}
```

L'instruction `pause` (x86, `_mm_pause()`) ou `yield` (ARM) indique au cœur que c'est une boucle d'attente : elle réduit la consommation, libère des ressources pour le thread SMT voisin, et évite une pénalité à la sortie de boucle. Sur les processeurs Intel récents (Skylake+), `pause` dure ~140 cycles ; sur AMD Zen, beaucoup moins.

## Spinlock ou mutex ?

Résultats de [spinlock.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/04_atomiques/spinlock.cpp) (sections critiques de quelques nanosecondes, 500 000 par thread) :

| Verrou | 2 threads | 32 threads |
|--------|-----------|------------|
| TAS | ~19 ms | ~7 100 ms |
| TTAS + `pause` | **~16 ms** | ~4 300 ms |
| TTAS puis `atomic::wait` | ~27 ms | ~8 900 ms |
| `std::mutex` | ~33 ms | **~570 ms** |

- À **faible contention**, le spinlock gagne : pas d'appel système, réactivité maximale.
- À **forte contention**, le spinlock **s'effondre** : 32 threads brûlent 32 cœurs à attendre, la cache line du verrou est saturée. Le mutex endort les threads en trop, laisse le détenteur travailler, et va presque 10 fois plus vite.
- **Pire encore** : si le thread qui détient un spinlock est **suspendu** par l'OS (fin de quantum, plus de threads que de cœurs), tous les autres spinnent pour rien pendant des millisecondes. Linus Torvalds a résumé le débat de façon célèbre en 2020 : sans contrôle de l'ordonnanceur, les spinlocks en espace utilisateur sont presque toujours une mauvaise idée.

**Règle** : utilisez `std::mutex` (ou `SRWLOCK`). Un spinlock ne se justifie que pour des sections critiques **extrêmement courtes** (quelques instructions), à **faible contention**, avec un nombre de threads **inférieur au nombre de cœurs** et qu'on mesure. C'est pour cette raison que `CRITICAL_SECTION` et les mutex modernes spinnent un peu **avant** de s'endormir.

## `atomic::wait` / `notify` (C++20)

C++20 permet de **dormir** sur un atomique, comme sur un futex :

```cpp
std::atomic<int> state{0};

// Thread A : dort tant que state vaut 0 (pas d'attente active)
state.wait(0);

// Thread B
state.store(1, std::memory_order_release);
state.notify_one();
```

`wait(old)` revient dès que la valeur **diffère** de `old` (il compare les octets, et peut aussi revenir de façon intempestive : on revérifie toujours dans une boucle). Sous Windows, il utilise `WaitOnAddress`, sous Linux `futex`. C'est la brique pour écrire un verrou hybride, un sémaphore léger, ou réveiller un worker de job system sans variable de condition. Dans le tableau ci-dessus, la version « spin puis `wait` » appelle `notify_one()` à chaque `unlock` ; un vrai verrou évite cet appel quand personne ne dort (en gardant un état « verrouillé avec des dormeurs »), ce qui le rend aussi rapide que `std::mutex`.

---

# 4.5 Le false sharing

Les caches ne travaillent pas sur des variables mais sur des **lignes de 64 octets** (chapitre 1). Deux threads qui écrivent dans deux variables **différentes** situées sur la **même ligne** se battent pour la ligne comme s'ils partageaient une variable :

```cpp
struct Counters
{
    std::atomic<long long> per_thread[8]; // 8 x 8 octets = une seule cache line
};
// thread i : per_thread[i].fetch_add(1)  -> la ligne fait le tour des 8 cœurs à chaque incrémentation
```

[false_sharing.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/04_atomiques/false_sharing.cpp), 8 threads, chacun 20 millions d'incrémentations de **son propre** compteur :

| Disposition | Temps |
|-------------|-------|
| compteurs contigus (même cache line) | ~1 440 ms |
| compteurs alignés sur 64 octets | **~28 ms** |

La correction : **aligner** chaque donnée écrite par un thread différent sur sa propre ligne.

```cpp
struct alignas(64) PaddedCounter
{
    std::atomic<long long> value{0};
};                                    // sizeof == 64 : un compteur par ligne

// C++17 : std::hardware_destructive_interference_size (<new>) vaut 64 sur x86-64.
// Pas disponible dans toutes les versions de Clang / libc++ : beaucoup de moteurs écrivent 64 en dur.
```

Où chercher le false sharing dans un moteur :

- tableaux de compteurs / statistiques par worker ;
- les index `head` et `tail` d'une file, écrits par deux threads différents (chapitre 5 : on les sépare toujours) ;
- un verrou placé juste à côté de la donnée qu'il protège, quand d'autres threads lisent cette donnée sans le verrou ;
- des structures allouées les unes à côté des autres et attribuées à des threads différents.

Sur certains processeurs Intel, le prefetcher charge les lignes **par paires** (128 octets) : certains moteurs alignent sur 128.

---

# 4.6 Structures lock-free : la pile de Treiber

## L'algorithme

La pile de Treiber (IBM, 1986) est la structure lock-free la plus simple : une liste chaînée dont la tête est un pointeur atomique.

```cpp
struct Node { T value; Node* next; };
std::atomic<Node*> head{nullptr};

void push(Node* n)
{
    n->next = head.load(std::memory_order_relaxed);
    while (!head.compare_exchange_weak(n->next, n, std::memory_order_release, std::memory_order_relaxed))
    {}  // échec : n->next a reçu la nouvelle tête, on réessaie
}

Node* pop()
{
    Node* old = head.load(std::memory_order_acquire);
    while (old && !head.compare_exchange_weak(old, old->next, std::memory_order_acquire))
    {}  // ATTENTION : cette version a deux bugs graves, voir ci-dessous
    return old;
}
```

`push` est correct. `pop` a deux problèmes, qui sont **les deux problèmes centraux de toute la programmation lock-free**.

## Problème 1 : ABA

```
Pile : A -> B -> C

Thread 1 (pop) : lit old = A, old->next = B ... puis est préempté
Thread 2       : pop() -> A ; pop() -> B ; push(A)      Pile : A -> C   (B est libéré ou réutilisé)
Thread 1       : CAS(head, A, B) RÉUSSIT, car head vaut bien A
                 Pile : B -> ???                         B n'est plus dans la pile : corruption
```

Le CAS compare des **valeurs** : il ne sait pas que la tête est passée de A à autre chose puis **revenue** à A. Solutions classiques :

- **Pointeur étiqueté** (*tagged pointer*) : on stocke avec le pointeur un compteur incrémenté à chaque modification, et on fait le CAS sur les deux ensemble (CAS 64 bits sur {index 32 bits, étiquette 32 bits}, ou CAS 128 bits avec `cmpxchg16b`). Le CAS d'un thread en retard échoue parce que l'étiquette a changé.
- **LL/SC** sur ARM : l'instruction échoue dès que la ligne a été modifiée, même si la valeur est revenue identique (mais `std::atomic` ne l'expose pas).
- Ne jamais réutiliser un nœud tant qu'un thread peut encore le lire (problème 2).

## Problème 2 : la récupération mémoire

Dans `pop`, le thread lit `old->next` **après** avoir lu `old`. Entre les deux, un autre thread peut avoir dépilé `old` et l'avoir **libéré** (`delete`) : la lecture `old->next` accède à de la mémoire libérée. On ne peut **jamais** savoir, sans mécanisme supplémentaire, si un autre thread est encore en train de lire un nœud. C'est le problème de la *safe memory reclamation*, et c'est le plus difficile du domaine. Solutions :

| Technique | Idée | Coût |
|-----------|------|------|
| **Ne jamais libérer** | pool de nœuds préalloué, recyclé (avec étiquettes contre ABA) | mémoire bornée et fixe |
| **Hazard pointers** (Maged Michael, 2004) | chaque thread publie les pointeurs qu'il est en train de lire ; on ne libère un nœud que si aucun thread ne l'a publié | une barrière par lecture |
| **Epochs / QSBR** | on libère par lots, quand tous les threads sont passés par un « point de repos » (fin de frame !) | latence de libération |
| **Comptage de références** | `std::atomic<std::shared_ptr>` | lent, pas lock-free en pratique |
| **Garbage collector** | Java, C# : le problème disparaît | GC |

Pour un moteur de jeu, la boucle de frame offre un point de repos naturel : la libération **différée à la frame suivante** (ou N frames plus tard, après la fin du GPU) est une forme simple d'epoch, très utilisée. C++26 standardise `std::hazard_pointer` et `std::rcu`.

## Une version correcte

[treiber_stack.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/04_atomiques/treiber_stack.cpp) résout les deux problèmes avec la première technique : les nœuds viennent d'un **tableau préalloué** (on ne libère jamais rien pendant l'exécution), et la tête est un mot de 64 bits qui contient {étiquette 32 bits, index 32 bits}. Chaque modification incrémente l'étiquette :

```cpp
uint32_t pop_node(std::atomic<uint64_t>& list)
{
    uint64_t old = list.load(std::memory_order_acquire);
    for (;;)
    {
        uint32_t idx = index_of(old);
        if (idx == NIL)
            return NIL;
        uint32_t next = nodes_[idx].next.load(std::memory_order_relaxed); // next est atomique : un autre thread peut le réécrire
        if (list.compare_exchange_weak(old, pack(tag_of(old) + 1, next), ...))
            return idx;                                                    // étiquette changée : un CAS "ABA" échoue
    }
}
```

Le test fait 800 000 `push`/`pop` concurrents sur 4 threads et vérifie que la somme des valeurs dépilées est égale à celle des valeurs empilées. Il passe sous ThreadSanitizer.

## La leçon

Même la structure lock-free la plus simple demande de résoudre ABA et la récupération mémoire. Les structures lock-free **générales** (files MPMC non bornées, tables de hachage) sont des sujets de recherche : **utilisez des bibliothèques éprouvées** (voir références). Mais certaines structures **spécialisées**, avec des contraintes fortes (un seul producteur, taille bornée, pas d'allocation), sont simples, sûres et très rapides : c'est le sujet du chapitre 5.

---

# 4.7 Pièges et questions fréquentes

- **« `a = a + 1` sur un atomique. »** Deux opérations, pas une. `a += 1` ou `fetch_add`.
- **« `if (a.load() == 0) a.store(1);` »** *Check-then-act* : deux threads peuvent passer le test. CAS.
- **« J'ai mis `relaxed` partout, c'est plus rapide. »** Sur x86, `acquire`/`release` coûtent autant que `relaxed`. Et `relaxed` ne publie rien : data race sur tout ce que vous croyiez publier.
- **« Mon atomique est lock-free ? »** Vérifiez `is_always_lock_free` pour tout type qui n'est pas un entier ou un pointeur.
- **« Mon code lock-free marche sur PC mais pas sur Switch / Mac M. »** x86 est TSO : il pardonne beaucoup d'ordres mémoire trop faibles. ARM non. Testez sur ARM, et raisonnez avec le modèle C++, pas avec x86.
- **« `volatile` pour un compteur partagé. »** Non. `std::atomic`.
- **« J'ai fait un spinlock, c'est plus rapide qu'un mutex. »** Avec 2 threads et rien d'autre sur la machine, oui. Avec 32 threads, ou un thread préempté, non.
- **« ThreadSanitizer me signale une course alors que j'utilise `atomic_thread_fence`. »** TSan ne modélise pas bien les barrières autonomes. Préférez des opérations `acquire`/`release` sur les variables elles-mêmes quand c'est possible (c'est ce que fait la deque du chapitre 5).

---

# 4.8 Références

- cppreference, `std::atomic` et `std::memory_order` : [en.cppreference.com](https://en.cppreference.com/w/cpp/atomic/memory_order)
- Jeff Preshing, série d'articles sur le lock-free (*An Introduction to Lock-Free Programming*, *Acquire and Release Semantics*, *The Synchronizes-With Relation*...) : [preshing.com](https://preshing.com/20120612/an-introduction-to-lock-free-programming/)
- Herb Sutter, *atomic<> Weapons*, 2012 (vidéo en 2 parties)
- Fedor Pikus, *C++ atomics, from basic to advanced. What do they really do?*, CppCon 2017
- Mara Bos, *Rust Atomics and Locks*, 2023 : [marabos.nl/atomics](https://marabos.nl/atomics/) (chapitres 2, 3, 4, 7)
- R. K. Treiber, *Systems Programming: Coping with Parallelism*, IBM, 1986
- Maged Michael, *Hazard Pointers: Safe Memory Reclamation for Lock-Free Objects*, IEEE TPDS, 2004
- Paul McKenney, *Is Parallel Programming Hard...* : chapitres sur RCU et les barrières mémoire
- Microsoft, *Interlocked Variable Access* : [learn.microsoft.com](https://learn.microsoft.com/en-us/windows/win32/sync/interlocked-variable-access)
- Compiler Explorer, pour voir en quelles instructions se compilent vos atomiques : [godbolt.org](https://godbolt.org)
- Bibliothèques : [Folly](https://github.com/facebook/folly) (Meta), [moodycamel::ConcurrentQueue](https://github.com/cameron314/concurrentqueue), [Boost.Lockfree](https://www.boost.org/doc/libs/release/libs/lockfree/)
