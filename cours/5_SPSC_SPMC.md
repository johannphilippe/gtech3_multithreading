---
title: 5 - Files SPSC et SPMC
author: Johann Philippe
---

# 5. Files SPSC et SPMC

> La structure de données la plus utilisée dans un moteur multithread est la **file** : c'est elle qui transporte les commandes de rendu, les événements audio, les requêtes de chargement, les jobs. Le chapitre 3 en a donné une version avec verrou (la SafeQueue, MPMC). Ce chapitre construit, pas à pas, des files **lock-free** spécialisées : **SPSC** (un producteur, un consommateur), le **triple buffer**, une file **SPMC** (un producteur, plusieurs consommateurs), et la **deque de vol de travail** qui fait tourner les job systems.
> Code : [code/05_files](https://github.com/johannphilippe/gtech3_multithreading/tree/master/cours/code/05_files). Prérequis : chapitre 4, en particulier *release / acquire*.

## Objectifs de la partie

À la fin, vous devez savoir :

1. Classer une file selon son nombre de producteurs et de consommateurs (SPSC, MPSC, SPMC, MPMC), et choisir la plus **simple** qui convient.
2. Écrire un **ring buffer** borné, et expliquer le choix des index et de la capacité puissance de 2.
3. Écrire une file **SPSC** lock-free et wait-free, et **justifier chaque ordre mémoire** par une paire *release → acquire*.
4. Optimiser une file SPSC : index en cache, alignement sur les cache lines.
5. Expliquer pourquoi le passage à **plusieurs consommateurs** est beaucoup plus difficile, et comment la file de Vyukov le résout.
6. Expliquer le fonctionnement d'une **deque de vol de travail** (Chase-Lev).
7. Tester une structure concurrente : tests de stress, ThreadSanitizer.

---

# 5.1 La taxonomie

| Type | Producteurs | Consommateurs | Exemples en moteur | Difficulté |
|------|-------------|---------------|--------------------|------------|
| **SPSC** | 1 | 1 | jeu → thread audio, jeu → thread de rendu, thread de chargement → jeu, logger d'un thread | facile, wait-free |
| **MPSC** | N | 1 | file de messages d'un système (« tout le monde peut envoyer au thread audio »), logger global | moyenne |
| **SPMC** | 1 | N | distribuer le travail d'un thread à des workers ; **deque de vol de travail** | difficile |
| **MPMC** | N | N | file globale d'un pool de threads | très difficile en lock-free |

Deux autres axes :

- **Bornée ou non** : une file **bornée** (*bounded*) a une capacité fixe, allouée une fois. `push` échoue quand elle est pleine. Pas d'allocation pendant l'exécution, mémoire prévisible : c'est presque toujours ce qu'on veut dans un moteur. Une file **non bornée** alloue des nœuds, et ramène le problème de la récupération mémoire (chapitre 4).
- **Distribution ou diffusion** : chaque élément est-il consommé par **un seul** consommateur (distribution de travail), ou **lu par tous** (diffusion, *broadcast* : événements, état du jeu) ?

**Règle de conception** : la contrainte « un seul producteur » ou « un seul consommateur » n'est pas une limitation, c'est une **information** qui rend la structure plus simple et plus rapide. Organisez votre architecture pour avoir le plus de files SPSC possible. N files SPSC (une par producteur) valent souvent mieux qu'une file MPSC.

---

# 5.2 Le ring buffer

Toutes les files bornées de ce chapitre reposent sur un **tableau circulaire** (*ring buffer*, *circular buffer*) : un tableau de taille fixe, un index d'écriture et un index de lecture qui avancent en tournant.

```
 capacité 8           read=2          write=6
                        v               v
 index :   0   1   2   3   4   5   6   7
         [   |   | A | B | C | D |   |   ]      4 éléments : A B C D
```

## Index qui ne font qu'augmenter

On peut gérer les index de deux façons :

1. **Index modulo capacité** (`write = (write + 1) % capacity`) : `read == write` peut signifier « vide » **ou** « plein ». On sacrifie alors une case (« plein » = `write + 1 == read`).
2. **Compteurs qui ne font qu'augmenter** (64 bits), et on ne prend le modulo qu'au moment d'accéder au tableau :
   - nombre d'éléments = `write - read` ;
   - vide ⇔ `write == read` ;
   - plein ⇔ `write - read == capacity`.

La seconde méthode est plus claire, n'a pas de case perdue, et un compteur 64 bits ne déborde pas (à un milliard d'opérations par seconde, il faudrait 584 ans). Même s'il débordait, l'arithmétique non signée modulo 2^64 garde `write - read` correct. C'est celle qu'on utilise.

## Capacité puissance de 2

Si la capacité est une puissance de 2, `i % capacity` s'écrit `i & (capacity - 1)` : un ET binaire (1 cycle) au lieu d'une division (20 à 40 cycles). On impose donc une capacité puissance de 2, et `mask = capacity - 1`.

---

# 5.3 La file SPSC

## Version 1 : correcte

Un seul thread écrit `write_`, un seul thread écrit `read_`. Chacun **lit** l'index de l'autre pour savoir s'il y a de la place ou des éléments. Il n'y a **aucun conflit d'écriture** : pas besoin de CAS, seulement de `load` et de `store`. C'est ce qui rend la file SPSC **wait-free** (chaque opération se termine en un nombre borné d'étapes, quoi que fasse l'autre thread).

```cpp
template <typename T>
class SpscQueue
{
public:
    explicit SpscQueue(size_t capacity_pow2)
        : capacity_(capacity_pow2), mask_(capacity_pow2 - 1), slots_(new T[capacity_pow2]) {}

    bool push(const T& value)                                      // thread producteur uniquement
    {
        const size_t w = write_.load(std::memory_order_relaxed);   // (1)
        const size_t r = read_.load(std::memory_order_acquire);    // (2)
        if (w - r == capacity_)
            return false;                                          // pleine
        slots_[w & mask_] = value;                                 // (3) écriture ordinaire dans la case
        write_.store(w + 1, std::memory_order_release);            // (4) publie la case
        return true;
    }

    bool pop(T& out)                                               // thread consommateur uniquement
    {
        const size_t r = read_.load(std::memory_order_relaxed);    // (5)
        const size_t w = write_.load(std::memory_order_acquire);   // (6)
        if (r == w)
            return false;                                          // vide
        out = slots_[r & mask_];                                   // (7) lecture ordinaire de la case
        read_.store(r + 1, std::memory_order_release);             // (8) rend la case au producteur
        return true;
    }

private:
    const size_t capacity_, mask_;
    std::unique_ptr<T[]> slots_;
    std::atomic<size_t> write_{0};
    std::atomic<size_t> read_{0};
};
```

## Justifier chaque ordre mémoire

C'est l'exercice le plus important du chapitre. Les cases du tableau sont des données **ordinaires** : il faut prouver qu'aucune case n'est lue et écrite en même temps.

**Le consommateur lit une case que le producteur a fini d'écrire.**
- (3) écrit la case, puis (4) publie `write_ = w + 1` avec *release*.
- (6) lit `write_` avec *acquire*. S'il voit une valeur `> r`, il a lu la valeur écrite par un (4) : (4) *synchronizes-with* (6).
- Donc (3) *happens-before* (7) : la lecture de la case voit la valeur complète. **Paire (4) → (6).**

**Le producteur n'écrase pas une case que le consommateur est encore en train de lire.**
- (7) lit la case, puis (8) rend la case avec *release*.
- (2) lit `read_` avec *acquire*. S'il voit `r + 1`, (8) *synchronizes-with* (2).
- Donc (7) *happens-before* le (3) suivant dans cette case : le producteur ne l'écrase qu'après la lecture. **Paire (8) → (2).**

**(1) et (5) sont *relaxed*** : chaque thread relit **son propre** index, que personne d'autre n'écrit. Il voit forcément sa dernière valeur (ordre de programme), aucune synchronisation n'est nécessaire. (On pourrait même garder une copie non atomique.)

**Aucune opération n'a besoin de `seq_cst`** : chaque information circule d'un thread vers l'autre par une seule variable, exactement le motif de publication du chapitre 4. Pas besoin d'ordre total entre `read_` et `write_`.

Exercice : remplacez (4) par `relaxed` et lancez le test sous ThreadSanitizer. Puis remplacez (2) par `relaxed` : pourquoi ce bug-là est-il beaucoup plus difficile à observer en pratique ?

## Version 2 : rapide

La version 1 est correcte, mais deux défauts la ralentissent fortement.

**Défaut 1 : false sharing.** `write_` (écrit par le producteur) et `read_` (écrit par le consommateur) sont sur la **même cache line**. Chaque `store` de l'un invalide la ligne dans le cache de l'autre. Correction : chaque index sur sa propre ligne, avec `alignas(64)`.

**Défaut 2 : chaque opération lit l'index de l'autre.** Même sans false sharing, (2) et (6) lisent à chaque appel une ligne que l'autre thread vient de modifier : un transfert de cache line (~50-100 ns) par opération. Or le producteur n'a besoin de connaître `read_` **que quand la file lui semble pleine** : s'il savait au dernier coup d'œil que le consommateur était à `r`, il sait qu'il a **au moins** `capacity - (w - r)` cases libres (le consommateur ne peut qu'avancer). Correction : chaque thread garde une **copie locale** (non atomique) de l'index de l'autre, et ne relit l'atomique partagé que lorsque sa copie lui dit « plein » (ou « vide »).

```cpp
bool push(T value)
{
    const size_t w = write_.load(std::memory_order_relaxed);
    if (w - read_cache_ == capacity_)                         // pleine d'après ma copie ?
    {
        read_cache_ = read_.load(std::memory_order_acquire);  // (A) je rafraîchis ma copie
        if (w - read_cache_ == capacity_)
            return false;                                     // vraiment pleine
    }
    slots_[w & mask_].emplace(std::move(value));
    write_.store(w + 1, std::memory_order_release);           // (B)
    return true;
}

std::optional<T> pop()
{
    const size_t r = read_.load(std::memory_order_relaxed);
    if (r == write_cache_)                                    // vide d'après ma copie ?
    {
        write_cache_ = write_.load(std::memory_order_acquire); // (C) synchronise avec (B)
        if (r == write_cache_)
            return std::nullopt;
    }
    auto& slot = slots_[r & mask_];
    std::optional<T> v(std::move(*slot));
    slot.reset();
    read_.store(r + 1, std::memory_order_release);            // (D) synchronise avec (A)
    return v;
}

// Disposition mémoire : chaque thread a "sa" cache line
alignas(64) std::atomic<size_t> write_{0};  size_t read_cache_  = 0;   // ligne du producteur
alignas(64) std::atomic<size_t> read_{0};   size_t write_cache_ = 0;   // ligne du consommateur
```

Le raisonnement de correction est **le même** : une copie en cache est simplement une valeur ancienne de l'index de l'autre, et une valeur ancienne est toujours **prudente** (le producteur croit avoir moins de place qu'en réalité, le consommateur croit avoir moins d'éléments). La synchronisation se fait au moment où la copie est rafraîchie, par les paires (B) → (C) et (D) → (A).

Version complète : [spsc_queue.hpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/05_files/spsc_queue.hpp). Elle stocke des `std::optional<T>` pour accepter des types non constructibles par défaut, et déplace les valeurs au lieu de les copier.

## Mesure

[spsc_test.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/05_files/spsc_test.cpp) : 10 millions d'entiers d'un producteur vers un consommateur, qui vérifie l'ordre.

| File | Temps | Débit |
|------|-------|-------|
| `SafeQueue` (mutex + variable de condition, chapitre 3) | ~500 ms | ~20 M éléments/s |
| `SpscQueue` (lock-free, index en cache, alignée) | **~32 ms** | ~300 M éléments/s |

Un facteur 15, et surtout : aucune opération ne peut bloquer. Si le consommateur est suspendu par l'OS, le producteur continue jusqu'à remplir la file, puis `push` renvoie `false` immédiatement. Il ne reste jamais bloqué sur un verrou.

## Le cas d'école : le thread audio

Le thread audio doit remplir un buffer de quelques millisecondes avant une échéance stricte, sinon on entend un craquement. Il ne doit **jamais** : prendre un verrou (inversion de priorité, chapitre 1), allouer de la mémoire (l'allocateur a un verrou), faire une E/S, ni appeler du code de durée imprévisible. Ross Bencina résume ces règles dans *Real-time audio programming 101: time waits for nothing* (2011).

L'architecture standard :

```
 thread de jeu ──SPSC (commandes : play, stop, volume)──> thread audio
 thread de jeu <──SPSC (retours : son terminé, niveaux)── thread audio
```

Les commandes sont de petites `struct` copiées par valeur (pas de `std::string`, pas de `std::function` qui alloue). Si la file est pleine, le jeu réessaie à la frame suivante ; le thread audio, lui, vide toute la file au début de chaque callback avec des `pop` qui ne bloquent jamais.

## Quand le consommateur doit dormir

Une file lock-free ne sait pas **endormir** un consommateur quand elle est vide : `pop` renvoie `nullopt`. Si le consommateur n'a rien d'autre à faire (un thread de chargement, un logger), le faire spinner gaspille un cœur. Options :

- un `std::atomic<size_t>` ou un `std::counting_semaphore` à côté de la file : le producteur fait `release()` après chaque `push`, le consommateur `acquire()` avant chaque `pop`. Le sémaphore n'est touché que pour dormir et se réveiller ;
- `write_.wait(old)` (C++20) côté consommateur et `write_.notify_one()` côté producteur, **seulement** si un drapeau indique que le consommateur dort (pour ne pas payer un appel système par `push`) ;
- spinner un peu, puis dormir (stratégie hybride, comme un mutex).

Pour un thread qui a de toute façon une boucle (le thread audio, le rendu), on ne dort pas : on vide la file à chaque tour.

---

# 5.4 Le triple buffer : SPSC « dernière valeur seulement »

Parfois, le consommateur ne veut pas **tous** les éléments, mais seulement le **plus récent** : le thread de rendu veut le dernier état du jeu, pas les 3 états intermédiaires calculés pendant qu'il dessinait. Une file serait du gaspillage (et se remplirait). La structure adaptée est le **triple buffer**.

- 3 buffers : un appartient au **producteur** (il écrit dedans), un au **consommateur** (il lit dedans), le troisième est **au milieu**.
- Quand le producteur a fini un état, il **échange** son buffer avec celui du milieu, en le marquant « nouveau ».
- Quand le consommateur veut l'état le plus récent, si le milieu est marqué « nouveau », il **échange** son buffer avec celui du milieu.
- Personne n'attend jamais : **wait-free** des deux côtés. Le producteur peut écraser un état que personne n'a lu : c'est voulu.

```cpp
template <typename T>
class TripleBuffer
{
    static constexpr uint8_t NEW_BIT = 0x4; // bits 0-1 : index du buffer, bit 2 : "nouveau"
public:
    T& write_buffer() { return buffers_[write_]; }       // producteur
    void publish()                                        // producteur
    {
        const uint8_t old = middle_.exchange(write_ | NEW_BIT, std::memory_order_acq_rel);
        write_ = old & 0x3;                               // je récupère l'ancien milieu
    }

    bool update()                                         // consommateur
    {
        if ((middle_.load(std::memory_order_relaxed) & NEW_BIT) == 0)
            return false;                                 // rien de nouveau
        const uint8_t old = middle_.exchange(read_, std::memory_order_acq_rel);
        read_ = old & 0x3;
        return true;
    }
    const T& read_buffer() const { return buffers_[read_]; } // consommateur

private:
    T buffers_[3]{};
    uint8_t write_ = 0, read_ = 1;   // chacun n'est touché que par un seul thread
    std::atomic<uint8_t> middle_{2}; // le seul état partagé : un octet
};
```

Pourquoi `acq_rel` sur les deux `exchange` ? Chaque `exchange` **donne** un buffer (il faut publier ce qu'on y a écrit, ou signaler qu'on a fini de le lire : *release*) et **reçoit** un buffer (il faut voir ce que l'autre y a fait : *acquire*). Pourquoi le `load` de `update()` peut-il être `relaxed` ? Parce qu'il ne sert qu'à éviter un `exchange` inutile ; la synchronisation est faite par l'`exchange`.

Test : [triple_buffer_test.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/05_files/triple_buffer_test.cpp). La simulation publie 2 millions d'états, le rendu en lit ~1,4 million, et ne voit jamais un état à moitié écrit ni un retour en arrière.

Le coût : 3 copies de l'état. Pour un gros état de jeu, on triple-bufferise plutôt des **pointeurs** vers des états, ou seulement les données dont le rendu a besoin (transformations, paramètres de caméra).

---

# 5.5 Plusieurs consommateurs : la file SPMC

## Pourquoi c'est plus difficile

Avec plusieurs consommateurs, plusieurs threads **écrivent** l'index de lecture : on ne peut plus se contenter de `load` et `store`, il faut un **CAS** pour qu'un seul consommateur obtienne chaque élément. Première idée :

```cpp
// SPMC NAÏVE : BUGGÉE
std::optional<T> pop()
{
    size_t r = read_.load(std::memory_order_acquire);
    for (;;)
    {
        if (r == write_.load(std::memory_order_acquire))
            return std::nullopt;                                  // vide
        if (read_.compare_exchange_weak(r, r + 1, std::memory_order_acq_rel))
            return slots_[r & mask_];                             // BUG : lecture APRÈS le CAS
    }
}
```

Le CAS réserve l'élément `r` en avançant `read_`. Mais dès que `read_` a avancé, **le producteur considère la case libre** et peut y écrire l'élément `r + capacity`... **avant** que le consommateur gagnant ne l'ait lue. Le consommateur lit une case en cours d'écriture : data race, élément perdu ou déchiré.

Et lire la case **avant** le CAS ne marche pas non plus pour un `T` quelconque : un consommateur en retard peut lire une case pendant que le producteur la réécrit (si son CAS échoue ensuite, il jette la valeur, mais la lecture concurrente d'un objet non atomique reste une data race ; c'est d'ailleurs exactement ce que fait la deque de Chase-Lev, en imposant des éléments **atomiques**).

Le fond du problème : avec un seul index de lecture, « la case a été **réservée** » et « la case a été **libérée** » sont confondus. Il faut les distinguer **case par case**.

## La file bornée de Vyukov

Dmitry Vyukov a publié (2010) une file bornée MPMC devenue la référence. Idée : chaque case porte un **numéro de séquence** atomique qui dit dans quel état elle est, pour quel « tour » du tableau :

| `slot.seq` | Signification |
|------------|---------------|
| `pos` | case **libre**, le producteur peut y écrire l'élément n° `pos` |
| `pos + 1` | case **pleine**, un consommateur peut lire l'élément n° `pos` |
| `pos + capacity` | case **rendue** par le consommateur : libre pour l'élément n° `pos + capacity` (tour suivant) |

Au départ, `slots[i].seq = i` : toutes les cases sont libres pour le premier tour. Avec un **seul producteur**, le côté écriture se simplifie (pas de CAS sur `tail`) :

```cpp
bool push(T value)                                      // producteur unique
{
    const size_t pos = tail_;                           // non atomique : un seul thread le touche
    Slot& s = slots_[pos & mask_];
    if (s.seq.load(std::memory_order_acquire) != pos)   // (1) la case n'a pas encore été rendue
        return false;                                   //     -> pleine
    s.value.emplace(std::move(value));                  // (2)
    s.seq.store(pos + 1, std::memory_order_release);    // (3) publie l'élément
    tail_ = pos + 1;
    return true;
}

std::optional<T> pop()                                  // n'importe quel consommateur
{
    size_t pos = head_.load(std::memory_order_relaxed);
    for (;;)
    {
        Slot& s = slots_[pos & mask_];
        const size_t seq = s.seq.load(std::memory_order_acquire);           // (4)
        const auto diff = static_cast<std::ptrdiff_t>(seq - (pos + 1));
        if (diff == 0)                                  // la case contient l'élément n° pos
        {
            if (head_.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed)) // (5) je le réserve
            {
                std::optional<T> v(std::move(*s.value));                    // (6) case à moi seul
                s.value.reset();
                s.seq.store(pos + mask_ + 1, std::memory_order_release);    // (7) je la rends
                return v;
            }
            // CAS raté : un autre consommateur a pris pos ; `pos` contient la nouvelle tête
        }
        else if (diff < 0)
            return std::nullopt;                        // le producteur n'a pas encore écrit : vide
        else
            pos = head_.load(std::memory_order_relaxed); // j'ai un tour de retard : je relis
    }
}
```

Pourquoi c'est correct :

- **Un seul consommateur par élément** : le CAS (5) sur `head_` garantit qu'un seul thread passe de `pos` à `pos + 1`.
- **Le consommateur voit l'élément complet** : il ne tente le CAS que s'il a lu `seq == pos + 1` en (4) avec *acquire*, valeur écrite par (3) en *release* : (2) *happens-before* (6). **Paire (3) → (4).**
- **Le producteur n'écrase pas une case en cours de lecture** : `head_` a avancé dès (5), mais la case n'est rendue qu'en (7). Le producteur attend `seq == pos + capacity` en (1) avec *acquire*, valeur écrite par (7) en *release* : (6) *happens-before* le (2) suivant. **Paire (7) → (1).** C'est exactement la fenêtre que la version naïve laissait ouverte.
- Le CAS (5) peut être *relaxed* : il ne sert qu'à l'**exclusion** entre consommateurs ; les données sont protégées par les paires sur `seq`.

Propriétés : `push` est wait-free ; `pop` est lock-free (un consommateur peut échouer son CAS indéfiniment si d'autres gagnent toujours, mais à chaque échec, quelqu'un a progressé). Attention à un détail : si un consommateur est **suspendu entre (5) et (7)**, sa case reste « réservée » et le producteur ne peut pas la réutiliser : au tour suivant, la file paraît pleine à cet endroit. Ce n'est pas strictement lock-free au sens de Herlihy, mais c'est sans conséquence en pratique. Rendre aussi le côté producteur concurrent (un CAS sur `tail_`) donne la file MPMC complète de Vyukov.

Code : [spmc_queue.hpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/05_files/spmc_queue.hpp). Le test [spmc_test.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/05_files/spmc_test.cpp) envoie 2 millions de valeurs à 31 consommateurs et vérifie que **chaque valeur est reçue exactement une fois**.

## Le coût de la contention, encore

Avec 31 consommateurs, cette file est beaucoup plus lente qu'une SPSC : tous les consommateurs se disputent la même cache line (`head_`). C'est la limite de **toute** file partagée par beaucoup de threads, avec ou sans verrou. La solution n'est pas une meilleure file partagée, mais de **ne plus partager** : une file par consommateur, et une manière d'équilibrer la charge entre elles. C'est le vol de travail.

## Et la diffusion (*broadcast*) ?

Si **chaque** consommateur doit voir **chaque** élément (un flux d'événements que plusieurs systèmes écoutent), la structure est différente : un seul ring buffer, un index d'écriture, et **un index de lecture par consommateur**. Le producteur ne peut écraser une case que lorsque **tous** les consommateurs l'ont dépassée (il suit le plus lent). C'est le principe du **Disruptor** de LMAX (2011), conçu pour le trading haute fréquence. Plus simple encore : N files SPSC, une par consommateur, dans lesquelles le producteur pousse une copie.

---

# 5.6 La deque de vol de travail (Chase-Lev)

## Le principe du vol de travail

Un job system (chapitre 6) a un worker par cœur. Une file globale unique serait un point de contention (section précédente). À la place, **chaque worker a sa propre deque** :

- le worker **propriétaire** pousse ses nouveaux jobs et les reprend **par le bas** (LIFO) : le job le plus récent est celui dont les données sont encore dans le cache ;
- quand sa deque est vide, un worker devient **voleur** : il choisit une victime au hasard et lui prend un job **par le haut** (FIFO) : le job le plus ancien, qui est souvent le plus gros (dans un découpage récursif, c'est la moitié de tout le travail restant).

```
            steal() par le haut (voleurs, CAS sur top)
                   v
 top ->   [ job 1 ]    <- le plus ancien (souvent le plus gros)
          [ job 2 ]
          [ job 3 ]
 bottom-> [ job 4 ]    <- le plus récent (cache chaud)
                   ^
            push() / pop() par le bas (propriétaire, sans CAS sauf pour le dernier)
```

C'est une structure **SPMC** particulière : un seul thread (le propriétaire) produit, et des consommateurs multiples (le propriétaire **et** les voleurs) consomment par les deux bouts. Elle a été formalisée par Blumofe et Leiserson pour le langage **Cilk** (1994-1999), qui ont prouvé que le vol de travail aléatoire est quasi optimal. La version lock-free de référence est celle de **Chase et Lev** (2005), corrigée pour les modèles mémoire faibles par **Lê, Pop, Cohen et Zappa Nardelli** (2013). On la retrouve dans Intel TBB, Rayon (Rust), le pool *fork-join* de Java, Go, Tokio, et dans les job systems des moteurs.

## L'algorithme

```cpp
bool push(T item)                                          // propriétaire
{
    const int64_t b = bottom_.load(std::memory_order_relaxed);
    const int64_t t = top_.load(std::memory_order_acquire);
    if (b - t > mask_)
        return false;                                      // pleine
    buffer_[b & mask_].store(item, std::memory_order_relaxed);
    bottom_.store(b + 1, std::memory_order_release);       // publie l'élément aux voleurs
    return true;
}

std::optional<T> pop()                                     // propriétaire
{
    const int64_t b = bottom_.load(std::memory_order_relaxed) - 1;
    bottom_.store(b, std::memory_order_relaxed);           // (1) "je réserve le bas"
    std::atomic_thread_fence(std::memory_order_seq_cst);   // (2) (1) doit être visible AVANT (3)
    int64_t t = top_.load(std::memory_order_relaxed);      // (3)
    if (t > b)                                             // vide
    {
        bottom_.store(b + 1, std::memory_order_relaxed);
        return std::nullopt;
    }
    T item = buffer_[b & mask_].load(std::memory_order_relaxed);
    if (t == b)                                            // DERNIER élément : course possible avec un voleur
    {
        const bool won = top_.compare_exchange_strong(t, t + 1, std::memory_order_seq_cst,
                                                      std::memory_order_relaxed);
        bottom_.store(b + 1, std::memory_order_relaxed);
        if (!won)
            return std::nullopt;                           // le voleur l'a eu
    }
    return item;                                           // plusieurs éléments : aucun voleur ne peut atteindre b
}

std::optional<T> steal()                                   // n'importe quel autre thread
{
    int64_t t = top_.load(std::memory_order_acquire);      // (4)
    std::atomic_thread_fence(std::memory_order_seq_cst);   // (5)
    const int64_t b = bottom_.load(std::memory_order_acquire); // (6)
    if (t >= b)
        return std::nullopt;                               // vide
    T item = buffer_[t & mask_].load(std::memory_order_relaxed);
    if (!top_.compare_exchange_strong(t, t + 1, std::memory_order_seq_cst, std::memory_order_relaxed))
        return std::nullopt;                               // course perdue (autre voleur, ou le propriétaire)
    return item;
}
```

Les points clés :

- **Le cas courant est sans CAS.** Le propriétaire fait `push` et `pop` avec de simples `load`/`store` tant qu'il reste plus d'un élément : les voleurs prennent par le haut, lui par le bas, ils ne se croisent pas.
- **Le seul conflit est le dernier élément** (`t == b`) : propriétaire et voleur peuvent le vouloir en même temps. Les deux tentent un CAS sur `top_` ; un seul gagne.
- **Les deux barrières `seq_cst` (2) et (5) sont indispensables.** C'est le litmus test *Store Buffering* du chapitre 1 : le propriétaire écrit `bottom` puis lit `top`, le voleur écrit (par son CAS) `top` puis lit `bottom`. Sans ordre total, chacun pourrait lire l'ancienne valeur de l'autre, et **les deux** prendraient le même élément. Acquire/release ne suffit pas ici : c'est un des rares endroits où `seq_cst` est réellement nécessaire.
- **Les éléments du tableau sont atomiques** (`std::atomic<T>`) : un voleur peut lire une case pendant que le propriétaire la réécrit (s'il perd ensuite son CAS, il jette la valeur). Avec des atomiques *relaxed*, cette lecture n'est pas une data race. En contrepartie, `T` doit être trivialement copiable : en pratique, un **pointeur** ou un **index** de job.
- Le voleur peut échouer **même si la deque n'est pas vide** (course perdue) : il réessaiera, chez la même victime ou une autre.
- La version complète **réalloue** un tableau plus grand quand la deque est pleine (l'ancien tableau ne peut être libéré que lorsque plus aucun voleur ne le lit : récupération mémoire, chapitre 4). Notre version est à capacité fixe : quand elle est pleine, le propriétaire exécute le job immédiatement au lieu de le pousser.

Code : [work_stealing_deque.hpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/05_files/work_stealing_deque.hpp).

## Un mini job system

[work_stealing_test.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/05_files/work_stealing_test.cpp) construit un job system complet en ~100 lignes :

- un worker par thread matériel, chacun avec sa deque ;
- un job « somme de `begin` à `end` » qui, si l'intervalle est trop grand, se **coupe en deux** et pousse les deux moitiés dans la deque de son worker (*parallel for* récursif) ;
- chaque worker : `pop()` dans sa deque, sinon `steal()` chez une victime au hasard, sinon `yield()` ;
- un compteur atomique de jobs en attente, pour savoir quand tout est fini.

Au départ, **un seul** job est dans la deque du worker 0. En quelques microsecondes, les voleurs lui prennent la moitié du travail, puis la moitié de la moitié... Résultat sur 32 threads : la somme de 0 à 50 millions est exacte, et chaque worker a exécuté entre 650 et 1 650 jobs : la charge s'est **équilibrée toute seule**, sans aucune file centrale.

---

# 5.7 Tester une structure concurrente

Une structure lock-free ne se valide **pas** en la faisant tourner une fois. Méthode :

1. **Raisonner d'abord** : pour chaque donnée ordinaire, identifier la paire *release → acquire* qui la protège (comme en 5.3). Si vous ne trouvez pas la paire, il y a un bug.
2. **Tests de stress vérifiables** : des millions d'opérations, plus de threads que de cœurs (pour forcer les préemptions au pire moment), et une **propriété vérifiée** à la fin : chaque élément reçu exactement une fois (tableau de compteurs), ordre FIFO respecté (valeurs consécutives), somme conservée. Tous les tests de [code/05_files](https://github.com/johannphilippe/gtech3_multithreading/tree/master/cours/code/05_files) suivent ce modèle.
3. **ThreadSanitizer** : compilez les tests avec `-fsanitize=thread` (Clang ou GCC, sous Linux, macOS, ou WSL sous Windows). TSan détecte les data races **même quand elles ne provoquent aucune erreur visible** pendant le test. Toutes les structures de ce chapitre passent sans aucun avertissement :
   ```
   cmake -S code -B build-tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMT_TSAN=ON -DCMAKE_CXX_COMPILER=clang++
   cmake --build build-tsan
   ./build-tsan/spsc_test
   ```
4. **Tester sur ARM** (Mac M, téléphone, Switch) : x86 cache beaucoup d'ordres mémoire trop faibles.
5. **Vérification de modèle** pour aller plus loin : *Relacy Race Detector* (Vyukov), *CDSChecker*, *GenMC* explorent systématiquement les entrelacements et les réordonnancements permis par le modèle C++.

---

# 5.8 Exercices

1. **SPSC** : réécrivez la file SPSC sans regarder le code. Vérifiez-la avec le test fourni et sous ThreadSanitizer. Puis cassez volontairement chacun des quatre ordres mémoire et notez ce que voit TSan.
2. **Mesurer le cache des index** : comparez le débit de la version 1 (sans copies locales, sans `alignas`) et de la version 2. Mesurez séparément l'effet de chacune des deux optimisations.
3. **File de commandes audio** : un thread « jeu » envoie des commandes `{type, sound_id, volume}` à un thread « audio » qui tourne toutes les 5 ms et ne doit jamais bloquer. Ajoutez une file SPSC de retour (« son terminé »).
4. **Consommateur qui dort** : ajoutez à la file SPSC une méthode `wait_pop()` qui endort le consommateur quand la file est vide, **sans** appel système à chaque `push` quand le consommateur est éveillé.
5. **MPSC à partir de SPSC** : un logger reçoit des messages de N threads. Implémentez-le avec N files SPSC (une par thread producteur, enregistrée via `thread_local`) et un seul thread consommateur qui les parcourt.
6. **Job system** : partez de `work_stealing_test.cpp`. Remplacez le `yield()` des workers inoccupés par un sommeil (`atomic::wait`) et un réveil quand un job est poussé. Ajoutez des **dépendances** : un job ne démarre que lorsque ses parents sont terminés (compteur atomique de dépendances, chapitre 6).

---

# 5.9 Pièges et questions fréquentes

- **« Ma file SPSC marche, j'y ai mis un deuxième producteur. »** Data race. SPSC est un contrat : un seul thread pour `push`, un seul pour `pop`. Documentez-le, et vérifiez-le en Debug (enregistrez l'`id` du premier thread qui appelle `push`, et vérifiez-le à chaque appel).
- **« J'ai mis `head` et `tail` dans la même `struct`, côte à côte. »** False sharing : `alignas(64)`.
- **« Ma capacité est 1000. »** Les masques demandent une puissance de 2 : 1024.
- **« Mon `pop` renvoie une référence vers la case. »** La case peut être réécrite dès que vous avez rendu l'index : copiez ou déplacez la valeur **avant** le `store` *release* qui la rend.
- **« Je pousse des `std::string` dans ma file audio. »** Le producteur alloue (ça va), mais le thread audio détruit la chaîne, donc **libère** de la mémoire : verrou de l'allocateur. Poussez des données trivialement copiables, ou renvoyez les objets à détruire vers un autre thread.
- **« Ma file lock-free est plus lente que ma SafeQueue. »** Si elle est très contendue (MPMC avec beaucoup de threads), c'est possible : la cache line partagée est le goulot, pas le verrou. Réduisez le partage (une file par thread, vol de travail).

---

# 5.10 Références

- Dmitry Vyukov, *Bounded MPMC queue* et ses autres articles sur 1024cores : [1024cores.net](https://www.1024cores.net/home/lock-free-algorithms/queues/bounded-mpmc-queue)
- Erik Rigtorp, *Optimizing a ring buffer for throughput* (l'optimisation des index en cache, mesurée) : [rigtorp.se](https://rigtorp.se/ringbuffer/)
- Erik Rigtorp, [SPSCQueue](https://github.com/rigtorp/SPSCQueue) et [MPMCQueue](https://github.com/rigtorp/MPMCQueue) : implémentations de référence, courtes et lisibles
- D. Chase, Y. Lev, *Dynamic Circular Work-Stealing Deque*, SPAA 2005
- N. M. Lê, A. Pop, A. Cohen, F. Zappa Nardelli, *Correct and Efficient Work-Stealing for Weak Memory Models*, PPoPP 2013
- R. Blumofe, C. Leiserson, *Scheduling Multithreaded Computations by Work Stealing*, JACM 1999
- M. Thompson et al., *Disruptor: High performance alternative to bounded queues for exchanging data between concurrent threads*, LMAX, 2011
- Ross Bencina, *Real-time audio programming 101: time waits for nothing*, 2011 : [rossbencina.com](http://www.rossbencina.com/code/real-time-audio-programming-101-time-waits-for-nothing)
- Timur Doumler, *C++ in the Audio Industry* et *Using locks in real-time audio processing, safely*, CppCon / ADC
- Bibliothèques : [moodycamel::ReaderWriterQueue](https://github.com/cameron314/readerwriterqueue) (SPSC), [moodycamel::ConcurrentQueue](https://github.com/cameron314/concurrentqueue) (MPMC), [Boost.Lockfree](https://www.boost.org/doc/libs/release/libs/lockfree/) (`spsc_queue`, `queue`, `stack`)
