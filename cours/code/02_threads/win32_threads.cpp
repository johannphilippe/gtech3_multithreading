// API Win32 : CreateThread, WaitForSingleObject, GetExitCodeThread,
// SetThreadDescription, SetThreadPriority, SetThreadAffinityMask, TLS.
// Compile uniquement sous Windows.
#include <windows.h>
#include <cstdio>

struct ThreadParams
{
    int id;
    int iterations;
};

DWORD g_tls_index = TLS_OUT_OF_INDEXES;

DWORD WINAPI ThreadRoutine(LPVOID param)
{
    auto* p = static_cast<ThreadParams*>(param);

    // TLS Win32 : chaque thread a sa propre case pour l'index g_tls_index
    TlsSetValue(g_tls_index, reinterpret_cast<LPVOID>(static_cast<INT_PTR>(p->id * 100)));

    long long sum = 0;
    for (int i = 0; i < p->iterations; ++i)
        sum += i;

    auto tls_value = static_cast<int>(reinterpret_cast<INT_PTR>(TlsGetValue(g_tls_index)));
    std::printf("[thread %d] tid=%lu sum=%lld tls=%d\n", p->id, GetCurrentThreadId(), sum, tls_value);
    return static_cast<DWORD>(p->id); // code de sortie récupérable avec GetExitCodeThread
}

int main()
{
    g_tls_index = TlsAlloc();
    if (g_tls_index == TLS_OUT_OF_INDEXES)
        return 1;

    constexpr int count = 4;
    ThreadParams params[count];
    HANDLE threads[count];

    for (int i = 0; i < count; ++i)
    {
        params[i] = {i, 1'000'000 * (i + 1)};
        threads[i] = CreateThread(nullptr, 0, ThreadRoutine, &params[i], CREATE_SUSPENDED, nullptr);
        if (threads[i] == nullptr)
        {
            std::printf("CreateThread a echoue : %lu\n", GetLastError());
            return 2;
        }
        // Nommer le thread : visible dans le debugger VS, PIX, Superluminal... (Windows 10 1607+)
        wchar_t name[32];
        swprintf_s(name, L"Worker %d", i);
        SetThreadDescription(threads[i], name);

        SetThreadPriority(threads[i], THREAD_PRIORITY_NORMAL);
        // SetThreadAffinityMask(threads[i], DWORD_PTR(1) << i); // épingler sur le cœur logique i (rarement utile)
        ResumeThread(threads[i]); // créé suspendu : on le lance maintenant
    }

    // Attendre TOUS les threads en un seul appel (64 handles maximum)
    WaitForMultipleObjects(count, threads, TRUE, INFINITE);

    for (int i = 0; i < count; ++i)
    {
        DWORD exit_code = 0;
        GetExitCodeThread(threads[i], &exit_code);
        std::printf("thread %d -> exit code %lu\n", i, exit_code);
        CloseHandle(threads[i]); // un HANDLE se ferme toujours
    }
    TlsFree(g_tls_index);
}
