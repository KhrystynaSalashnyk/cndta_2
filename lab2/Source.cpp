#include <windows.h>
#include <iostream>
#include <cstdio>
#include <vector>

using namespace std;

// Структура для передачі параметрів у потік
struct ThreadData {
    int id;                // Номер потоку
    bool positive;         // Додатні чи від'ємні числа
    HANDLE hEvent;         // Подія (для 2-ї пари)
    LPCRITICAL_SECTION lpCS; // Критична секція (для 3-ї пари)
    HANDLE hSemaphore;     // Семафор (загальний контроль)
    HANDLE hHeap;          // Індивідуальна купа потоку
    int* sharedMemory;     // Проекція файлу
    int syncType;          // 1 - без синхр., 2 - Event, 3 - CS
};

// Функція, яку виконують потоки
DWORD WINAPI ThreadFunc(LPVOID lpParam) {
    ThreadData* data = (ThreadData*)lpParam;

    // Головний потік вивільнить семафор, щоб дозволити роботу (макс. 2 одночасно)
    WaitForSingleObject(data->hSemaphore, INFINITE);

    for (int i = 1; i <= 500; ++i) {
        int value = data->positive ? i : -i;

        // синхронізація "всередині" пари
        if (data->syncType == 2) {
            WaitForSingleObject(data->hEvent, INFINITE);
        }
        else if (data->syncType == 3) {
            EnterCriticalSection(data->lpCS);
        }

        // Запис у спільну пам'ять (File Mapping)
        *(data->sharedMemory) = value;

        // Робота з власною купою пам'яті
        char* message = (char*)HeapAlloc(data->hHeap, HEAP_ZERO_MEMORY, 128);
        if (message) {
            // sprintf_s замість sprintf для безпеки
            sprintf_s(message, 128, "Thread %d (Pair %d): Write %d to shared memory\n",
                data->id, data->syncType, value);
            printf("%s", message);
            HeapFree(data->hHeap, 0, message);
        }

        // Звільнення об'єктів
        if (data->syncType == 2) {
            SetEvent(data->hEvent);
        }
        else if (data->syncType == 3) {
            LeaveCriticalSection(data->lpCS);
        }
    }

    // Потік закінчив роботу — звільняє місце в семафорі іншому потоку
    ReleaseSemaphore(data->hSemaphore, 1, NULL);
    return 0;
}

int main() {
    const int numThreads = 6;
    HANDLE hThreads[numThreads];
    ThreadData tData[numThreads];

    // 1. Створення проекції файлу в пам'ять (File Mapping)
    HANDLE hMapFile = CreateFileMapping(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(int), L"Local\\Lab2Mapping");
    if (hMapFile == NULL) {
        cout << "Could not create file mapping: " << GetLastError() << endl;
        return 1;
    }
    int* pSharedMem = (int*)MapViewOfFile(hMapFile, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(int));

    // 2. Ініціалізація об'єктів синхронізації
    HANDLE hEvent = CreateEvent(NULL, FALSE, TRUE, NULL); // Auto-reset event
    CRITICAL_SECTION cs;
    InitializeCriticalSection(&cs);

    // Семафор ініціалізуємо з 2, щоб дозволити 2 потоки одночасно
    HANDLE hSemaphore = CreateSemaphore(NULL, 2, 2, NULL);

    // 3. Створення 3 пар потоків у призупиненому стані (CREATE_SUSPENDED)
    for (int i = 0; i < numThreads; ++i) {
        tData[i].id = i + 1;
        tData[i].positive = (i % 2 == 0);
        tData[i].hEvent = hEvent;
        tData[i].lpCS = &cs;
        tData[i].hSemaphore = hSemaphore;
        tData[i].sharedMemory = pSharedMem;
        tData[i].syncType = (i / 2) + 1; // 1, 1, 2, 2, 3, 3

        // Створення окремої купи для кожного потоку
        tData[i].hHeap = HeapCreate(0, 4096, 0);

        hThreads[i] = CreateThread(
            NULL,               // Атрибути безпеки
            0,                  // Розмір стеку за замовчуванням
            ThreadFunc,         // Функція потоку
            &tData[i],          // Параметри
            CREATE_SUSPENDED,   // Створити призупиненим
            NULL                // ID потоку
        );

        // Встановлення пріоритетів всередині пари
        if (i % 2 == 0)
            SetThreadPriority(hThreads[i], THREAD_PRIORITY_HIGHEST);
        else
            SetThreadPriority(hThreads[i], THREAD_PRIORITY_LOWEST);
    }

    // 4. Запуск усіх потоків
    cout << "--- Main thread resuming all threads ---\n";
    for (int i = 0; i < numThreads; ++i) {
        ResumeThread(hThreads[i]);
    }

    // 5. Очікування завершення всіх потоків (WaitForMultipleObjects)
    WaitForMultipleObjects(numThreads, hThreads, TRUE, INFINITE);

    // 6. Очищення ресурсів та перевірка помилок (GetLastError)
    if (GetLastError() != ERROR_SUCCESS && GetLastError() != 183) { // 183 - ALREADY_EXISTS (нормально для Mapping)
        cout << "Final check GetLastError: " << GetLastError() << endl;
    }

    for (int i = 0; i < numThreads; ++i) {
        CloseHandle(hThreads[i]);
        HeapDestroy(tData[i].hHeap);
    }

    DeleteCriticalSection(&cs);
    CloseHandle(hEvent);
    CloseHandle(hSemaphore);
    UnmapViewOfFile(pSharedMem);
    CloseHandle(hMapFile);

    cout << "--- Done. All threads finished execution ---\n";
    system("pause");
    return 0;
}