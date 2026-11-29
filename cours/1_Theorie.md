---
title: 1 - Théorie de la concurrence
author: Johann Philippe
---

# 1. Théorie de la concurrence

> Ce cours porte sur la programmation multithread en C++, du point de vue d'un programmeur moteur : créer des threads (Win32 et STL), les synchroniser (verrous, atomiques), et construire les structures de données qui font tourner un moteur moderne (files SPSC / SPMC, job system à vol de travail).
> Ce premier chapitre est **théorique** : il pose le vocabulaire et les modèles mentaux sans lesquels le reste n'est qu'une suite de recettes. Code de démonstration : [code/01_theorie](https://github.com/johannphilippe/gtech3_multithreading/tree/master/cours/code/01_theorie).

## Objectifs de la partie

À la fin, vous devez pouvoir expliquer :

1. Pourquoi la concurrence est apparue, et quels problèmes Dekker, Dijkstra, Peterson et Lamport ont posés et résolus.
2. La différence entre **processus**, **thread logiciel**, **thread matériel** (SMT), **cœur** — et ce que fait l'**ordonnanceur** de l'OS.
3. La différence entre **concurrence** et **parallélisme**, entre ordonnancement **préemptif** et **coopératif**.
4. Ce que disent les lois d'**Amdahl** et de **Gustafson**, et pourquoi 16 cœurs ne rendent pas un jeu 16 fois plus rapide.
5. Les grandes familles de bugs : **race condition**, **data race**, **deadlock**, **livelock**, **famine**, **inversion de priorité**.
6. Pourquoi le CPU et le compilateur **réordonnent** vos instructions, ce qu'est un **modèle mémoire**, et ce que signifie *happens-before*.
7. La hiérarchie des garanties de progression : **bloquant**, **obstruction-free**, **lock-free**, **wait-free**.

Le fil rouge de tout le cours : **un programme concurrent est correct pour *tous* les entrelacements possibles, pas pour celui que vous avez observé**. Un test qui passe ne prouve rien ; un raisonnement, si.

---

# 1.1 Préambule historique

## Penser séquentiellement

Le cerveau humain fait plusieurs choses à la fois, mais notre attention consciente raisonne mieux en *séquences* : nous réduisons naturellement les événements à une suite d'étapes. Michel Raynal en a fait le titre d'un article de synthèse : *60 years of mastering concurrent computing through sequential thinking* (2021). Il en va de même en programmation : un programme séquentiel est beaucoup plus facile à comprendre qu'un programme concurrent, parce qu'il n'a **qu'un seul** ordre d'exécution possible.

## Pourquoi la concurrence est apparue

À partir des années 1960, plusieurs évolutions rendent le modèle « un utilisateur, un programme, un processeur » intenable :

- les **systèmes multi-utilisateurs** (*time-sharing*) : plusieurs personnes partagent la même machine ;
- la **lenteur des entrées-sorties** : pendant qu'un programme attend une bande magnétique, le processeur pourrait travailler pour un autre ;
- les **réseaux** : un serveur doit répondre à plusieurs clients à la fois ;
- bien plus tard (2005), la **fin de la montée en fréquence** des processeurs, qui pousse l'industrie vers le multi-cœur (voir 1.2).

## Dekker, Dijkstra : l'exclusion mutuelle (1959-1965)

Le problème fondateur est celui du **partage de la mémoire** entre plusieurs processus (on dit « processus » à l'époque). On appelle **section critique** la portion de code qui manipule une donnée partagée. Le problème de l'**exclusion mutuelle** : garantir qu'au plus un processus à la fois se trouve dans sa section critique, **en n'utilisant que des lectures et des écritures en mémoire**.

En 1959, le mathématicien néerlandais **Theodorus Dekker** propose la première solution correcte pour deux processus. **Edsger Dijkstra** (aussi connu pour son algorithme de plus court chemin) la publie en 1965 dans *Cooperating Sequential Processes*, puis la généralise à N processus (*Solution of a Problem in Concurrent Programming Control*, CACM, 1965). Il raconte :

> « For almost three years, this solution has been considered a "curiosity", until these issues at the beginning of 1962 suddenly became relevant for me again... »

Leslie Lamport retrace cette histoire dans *The Mutual Exclusion Problem* et dans son hommage à Dijkstra. Les étapes de la réflexion sont instructives, parce que **chaque tentative naïve échoue d'une manière qui a désormais un nom** :

**Tentative 1, le drapeau « je suis dedans ».** Chaque processus regarde si l'autre est dedans, puis lève son drapeau et entre.

```
// processus i
while (flag[other]) {}   // attendre que l'autre sorte
flag[i] = true;          // <- trop tard : l'autre a pu faire la même lecture
section_critique();
flag[i] = false;
```

Les deux processus peuvent lire `flag[other] == false` **en même temps**, puis entrer tous les deux. **Violation de l'exclusion mutuelle.** Le problème : « vérifier puis agir » n'est pas une opération indivisible (on parlera de *check-then-act*).

**Tentative 2, le drapeau « je veux entrer ».** On inverse : d'abord lever son drapeau, ensuite regarder celui de l'autre.

```
flag[i] = true;          // j'annonce mon intention
while (flag[other]) {}   // j'attends que l'autre n'en ait plus
section_critique();
flag[i] = false;
```

L'exclusion est garantie... mais si les deux processus lèvent leur drapeau en même temps, chacun attend l'autre **pour toujours**. C'est le premier **interblocage** (*deadlock*) de l'histoire.

**Tentative 3, le tour.** Une variable `turn` dit à qui c'est le tour. Correct, sans interblocage, mais les processus doivent **alterner strictement** : si l'un ne veut plus entrer, l'autre attend indéfiniment. Ce n'est pas acceptable.

**La solution de Dekker** combine les drapeaux d'intention et le tour : en cas de conflit, celui dont ce n'est pas le tour **baisse temporairement son drapeau** et attend. Dijkstra prouve qu'elle est *deadlock-free* :

> « Suppose both processes are trying to enter the critical section. If neither succeeds, then the value of turn remains constant. It is then easy to see that process number *turn* must eventually wait with flag[turn] equal to `false` while process 1 − *turn* waits with flag[1 − turn] equal to `true`, allowing process *turn* to enter the critical section. »

## Peterson (1981) : la version élégante

En 1981, **Gary Peterson** publie une solution à deux processus bien plus courte, devenue la version de référence dans les manuels :

```cpp
// processus i (other = 1 - i)
flag[i] = true;      // je veux entrer
turn = other;        // mais je te laisse passer en cas d'égalité
while (flag[other] && turn == other) {}
section_critique();
flag[i] = false;
```

Elle garantit trois propriétés, qui sont exactement celles qu'on exige de tout verrou :

| Propriété | Signification | Contre-exemple |
|-----------|---------------|----------------|
| **Exclusion mutuelle** (*safety*) | jamais deux processus dans la section critique | tentative 1 |
| **Absence d'interblocage** (*deadlock freedom*, *liveness*) | si quelqu'un veut entrer, *quelqu'un* finit par entrer | tentative 2 |
| **Absence de famine** (*starvation freedom*) | si *je* veux entrer, *je* finis par entrer | tentative 3 si l'autre s'arrête ; un verrou « injuste » |

**Attention** : sur un processeur moderne, l'algorithme de Peterson écrit avec des variables ordinaires **ne fonctionne pas**. On verra pourquoi en 1.6 ; la démonstration [peterson.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/01_theorie/peterson.cpp) le montre en vrai.

## Lamport (1974) : la boulangerie

**Leslie Lamport** (prix Turing 2013) propose en 1974 l'**algorithme de la boulangerie** : comme chez le boulanger, chaque processus prend un numéro, et le plus petit numéro entre. Il fonctionne pour N processus, garantit l'ordre d'arrivée (*FIFO fairness*), et — fait remarquable — ne suppose même pas que les lectures et écritures soient atomiques. Lamport est aussi l'auteur de deux idées qui structurent ce cours :

- la **cohérence séquentielle** (1979), le modèle mémoire « intuitif » (section 1.6) ;
- la relation ***happens-before*** (*Time, Clocks, and the Ordering of Events in a Distributed System*, 1978), qui est aujourd'hui le cœur du modèle mémoire C++.

## Dijkstra (1965-1968) : sémaphores et THE

Les algorithmes précédents font de l'**attente active** (*busy waiting*) : le processus qui attend tourne en boucle et consomme le processeur. Dijkstra introduit le **sémaphore** : un compteur entier avec deux opérations indivisibles, fournies par le système :

- **P** (*proberen*, « essayer », aujourd'hui `acquire` / `wait`) : si le compteur est > 0, le décrémenter ; sinon **endormir** le processus ;
- **V** (*verhogen*, « incrémenter », aujourd'hui `release` / `signal`) : incrémenter le compteur et réveiller un processus endormi.

Un sémaphore initialisé à 1 est un verrou d'exclusion mutuelle ; initialisé à N, il limite à N le nombre de processus simultanés. Il l'utilise dans le système **THE** (Technische Hogeschool Eindhoven, 1968, sur l'Electrologica X8), un des premiers systèmes multiprogrammés, structuré en couches : la couche 0 est l'**ordonnanceur**. Dijkstra formule aussi le problème du **dîner des philosophes** (1965), devenu l'exemple canonique de l'interblocage.

## Hoare, Brinch Hansen (1973-1974) : les moniteurs

Les sémaphores sont puissants mais faciles à mal utiliser (un `V` oublié bloque tout). **Per Brinch Hansen** et **Tony Hoare** proposent le **moniteur** : un objet dont les méthodes s'exécutent en exclusion mutuelle, et dans lequel un thread peut attendre une **condition** (*condition variable*). Le couple `std::mutex` + `std::condition_variable` que vous utiliserez au chapitre 3 est exactement un moniteur « à la main ». En 1978, Hoare publie aussi *Communicating Sequential Processes* (CSP) : des processus qui ne partagent rien et communiquent par **messages** — l'ancêtre des canaux de Go et des files de messages de nos moteurs.

## Herlihy (1991) : la hiérarchie des objets

En 1991, **Maurice Herlihy** publie *Wait-Free Synchronization*. Il démontre qu'avec des lectures et écritures seules, on ne peut pas construire certaines structures concurrentes sans verrou, et que l'instruction **compare-and-swap** (CAS) est *universelle* : elle permet de construire n'importe quelle structure de données sans verrou. C'est la fondation théorique du chapitre 4. Herlihy et Shavit en ont tiré le manuel de référence, *The Art of Multiprocessor Programming*.

## Retenir de l'histoire

Ces algorithmes sont théoriques, pensés pour une machine où chaque lecture voit la dernière écriture. Les machines modernes sont bien plus complexes (caches, réordonnancement, plusieurs cœurs), mais elles fournissent aussi des **instructions atomiques** et un **OS** qui font le travail difficile. Ce qui reste vrai, et ne changera jamais : **on ne sait jamais où en sont les autres threads**. Tout le cours découle de cette phrase.

---

# 1.2 Le matériel

## La fin du « free lunch » (2005)

Jusqu'au milieu des années 2000, il suffisait d'attendre la génération de processeurs suivante pour qu'un programme aille plus vite. Vers 2005, le *Dennard scaling* s'arrête : réduire la taille des transistors ne permet plus d'augmenter la fréquence sans faire fondre la puce. Les fabricants mettent alors **plusieurs cœurs** sur une même puce (IBM POWER4 en 2001, puis Intel Core 2 Duo et AMD Athlon 64 X2 en 2005-2006).

> « The free lunch is over. »
> — Herb Sutter, *The Free Lunch Is Over: A Fundamental Turn Toward Concurrency in Software*, Dr. Dobb's Journal, 2005

La conséquence est brutale : un programme **séquentiel** n'accélère plus avec le matériel. Pour en profiter, le logiciel doit être réécrit pour être **parallèle**. Côté jeu vidéo, la Xbox 360 (3 cœurs, 2005) et la PS3 (Cell : 1 cœur + 6 SPU, 2006) forcent toute l'industrie à faire ce virage ; la PS4 et la Xbox One (8 cœurs Jaguar, 2013) le rendent définitif. Aujourd'hui, même un microcontrôleur ESP32 a deux cœurs.

## Cœurs et threads matériels (SMT)

Le mot *thread* désigne deux choses différentes :

- le **thread matériel** (*hardware thread*, *logical processor*) : un contexte d'exécution physique dans un cœur ;
- le **thread logiciel** (*software thread*, *OS thread*) : une suite d'instructions gérée par l'OS (section 1.3).

Un cœur moderne a beaucoup d'unités de calcul, qui restent souvent inoccupées (en attente de la mémoire, d'une division...). Le **SMT** (*Simultaneous Multi-Threading*, appelé *Hyper-Threading* chez Intel) duplique les registres et l'état d'un cœur pour qu'il exécute **deux flux d'instructions** en même temps, qui se partagent les unités de calcul et les caches. L'OS voit chaque thread matériel comme un processeur à part entière.

![Liste de processeurs Intel : cœurs et threads](assets/intel_list.png "Liste processeurs")

Ordres de grandeur :

- deux threads SMT sur un même cœur ne vont **pas** deux fois plus vite qu'un seul : le gain typique est de 0 à 30 %, parfois négatif si les deux threads se battent pour le même cache ;
- les processeurs **hybrides** (Intel Alder Lake et suivants : cœurs *P* performants et cœurs *E* économes ; ARM big.LITTLE sur mobile) n'ont pas tous des cœurs de même vitesse. Le *Thread Director* d'Intel aide l'ordonnanceur à placer les threads.

En C++, `std::thread::hardware_concurrency()` renvoie le nombre de **threads matériels**. Conséquence pratique : dans un programme de calcul pur, où chaque thread calcule sans jamais attendre, **créer plus de threads logiciels que de threads matériels ne sert à rien** ; ça ajoute même des changements de contexte. C'est pour ça que `make -j8` ou les job systems dimensionnent leur pool sur le nombre de cœurs.

## Caches et cohérence

Chaque cœur a ses propres caches L1 et L2 ; le L3 est partagé (souvent par groupe de cœurs). Une même adresse peut donc exister en **plusieurs copies** dans plusieurs caches. Le **protocole de cohérence** (MESI et ses variantes : MOESI chez AMD, MESIF chez Intel) garantit que les cœurs ne voient jamais deux valeurs différentes pour la même ligne **une fois les écritures arrivées dans le cache** :

| État | Signification |
|------|---------------|
| **M**odified | ce cœur a la seule copie, et elle a été modifiée |
| **E**xclusive | ce cœur a la seule copie, identique à la mémoire |
| **S**hared | plusieurs cœurs ont une copie en lecture |
| **I**nvalid | la copie n'est plus valable |

Pour **écrire** dans une ligne, un cœur doit d'abord l'obtenir en exclusivité, ce qui **invalide** les copies des autres cœurs. Deux conséquences qui reviendront tout le cours :

1. **L'unité de partage est la cache line (64 octets), pas la variable.** Deux threads qui écrivent dans deux variables différentes situées sur la même ligne se la volent à chaque écriture : c'est le **false sharing** ([false_sharing.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/04_atomiques/false_sharing.cpp) : 50 fois plus lent, mesuré).
2. **Écrire dans une donnée partagée coûte cher**, même avec une instruction atomique : quelques dizaines à centaines de cycles quand la ligne doit traverser la puce. Une donnée partagée en **lecture seule** est gratuite (état *Shared*).

## Du côté de l'OS : processus, threads, ordonnanceur

Un **processus** est un programme en cours d'exécution : un espace d'adressage (sa mémoire virtuelle), des ressources (fichiers, handles), et **au moins un thread**. Un **thread** est un fil d'exécution à l'intérieur d'un processus : il a sa propre **pile**, ses propres **registres** (dont le pointeur d'instruction), et éventuellement son stockage local (*thread-local storage*). Tout le reste — le tas, les variables globales, le code — est **partagé** par tous les threads du processus. C'est la force et le danger du multithreading.

| | Processus | Thread |
|-|-----------|--------|
| Mémoire | isolée (espace d'adressage propre) | partagée avec les autres threads du processus |
| Création | coûteuse (ms) | moins coûteuse (~10-50 µs) |
| Communication | IPC : pipes, sockets, mémoire partagée explicite | mémoire commune (et donc synchronisation) |
| Crash | n'affecte que lui | tue tout le processus |

L'**ordonnanceur** (*scheduler*) de l'OS décide, à chaque instant, quel thread logiciel s'exécute sur quel thread matériel. Il dispose d'informations par thread (priorité, temps déjà consommé, affinité) et interrompt les threads à intervalles réguliers (le **quantum**, de l'ordre de quelques dizaines de millisecondes sous Windows) ou lorsqu'un thread se bloque (attente d'un verrou, d'un fichier, `Sleep`).

Changer de thread sur un cœur s'appelle un **changement de contexte** (*context switch*) : sauvegarder les registres, charger ceux du nouveau thread, et souvent perdre le contenu « chaud » des caches. Coût direct : 1 à 5 µs ; coût indirect (caches froids) : souvent davantage. C'est pour ça qu'on évite de créer un thread par tâche (chapitre 6 : pool de threads, job system).

Windows, macOS et Linux sont des systèmes **généralistes** (*general purpose*) : ils font tourner en même temps le jeu, le navigateur, Discord, l'antivirus, les pilotes... Il faut retenir une chose : **même dans un programme multithread, on ne dispose jamais pleinement d'un cœur**. Votre thread peut être suspendu n'importe quand, pendant n'importe quelle durée, entre n'importe quelles deux instructions. Un système **temps réel** (FreeRTOS, voir chapitre 6) offre au contraire des garanties strictes sur l'ordre et les délais d'exécution.

Pour observer tout ça sous Windows : le *Gestionnaire des tâches* (onglet Performances : cœurs logiques), le *Moniteur de ressources* (threads par processus), et *Process Explorer* de Sysinternals (threads, piles, priorités).

---

# 1.3 Concepts clés

## Concurrence vs parallélisme

![Concurrence vs parallélisme](assets/concurrency_vs_parallelism.png)

- La **concurrence** est une propriété de la *structure* du programme : plusieurs tâches progressent **pendant la même période**, en s'entrelaçant. Elle existe même sur un seul cœur (l'OS alterne les threads). Exemples : coroutines, `async`/`await` en JavaScript ou C#, *green threads* des langages interprétés (le *Global Interpreter Lock* de Python empêche deux threads Python d'exécuter du bytecode en même temps).
- Le **parallélisme** est une propriété de l'*exécution* : plusieurs tâches s'exécutent **au même instant** sur plusieurs unités de calcul. Il demande du matériel (plusieurs cœurs, ou du SIMD).

Rob Pike le résume : *« Concurrency is about dealing with lots of things at once. Parallelism is about doing lots of things at once. »* Les threads permettent les deux.

Par défaut, les threads **partagent la mémoire**. D'autres modèles l'évitent : les *isolates* de Dart ou les processus d'Erlang sont de vrais fils parallèles qui ne partagent **rien** et communiquent par **messages** (une copie). On perd en performance brute, on gagne l'absence de data races par construction. Les files de messages de ce cours (chapitres 3 et 5) apportent une partie de cet avantage en C++.

## Préemptif vs coopératif

- **Préemptif** : l'ordonnanceur peut interrompre une tâche **à tout moment** pour en exécuter une autre. C'est le cas des threads de l'OS. Avantage : une tâche qui boucle ne bloque pas les autres. Inconvénient : on ne sait jamais où on sera interrompu, donc tout accès partagé doit être protégé.
- **Coopératif** (non préemptif) : c'est la tâche elle-même qui **cède la main** (*yield*) à des points précis. C'est le cas des **coroutines** et des **fibres** (chapitre 6). Avantage : pas d'interruption surprise. Inconvénient : une tâche qui ne cède jamais bloque tout.

## Tâches *CPU-bound* et *I/O-bound*

- Une tâche **CPU-bound** passe son temps à calculer (physique, pathfinding, compression). La paralléliser n'a de sens que s'il y a des cœurs libres ; au-delà de `hardware_concurrency()` threads, rien ne va plus vite.
- Une tâche **I/O-bound** passe son temps à attendre (disque, réseau, GPU). Un thread dédié (ou des E/S asynchrones) permet de ne pas bloquer le reste ; on peut en avoir plus que de cœurs puisqu'ils dorment.

## Parallélisme de tâches vs parallélisme de données

- **Parallélisme de tâches** (*task parallelism*) : des travaux **différents** en même temps. Exemple : un thread audio, un thread de rendu, un thread de chargement. Simple, mais limité au nombre de systèmes, et souvent déséquilibré.
- **Parallélisme de données** (*data parallelism*) : le **même** travail sur des morceaux différents d'un grand ensemble. Exemple : mettre à jour 10 000 particules en coupant le tableau en 16 tranches. C'est ce qui passe à l'échelle avec le nombre de cœurs, et c'est ce que font les job systems.

---

# 1.4 Ce que le parallélisme peut rapporter : Amdahl et Gustafson

## La loi d'Amdahl (1967)

Gene Amdahl (architecte de l'IBM System/360) observe qu'une partie de tout programme reste **séquentielle**. Si une fraction `p` du temps d'exécution est parallélisable et qu'on dispose de `N` cœurs, l'accélération maximale est :

```
                    1
S(N) = -------------------------
         (1 - p)  +  p / N

et quand N -> infini :  S = 1 / (1 - p)
```

| Partie parallélisable `p` | 4 cœurs | 8 cœurs | 16 cœurs | infini |
|---------------------------|---------|---------|----------|--------|
| 50 % | 1,6x | 1,8x | 1,9x | **2x** |
| 75 % | 2,3x | 2,9x | 3,4x | **4x** |
| 90 % | 3,1x | 4,7x | 6,4x | **10x** |
| 95 % | 3,5x | 5,9x | 9,1x | **20x** |
| 99 % | 3,9x | 7,5x | 13,9x | **100x** |

Leçon : **c'est la partie séquentielle qui décide**. Un moteur dont 10 % de la frame reste sur le thread principal ne dépassera jamais 10x, quel que soit le nombre de cœurs. Et la loi est optimiste : elle ignore le coût de la synchronisation, qui *augmente* avec N.

## La loi de Gustafson (1988)

John Gustafson fait remarquer qu'en pratique, on ne garde pas la taille du problème fixe : avec plus de cœurs, on traite **plus de données** dans le même temps. Si `s` est la fraction séquentielle mesurée sur la machine parallèle :

```
S(N) = N - s × (N - 1)
```

C'est exactement ce que fait un jeu : avec plus de cœurs, on n'affiche pas la même scène plus vite, on affiche **plus d'entités, plus de particules, une IA plus riche** à 60 images par seconde. Amdahl et Gustafson ne se contredisent pas : ils répondent à deux questions différentes (même travail plus vite / plus de travail dans le même temps).

## Le budget de frame

Dans un jeu, la contrainte est la **latence d'une frame** : 16,6 ms à 60 Hz, 8,3 ms à 120 Hz. Le parallélisme sert à faire tenir plus de travail dans ce budget. La question n'est donc jamais « combien de threads ? » mais « **quel est le chemin critique de ma frame**, et comment le raccourcir ? ». On y reviendra au chapitre 6 avec les graphes de tâches.

---

# 1.5 Les familles de bugs

## Race condition et data race

Ce sont deux notions différentes, souvent confondues :

- Une **data race** est une notion *précise* du standard C++ : deux threads accèdent à **la même zone mémoire**, **au moins un des deux écrit**, ces accès ne sont **pas atomiques**, et **rien ne les ordonne** (aucune relation *happens-before*, section 1.6). En C++, une data race est un **comportement indéfini** (*undefined behavior*) : le programme n'a plus aucun sens, le compilateur a le droit de tout faire.
- Une **race condition** est un *bug logique* : le résultat dépend de l'ordre d'exécution des threads. On peut en avoir **sans data race**, avec des opérations parfaitement atomiques.

L'exemple canonique de data race, `counter++` exécuté par deux threads :

```
counter++  se compile en trois étapes :   load  r, [counter]
                                         add   r, 1
                                         store [counter], r

Thread A           Thread B           counter
load  r=0                               0
                   load  r=0            0
add   r=1                               0
                   add   r=1            0
store 1                                 1
                   store 1              1   <- une incrémentation perdue
```

La démonstration [data_race.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/01_theorie/data_race.cpp) perd **environ la moitié** des incrémentations (2 threads, 1 000 000 chacun, résultat ~1 000 000 au lieu de 2 000 000).

Un exemple de race condition **sans** data race :

```cpp
std::atomic<int> stock{1};
if (stock.load() > 0)      // A et B voient tous les deux 1
    stock.fetch_sub(1);    // A et B décrémentent : stock = -1
```

Chaque opération est atomique, mais la *séquence* « vérifier puis agir » ne l'est pas : c'est la tentative 1 de Dekker, cinquante ans plus tard. La solution est de rendre la séquence entière indivisible (un verrou, ou un `compare_exchange`, chapitre 4).

## Atomicité et invariants

Une donnée structurée a des **invariants** : « `size` vaut le nombre d'éléments », « la somme des comptes bancaires est constante », « `next` pointe vers un nœud valide ». Une opération les brise temporairement (au milieu d'un `push_back`, `size` est faux). En séquentiel, personne ne voit cet état intermédiaire ; en concurrent, **un autre thread peut l'observer**. Le rôle de la synchronisation est précisément de rendre chaque opération **atomique du point de vue des autres** : soit elle n'a pas commencé, soit elle est finie.

## Deadlock (interblocage)

Un groupe de threads s'attendent mutuellement, et aucun ne peut progresser :

```
Thread A détient le verrou 1 et attend le verrou 2.
Thread B détient le verrou 2 et attend le verrou 1.
```

Coffman, Elphick et Shoshani (1971) ont montré qu'un interblocage nécessite **quatre conditions simultanées** — il suffit d'en casser une pour l'empêcher :

| Condition de Coffman | Signification | Comment la casser |
|----------------------|---------------|-------------------|
| Exclusion mutuelle | la ressource ne se partage pas | données immuables, copies par thread |
| *Hold and wait* | on garde un verrou en attendant un autre | prendre tous les verrous d'un coup (`std::scoped_lock`) |
| Pas de préemption | on ne peut pas retirer un verrou à un thread | `try_lock` + relâcher et réessayer |
| **Attente circulaire** | A attend B qui attend A | **ordre global** d'acquisition des verrous |

En pratique, la règle numéro un est la dernière : **toujours prendre les verrous dans le même ordre** (par exemple par adresse, ou par « niveau » dans une hiérarchie). La démonstration [deadlock.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/03_verrous/deadlock.cpp) se fige en vrai.

Le **dîner des philosophes** de Dijkstra illustre exactement ce problème : cinq philosophes autour d'une table, une fourchette entre chaque paire, il en faut deux pour manger. Si chacun prend sa fourchette gauche en même temps, tout le monde attend la droite pour toujours. Solution classique : numéroter les fourchettes et toujours prendre la plus petite d'abord (ordre global).

## Livelock

Les threads ne sont pas bloqués, ils s'exécutent... mais passent leur temps à **réagir les uns aux autres** sans progresser. Comme deux personnes qui se croisent dans un couloir et s'écartent du même côté, encore et encore. Exemple : deux threads qui font `try_lock` sur deux verrous, échouent, relâchent, réessayent au même rythme. Remède : introduire de l'asymétrie ou un délai aléatoire (*backoff*).

## Famine (*starvation*)

Un thread n'obtient **jamais** la ressource, parce que d'autres passent toujours avant lui. Exemples : un verrou lecteurs/écrivain qui favorise les lecteurs (un écrivain attend indéfiniment s'il y a toujours un lecteur), un spinlock sans équité, un thread de faible priorité sur un système chargé.

## Inversion de priorité

Un thread de **haute** priorité attend un verrou détenu par un thread de **basse** priorité, lequel ne s'exécute jamais parce qu'un thread de priorité **moyenne** occupe le processeur. Résultat : la haute priorité est bloquée par la moyenne. Le cas célèbre est celui de la sonde **Mars Pathfinder** (1997), qui redémarrait en boucle sur Mars ; l'équipe a corrigé le bug à distance en activant l'**héritage de priorité** sur le mutex de VxWorks (le détenteur du verrou hérite temporairement de la priorité la plus haute de ceux qui l'attendent). Dans un moteur, le risque typique est le **thread audio** (haute priorité) qui prend un verrou partagé avec un thread de chargement : c'est une des raisons pour lesquelles le code audio temps réel est écrit sans verrou (chapitre 5).

## Les heisenbugs

Tous ces bugs ont un point commun : ils dépendent du **timing**. Ils disparaissent quand on ajoute un `printf` (qui prend un verrou interne et ralentit le thread), quand on lance en Debug, ou quand on attache le débogueur. Jim Gray les a appelés **heisenbugs**. Conséquences :

- on ne « teste » pas la correction d'un code concurrent, on la **raisonne**, puis on la teste en **stress** (millions d'itérations, plus de threads que de cœurs) ;
- on utilise des outils qui détectent les data races **même quand elles ne provoquent pas de bug visible** : **ThreadSanitizer** (Clang/GCC, `-fsanitize=thread`), et sous Windows les outils de Visual Studio (chapitre 6).

---

# 1.6 Le modèle mémoire

C'est la partie la plus difficile du cours, et la plus importante pour comprendre les chapitres 4 et 5.

## La cohérence séquentielle (Lamport, 1979)

Le modèle mental naturel est celui-ci : il existe **un seul ordre global** de toutes les opérations mémoire de tous les threads, qui respecte l'ordre du code source de chaque thread. Chaque lecture voit la dernière écriture dans cet ordre. Lamport l'a nommé **cohérence séquentielle** (*sequential consistency*, SC). Tous les algorithmes de 1.1 supposent ce modèle.

**Aucun processeur moderne ne garantit la cohérence séquentielle par défaut.** Et aucun compilateur non plus.

## Qui réordonne, et pourquoi ?

**Le compilateur.** Tant que le résultat est le même *pour un seul thread*, il a le droit de déplacer, fusionner ou supprimer des accès mémoire. Exemple :

```cpp
bool ready = false;
int  data  = 0;

void producer() { data = 42; ready = true; }   // le compilateur peut inverser les deux écritures
void consumer() { while (!ready) {} use(data); } // ou lire ready UNE SEULE fois, et boucler à l'infini
```

Pour un seul thread, inverser `data = 42` et `ready = true` ne change rien ; garder `ready` dans un registre au lieu de le relire non plus. Pour deux threads, c'est fatal.

**Le processeur.** Pour ne pas attendre la mémoire (~100 ns), un cœur :

- place ses écritures dans un **store buffer** et continue sans attendre qu'elles atteignent le cache ;
- exécute les instructions **dans le désordre** (*out-of-order*) et **spéculativement** ;
- sur ARM et POWER, peut même rendre des écritures visibles aux autres cœurs dans un ordre différent de celui du programme.

## Le litmus test *Store Buffering*

```
x = y = 0 au départ

Thread 1        Thread 2
x = 1;          y = 1;
r1 = y;         r2 = x;
```

En cohérence séquentielle, l'une des deux écritures vient forcément en premier dans l'ordre global, donc au moins un des deux threads lit 1 : `r1 == 0 && r2 == 0` est impossible. Sur un vrai processeur x86, chaque cœur met son écriture dans son store buffer, puis lit l'autre variable dans le cache, où l'écriture de l'autre cœur n'est pas encore arrivée. **Les deux lisent 0.** La démonstration [store_buffer.cpp](https://github.com/johannphilippe/gtech3_multithreading/blob/master/cours/code/01_theorie/store_buffer.cpp) l'observe en vrai (une vingtaine de fois sur 20 000 essais sur un Ryzen) ; avec `memory_order_seq_cst`, jamais.

C'est exactement ce qui casse Peterson : `flag[me] = true` reste dans le store buffer pendant que `flag[other]` est lu. Les deux threads entrent dans la section critique.

## Les modèles matériels

| Architecture | Modèle | Ce qui peut être réordonné |
|--------------|--------|----------------------------|
| x86 / x86-64 (PC, PS5, Xbox Series) | **TSO** (*Total Store Order*), fort | seulement une écriture suivie d'une lecture (le store buffer) |
| ARMv8 / AArch64 (Switch, mobile, Apple M) | faible | presque tout, sauf dépendances de données |
| POWER (Xbox 360, PS3, Wii U) | très faible | presque tout, et les écritures ne sont pas vues dans le même ordre par tous |

C'est un piège classique : un code « qui marche » sur PC peut casser sur Switch ou sur Mac M1, parce que x86 cache une grande partie des réordonnancements. **On ne programme jamais pour le modèle du processeur, on programme pour le modèle du langage** : le compilateur traduit ensuite vers les bonnes instructions pour chaque architecture.

## Le modèle mémoire C++ (C++11)

Avant C++11, le langage ne connaissait pas les threads : tout dépendait de l'OS et du compilateur. Depuis C++11 (travail de Hans Boehm, Sarita Adve et d'autres), le standard définit un modèle mémoire précis. Ses idées essentielles :

1. **Un programme sans data race se comporte comme s'il était séquentiellement cohérent** (*SC for DRF*, *sequential consistency for data-race-free programs*). Tant que vous protégez tout accès partagé par un mutex ou des atomiques `seq_cst`, vous pouvez raisonner avec le modèle intuitif. C'est la garantie la plus importante du cours.
2. **Une data race est un comportement indéfini.** Pas « une valeur un peu fausse » : indéfini.
3. Les **atomiques** (`std::atomic<T>`) sont les seules variables qu'on a le droit de lire et d'écrire depuis plusieurs threads sans verrou. Chaque opération atomique prend un **ordre mémoire** qui dit quelles garanties d'ordre elle apporte (chapitre 4).

## *Sequenced-before*, *synchronizes-with*, *happens-before*

Le standard raisonne avec trois relations entre opérations :

- **sequenced-before** : dans un même thread, A est avant B dans le code ;
- **synchronizes-with** : une opération de *libération* dans un thread (déverrouiller un mutex, un `store` atomique *release*) est **vue** par une opération d'*acquisition* dans un autre thread (verrouiller ce mutex, un `load` *acquire* qui lit la valeur écrite) ;
- **happens-before** : la combinaison transitive des deux précédentes.

**Règle d'or : si l'écriture W happens-before la lecture R, alors R voit W (ou une écriture plus récente). Si aucune des deux ne happens-before l'autre et qu'au moins une n'est pas atomique, c'est une data race.**

```
Thread producteur                       Thread consommateur
data = 42;              (1)
   | sequenced-before
ready.store(true, release);  (2) ---synchronizes-with---> ready.load(acquire) == true  (3)
                                                             | sequenced-before
                                                          use(data);   (4)  -> voit 42

(1) happens-before (4)  :  pas de data race sur `data`, alors que `data` n'est pas atomique.
```

C'est le motif de **publication** (*message passing*), et vous le retrouverez dans **toutes** les structures du chapitre 5. Un mutex fonctionne exactement ainsi : `unlock()` est une libération, le `lock()` suivant une acquisition ; tout ce qui a été écrit avant `unlock` est visible après `lock`.

## Et `volatile` ?

En C++, `volatile` signifie « cet accès a des effets de bord, ne le supprime pas » (registres matériels, mémoire mappée). Il **ne** rend **pas** l'accès atomique, et **n'empêche pas** le processeur de réordonner. Ce n'est **pas** un outil de synchronisation entre threads (contrairement à Java ou C#, où le mot a un autre sens). MSVC a historiquement donné à `volatile` une sémantique acquire/release (`/volatile:ms`, par défaut sur x86/x64 mais pas sur ARM) : n'en dépendez jamais, utilisez `std::atomic`.

---

# 1.7 Les garanties de progression

Que se passe-t-il si un thread est **suspendu indéfiniment** par l'ordonnanceur au pire moment ? La réponse classe les algorithmes concurrents en quatre familles, de la plus faible à la plus forte :

| Garantie | Définition | Exemple |
|----------|------------|---------|
| **Bloquant** | un thread suspendu peut empêcher **tous** les autres de progresser | tout verrou : mutex, spinlock, section critique |
| **Obstruction-free** | un thread qui s'exécute **seul** (les autres suspendus) termine en un nombre fini d'étapes | rare en pratique |
| **Lock-free** | à tout moment, **au moins un** thread progresse ; un thread individuel peut échouer et réessayer indéfiniment | pile de Treiber, boucle de `compare_exchange` |
| **Wait-free** | **chaque** thread termine en un nombre **borné** d'étapes, quoi que fassent les autres | `fetch_add` sur x86, file SPSC, triple buffer |

Trois remarques importantes :

1. **« Lock-free » ne veut pas dire « sans instruction `lock` », ni « sans verrou visible ».** Un spinlock écrit avec des atomiques est **bloquant** : si le thread qui le détient est suspendu, tous les autres tournent dans le vide. Inversement, une structure lock-free utilise massivement des instructions atomiques (préfixe `lock` sur x86).
2. **Lock-free ne veut pas dire plus rapide.** Un `std::mutex` peu contendu coûte ~20 ns ; une structure lock-free mal conçue peut faire pire (ping-pong de cache lines, boucles de CAS qui échouent). L'intérêt principal du lock-free est la **garantie** : pas d'interblocage, pas d'inversion de priorité, pas de blocage si un thread est préempté. C'est essentiel pour un **thread audio** ou un thread temps réel.
3. `std::atomic<T>::is_lock_free()` répond à une autre question : « cette opération atomique est-elle implémentée par une instruction matérielle, ou par un verrou caché ? ». Pour les types de 1, 2, 4 et 8 octets sur x86-64, c'est une instruction ; pour une grosse `struct`, la bibliothèque utilise un verrou.

---

# 1.8 Quand utiliser des threads ?

Le multithreading n'est pas une optimisation qu'on ajoute à la fin : c'est une **architecture**. Un programme multithread se conçoit dès le départ autour des données partagées, des points de synchronisation et du chemin critique.

**Bonnes raisons**

- **Ne pas bloquer** une partie interactive pendant une tâche lente : chargement d'assets, compilation de shaders, sauvegarde, requêtes réseau, pendant que le jeu continue de tourner et d'afficher.
- **Respecter une contrainte temps réel** : le thread audio doit remplir son buffer toutes les ~5 ms, quoi qu'il arrive au reste du jeu.
- **Utiliser tous les cœurs** pour un travail parallèle par nature : mise à jour de milliers d'entités, animation, physique, culling, génération procédurale, pathfinding de nombreux agents.
- **Serveurs** : traiter de nombreux clients en parallèle.

**Mauvaises raisons**

- « Un thread par système, pour faire propre » : 5 threads (physique, IA, audio, réseau, rendu) qui se synchronisent à chaque frame, c'est surtout 5 threads qui s'attendent. Le parallélisme de données (job system) passe mieux à l'échelle.
- Paralléliser un travail de quelques microsecondes : le coût de la synchronisation dépasse le gain.
- Paralléliser avant d'avoir **mesuré** : sans profileur, on parallélise la mauvaise partie (Amdahl).

**Architectures classiques dans un moteur** (détaillées au chapitre 6)

- **Thread principal + threads dédiés** : jeu, rendu, audio, streaming. Le rendu travaille souvent sur la frame N-1 pendant que la simulation calcule la frame N (*pipelining*).
- **Job system** : un pool de *workers* (un par cœur) exécute de petites tâches, organisées en graphe de dépendances. C'est l'architecture de tous les moteurs modernes (Naughty Dog, Unity DOTS, Unreal Task Graph, Frostbite).

---

# 1.9 Pièges et questions fréquentes

- **« Mon code marche, donc il est correct. »** Non. Il marche pour les entrelacements que vous avez observés, sur ce processeur, avec ce compilateur, à ce niveau d'optimisation. Raisonnez, puis passez ThreadSanitizer.
- **« Sur x86, je n'ai pas besoin d'atomiques pour un `bool` ou un `int`. »** Le *processeur* ne déchirera pas une écriture alignée de 4 octets, mais le *compilateur* peut garder la valeur dans un registre, fusionner les écritures ou les réordonner. C'est une data race, donc un comportement indéfini. Utilisez `std::atomic`.
- **« `volatile` suffit. »** Non (section 1.6).
- **« Plus de threads = plus rapide. »** Jusqu'au nombre de threads matériels, et seulement pour la partie parallélisable (Amdahl), et seulement si le coût de synchronisation est négligeable.
- **« Lock-free = rapide. »** Lock-free = garantie de progression. La vitesse se mesure.
- **« Un thread détaché, c'est pratique. »** C'est un thread qu'on ne peut plus attendre ni arrêter proprement ; s'il touche une donnée détruite à la fin de `main`, c'est un comportement indéfini.

---

# 1.10 Références

**Articles fondateurs**

- E. W. Dijkstra, *Solution of a Problem in Concurrent Programming Control*, CACM, 1965
- E. W. Dijkstra, *Cooperating Sequential Processes*, 1965 : [EWD123](https://www.cs.utexas.edu/~EWD/transcriptions/EWD01xx/EWD123.html)
- L. Lamport, *A New Solution of Dijkstra's Concurrent Programming Problem* (boulangerie), CACM, 1974
- L. Lamport, *How to Make a Multiprocessor Computer That Correctly Executes Multiprocess Programs*, 1979
- L. Lamport, *Time, Clocks, and the Ordering of Events in a Distributed System*, 1978
- L. Lamport, *The Mutual Exclusion Problem* et son texte sur Dijkstra : [PDF](https://lamport.azurewebsites.net/pubs/dijkstra.pdf)
- G. L. Peterson, *Myths About the Mutual Exclusion Problem*, Information Processing Letters, 1981
- C. A. R. Hoare, *Monitors: An Operating System Structuring Concept*, CACM, 1974
- E. G. Coffman, M. Elphick, A. Shoshani, *System Deadlocks*, ACM Computing Surveys, 1971
- M. Herlihy, *Wait-Free Synchronization*, ACM TOPLAS, 1991
- G. Amdahl, *Validity of the Single Processor Approach to Achieving Large Scale Computing Capabilities*, 1967
- J. Gustafson, *Reevaluating Amdahl's Law*, CACM, 1988
- M. Raynal, *60 years of mastering concurrent computing through sequential thinking* : [HAL](https://hal.science/hal-03162635v1/document)
- H. Sutter, *The Free Lunch Is Over*, 2005 : [gotw.ca](http://www.gotw.ca/publications/concurrency-ddj.htm)
- H.-J. Boehm, S. Adve, *Foundations of the C++ Concurrency Memory Model*, PLDI 2008

**Livres**

- Anthony Williams, *C++ Concurrency in Action*, 2e éd., Manning, 2019. **LA référence** pour la partie C++ du cours.
- Maurice Herlihy, Nir Shavit, *The Art of Multiprocessor Programming*, 2e éd., 2020. La référence théorique.
- Paul McKenney, *Is Parallel Programming Hard, And, If So, What Can You Do About It?* : [gratuit](https://kernel.org/pub/linux/kernel/people/paulmck/perfbook/perfbook.html)
- Mara Bos, *Rust Atomics and Locks*, O'Reilly, 2023 : [gratuit en ligne](https://marabos.nl/atomics/). En Rust, mais le meilleur texte récent sur les atomiques et le matériel ; tout s'applique au C++.
- Jason Gregory, *Game Engine Architecture*, 3e éd. : chapitre *Parallelism and Concurrent Programming*.

**Conférences (vidéos)**

- Herb Sutter, *atomic<> Weapons: The C++ Memory Model and Modern Hardware*, C++ and Beyond 2012 (2 parties)
- Rob Pike, *Concurrency Is Not Parallelism*, 2012
- Fedor Pikus, *C++ atomics, from basic to advanced*, CppCon 2017

**Outils**

- Jeff Preshing, *Memory Reordering Caught in the Act* (le litmus test de ce chapitre) : [preshing.com](https://preshing.com/20120515/memory-reordering-caught-in-the-act/)
- Sysinternals Process Explorer, Coreinfo
