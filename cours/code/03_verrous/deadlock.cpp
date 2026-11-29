// Deadlock classique (transfert bancaire) et ses remèdes.
//   transfer(a, b) verrouille a puis b ; transfer(b, a) verrouille b puis a.
//   Si les deux s'exécutent en même temps : chacun tient un verrou et attend l'autre.
//
// Lancer avec l'argument "deadlock" pour voir le programme se figer.
// Sans argument : version corrigée avec std::scoped_lock (algorithme d'évitement).
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>

struct Account
{
    std::mutex m;
    long long balance = 1000;
};

void transfer_deadlock(Account& from, Account& to, int amount)
{
    std::lock_guard l1(from.m);
    std::this_thread::sleep_for(std::chrono::microseconds(1)); // élargit la fenêtre du bug
    std::lock_guard l2(to.m);
    from.balance -= amount;
    to.balance += amount;
}

void transfer_safe(Account& from, Account& to, int amount)
{
    // scoped_lock verrouille plusieurs mutex SANS deadlock, quel que soit l'ordre
    // des arguments (std::lock : essaie, relâche, réessaie dans un autre ordre).
    std::scoped_lock lock(from.m, to.m);
    from.balance -= amount;
    to.balance += amount;
}

int main(int argc, char** argv)
{
    const bool deadlock = argc > 1 && std::strcmp(argv[1], "deadlock") == 0;
    auto transfer = deadlock ? transfer_deadlock : transfer_safe;

    Account a, b;
    {
        std::jthread t1([&] { for (int i = 0; i < 10000; ++i) transfer(a, b, 1); });
        std::jthread t2([&] { for (int i = 0; i < 10000; ++i) transfer(b, a, 1); });
    }
    std::printf("a=%lld b=%lld total=%lld (doit rester 2000)\n", a.balance, b.balance, a.balance + b.balance);
}
