// Primitives de synchronisation Win32 : CRITICAL_SECTION, SRWLOCK,
// CONDITION_VARIABLE, Event, Interlocked*. Compile uniquement sous Windows.
// Les équivalents STL sont donnés en commentaire.
#include <windows.h>
#include <cstdio>

CRITICAL_SECTION g_cs;          // ~ std::mutex (récursif !, spin puis attente noyau)
SRWLOCK g_srw = SRWLOCK_INIT;   // ~ std::shared_mutex (et std::mutex de MSVC est implémenté avec)
CONDITION_VARIABLE g_cv = CONDITION_VARIABLE_INIT; // ~ std::condition_variable
HANDLE g_event;                 // pas d'équivalent direct : ~ std::binary_semaphore / atomic::wait

long long g_counter = 0;        // protégé par g_cs
int g_shared_value = 0;         // protégé par g_srw
bool g_ready = false;           // protégé par g_srw, attendu via g_cv
volatile LONG g_interlocked = 0; // ~ std::atomic<long>

DWORD WINAPI Worker(LPVOID)
{
    for (int i = 0; i < 100000; ++i)
    {
        EnterCriticalSection(&g_cs);
        ++g_counter;
        LeaveCriticalSection(&g_cs);

        InterlockedIncrement(&g_interlocked); // ~ fetch_add(1) seq_cst
    }

    AcquireSRWLockShared(&g_srw);   // plusieurs lecteurs en même temps
    int v = g_shared_value;
    ReleaseSRWLockShared(&g_srw);
    (void)v;

    // Attente d'une condition : le SRWLOCK est relâché pendant le sommeil
    AcquireSRWLockExclusive(&g_srw);
    while (!g_ready) // boucle : réveils intempestifs possibles
        SleepConditionVariableSRW(&g_cv, &g_srw, INFINITE, 0);
    ReleaseSRWLockExclusive(&g_srw);

    WaitForSingleObject(g_event, INFINITE); // attend que l'event soit "signalé"
    return 0;
}

int main()
{
    InitializeCriticalSectionAndSpinCount(&g_cs, 4000); // spin avant de dormir
    g_event = CreateEventW(nullptr, TRUE /*manual reset*/, FALSE /*non signalé*/, nullptr);

    HANDLE threads[4];
    for (auto& t : threads)
        t = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);

    Sleep(50);
    AcquireSRWLockExclusive(&g_srw);
    g_shared_value = 42;
    g_ready = true;
    ReleaseSRWLockExclusive(&g_srw);
    WakeAllConditionVariable(&g_cv);

    SetEvent(g_event); // manual reset : libère TOUS les threads en attente, reste signalé

    WaitForMultipleObjects(4, threads, TRUE, INFINITE);
    std::printf("critical section : %lld, interlocked : %ld (attendu 400000)\n", g_counter, g_interlocked);

    for (auto t : threads)
        CloseHandle(t);
    CloseHandle(g_event);
    DeleteCriticalSection(&g_cs);
}
