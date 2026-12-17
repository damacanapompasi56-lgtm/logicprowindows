#pragma once
// operating-system pieces kept out of the JUCE headers (Platform.cpp includes <windows.h> on its own):
// the crash handler with stack traces, guarded calls into plug-in code, shared memory and named events for the
// sandboxed plug-in processes, and the window backdrop (acrylic) for menus. plain C++ only: no JUCE types here.
#include <cstddef>
#include <cstdint>

namespace crash
{
    // call first in main and in every child process. logPath: UTF-8 path of crash.log; header: "Name version";
    // role: "ana" or "korumalı plug-in: <name>". the flag file (crash.pending) tells the next run there was a crash
    void install (const char* logPath, const char* header, const char* role);

    // installs the handlers again: some plug-ins put their own crash handler in place when they load
    void reinstall();

    // a step the program is taking ("plug-in yükleniyor: Serum → Instrument 1"); the last 32 go into crash.log
    void note (const char* utf8);

    // like note(), and the line is also written at once to debug.log next to crash.log (time, process, thread), so the
    // last step survives even a crash that no handler sees (fail-fast, heap corruption, a killed process).
    // not for the audio thread: it opens and writes a file
    void trace (const char* utf8);

    // full path of debug.log (UTF-8); empty before install()
    const char* debugLogPath();

    // names the calling thread in crash.log ("ses", "arayüz", "plug-in yükleme")
    void setThreadRole (const char* utf8);

    // runs fn (ctx). if it raises a structured exception (access violation, illegal instruction, ...), the
    // description and the stack trace go into info and false comes back; the program goes on. C++ exceptions
    // pass through to the caller (who catches them). elsewhere than Windows it only calls fn
    using Fn = void (*) (void*);
    bool sehRun (Fn fn, void* ctx, char* info, int infoSize);

    // adds an entry for a caught failure to crash.log (the program stayed up)
    void writeHandled (const char* what, const char* info);

    // true once if the last session ended in a crash (and forgets it)
    bool takePending();

    // test hook: --crashtest makes a real access violation, to check that crash.log is written
    void crashNow();
}

namespace ipc
{
    // named shared memory, created by the main program and opened by a sandbox process
    class SharedMemory
    {
    public:
        SharedMemory() = default;
        ~SharedMemory();
        bool create (const char* name, size_t size); // zero-filled
        bool open (const char* name, size_t size);
        void* data() const { return mem; }
        SharedMemory (const SharedMemory&) = delete;
        SharedMemory& operator= (const SharedMemory&) = delete;
    private:
        void* mem = nullptr;
        void* handle = nullptr;
        size_t bytes = 0;
        bool owner = false;
        char path[128] {};
    };

    // a named auto-reset event (Windows event / POSIX semaphore) for waking the other process
    class Event
    {
    public:
        Event() = default;
        ~Event();
        bool create (const char* name);
        bool open (const char* name);
        void signal();
        bool wait (int milliseconds); // false on timeout
        Event (const Event&) = delete;
        Event& operator= (const Event&) = delete;
    private:
        void* handle = nullptr;
        bool owner = false;
        char path[128] {};
    };

    // the calling thread gets the "Pro Audio" scheduling class (Windows MMCSS)
    void boostAudioThread();

    int currentProcessId();
    bool processAlive (int pid); // false once the process has ended (crashed or quit)
    bool windowExists (void* nativeWindowHandle); // a window handle from another process is still valid
}

namespace backdrop
{
    // asks Windows 11 (or 10) to blur what is behind the window (acrylic). false: not available, draw it yourself
    bool enableAcrylic (void* nativeWindowHandle, uint32_t tintArgb);

    // Windows 11: round corners and a dark frame for a borderless window (plug-in windows); elsewhere nothing
    void roundCorners (void* nativeWindowHandle);
}

namespace dll
{
    // loads a shared library by its full UTF-8 path; on Windows the DLLs it needs are looked for next to it
    // (LOAD_WITH_ALTERED_SEARCH_PATH), so a library and its runtime can live in their own folder (voice/)
    void* load (const char* utf8Path);
    void* symbol (void* library, const char* name);
}
