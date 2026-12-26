// see Platform.h. this file includes the operating-system headers, so it is compiled on its own (not with JUCE)
#include "Platform.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <mutex>
#include <stdexcept>

#if defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <dbghelp.h>
 #include <dwmapi.h>
 #include <signal.h>
#else
 #include <csignal>
 #include <execinfo.h>
 #include <fcntl.h>
 #include <semaphore.h>
 #include <sys/mman.h>
 #include <sys/stat.h>
 #include <unistd.h>
 #include <cerrno>
 #include <pthread.h>
 #include <dlfcn.h>
#endif

namespace
{
    // a fixed-size text buffer: the crash path must not depend on the heap
    struct Text
    {
        char* p;
        int cap, len = 0;
        Text (char* buffer, int size) : p (buffer), cap (size) { if (cap > 0) p[0] = 0; }

        void add (const char* s)
        {
            if (s == nullptr) return;
            while (*s != 0 && len < cap - 1) p[len++] = *s++;
            p[len] = 0;
        }

        template <typename... Args>
        void fmt (const char* f, Args... args)
        {
            if (len >= cap - 1) return;
            const int n = std::snprintf (p + len, (size_t) (cap - len), f, args...);
            if (n > 0) len = len + n < cap - 1 ? len + n : cap - 1;
        }
    };

    constexpr int numCrumbs = 32, crumbSize = 200;
    char crumbs[numCrumbs][crumbSize];
    std::atomic<unsigned> crumbNext { 0 };

    char logPath[1024] {};
    char pendingPath[1060] {};
    char dumpPath[1100] {};
    char logDir[1024] {};   // folder of crash.log, with the trailing separator
    char debugPath[1060] {}; // debug.log: every traced step, written at once
    std::mutex debugLock;
    char header[256] {};
    char role[160] {};
    thread_local char threadRole[64] {};
    std::atomic<bool> crashing { false };

    char report[96 * 1024]; // the crash report is built here

    void now (char* out, size_t size, bool withDate)
    {
        std::time_t t = std::time (nullptr);
        std::tm tmv {};
       #if defined (_WIN32)
        localtime_s (&tmv, &t);
       #else
        localtime_r (&t, &tmv);
       #endif
        std::strftime (out, size, withDate ? "%Y-%m-%d %H:%M:%S" : "%H:%M:%S", &tmv);
    }

    void addCrumbs (Text& t)
    {
        t.add ("Son işlemler (eskiden yeniye):\r\n");
        const unsigned last = crumbNext.load();
        const unsigned first = last > (unsigned) numCrumbs ? last - (unsigned) numCrumbs : 0u;
        if (first == last) t.add ("  (kayıt yok)\r\n");
        for (unsigned i = first; i < last; ++i)
        {
            t.add ("  ");
            t.add (crumbs[i % numCrumbs]);
            t.add ("\r\n");
        }
    }

    void addHeader (Text& t, const char* what)
    {
        char when[32];
        now (when, sizeof (when), true);
        t.add ("\r\n==================================================================\r\n");
        t.fmt ("%s — %s\r\n", header, when);
        t.fmt ("İşlem: %s\r\n", role);
        t.fmt ("İş parçacığı: %s\r\n", threadRole[0] != 0 ? threadRole : "(adsız)");
        t.fmt ("Olay: %s\r\n", what);
    }

    // keeps crash.log from growing without end: past 512 KB it starts again
    void appendToLog (const char* text, size_t n);

    // one line into debug.log, on disk before this returns (opened, written, flushed, closed: survives any crash)
    void appendDebug (const char* text, size_t n);

   #if defined (_WIN32)
    // crash_20261217-183301_1234.dmp next to crash.log: every crash keeps its own dump
    void makeDumpName()
    {
        std::time_t t = std::time (nullptr);
        std::tm tmv {};
        localtime_s (&tmv, &t);
        const unsigned long pid = (unsigned long) GetCurrentProcessId();
        char stamp[32];
        std::strftime (stamp, sizeof (stamp), "%Y%m%d-%H%M%S", &tmv);
        std::snprintf (dumpPath, sizeof (dumpPath), "%scrash_%s_%lu.dmp", logDir, stamp, pid);
    }
   #endif

    void traceLine (const char* utf8)
    {
        if (debugPath[0] == 0) return;
        char when[32];
        now (when, sizeof (when), true);
        static thread_local char line[1400];
       #if defined (_WIN32)
        const unsigned long pid = (unsigned long) GetCurrentProcessId(), tid = (unsigned long) GetCurrentThreadId();
       #else
        const unsigned long pid = (unsigned long) getpid(), tid = (unsigned long) (uintptr_t) pthread_self() & 0xffffu;
       #endif
        const int n = std::snprintf (line, sizeof (line), "%s  [%lu/%lu %s]  %s\r\n", when, pid, tid,
                                     threadRole[0] != 0 ? threadRole : "-", utf8 != nullptr ? utf8 : "");
        if (n <= 0) return;
        const std::lock_guard<std::mutex> lock (debugLock);
        appendDebug (line, (size_t) (n < (int) sizeof (line) ? n : (int) sizeof (line) - 1));
    }

   #if defined (_WIN32)
    wchar_t* wide (const char* utf8, wchar_t* out, int size)
    {
        out[0] = 0;
        MultiByteToWideChar (CP_UTF8, 0, utf8, -1, out, size);
        return out;
    }

    void narrow (const wchar_t* w, char* out, int size)
    {
        out[0] = 0;
        WideCharToMultiByte (CP_UTF8, 0, w, -1, out, size, nullptr, nullptr);
    }

    void appendToLog (const char* text, size_t n)
    {
        wchar_t path[1024];
        wide (logPath, path, 1024);
        WIN32_FILE_ATTRIBUTE_DATA info {};
        const bool big = GetFileAttributesExW (path, GetFileExInfoStandard, &info) && (info.nFileSizeHigh > 0 || info.nFileSizeLow > 512 * 1024);
        HANDLE f = CreateFileW (path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, big ? CREATE_ALWAYS : OPEN_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return;
        if (big) // CREATE_ALWAYS with FILE_APPEND_DATA truncates; start with the UTF-8 mark so Notepad shows Turkish letters
        {
            DWORD w = 0;
            WriteFile (f, "\xEF\xBB\xBF", 3, &w, nullptr);
        }
        else if (info.nFileSizeLow == 0 && info.nFileSizeHigh == 0)
        {
            DWORD w = 0;
            WriteFile (f, "\xEF\xBB\xBF", 3, &w, nullptr);
        }
        DWORD written = 0;
        WriteFile (f, text, (DWORD) n, &written, nullptr);
        FlushFileBuffers (f);
        CloseHandle (f);
    }

    HANDLE debugHandle = INVALID_HANDLE_VALUE; // kept open: one line still goes to disk at once, without open/close each time

    void appendDebug (const char* text, size_t n)
    {
        if (debugHandle == INVALID_HANDLE_VALUE)
        {
            wchar_t path[1100];
            wide (debugPath, path, 1100);
            debugHandle = CreateFileW (path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                                       FILE_ATTRIBUTE_NORMAL, nullptr);
            if (debugHandle == INVALID_HANDLE_VALUE) return;
            LARGE_INTEGER size {};
            if (GetFileSizeEx (debugHandle, &size) && size.QuadPart == 0)
            {
                DWORD w = 0;
                WriteFile (debugHandle, "\xEF\xBB\xBF", 3, &w, nullptr); // UTF-8 mark: Notepad shows the Turkish letters
            }
        }
        DWORD written = 0;
        WriteFile (debugHandle, text, (DWORD) n, &written, nullptr);
        FlushFileBuffers (debugHandle);
    }

    // past 4 MB debug.log becomes debug.old.log and a new one starts
    void rotateDebug()
    {
        if (debugHandle != INVALID_HANDLE_VALUE) { CloseHandle (debugHandle); debugHandle = INVALID_HANDLE_VALUE; }
        wchar_t path[1100], old[1100];
        wide (debugPath, path, 1100);
        WIN32_FILE_ATTRIBUTE_DATA info {};
        if (! GetFileAttributesExW (path, GetFileExInfoStandard, &info)) return;
        if (info.nFileSizeHigh == 0 && info.nFileSizeLow < 4u * 1024u * 1024u) return;
        char o[1100];
        std::snprintf (o, sizeof (o), "%sdebug.old.log", logDir);
        wide (o, old, 1100);
        MoveFileExW (path, old, MOVEFILE_REPLACE_EXISTING);
    }

    void touchPending()
    {
        wchar_t path[1100];
        wide (pendingPath, path, 1100);
        HANDLE f = CreateFileW (path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) CloseHandle (f);
    }

    const char* codeName (DWORD code)
    {
        switch (code)
        {
            case EXCEPTION_ACCESS_VIOLATION:         return "EXCEPTION_ACCESS_VIOLATION (geçersiz bellek erişimi)";
            case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
            case EXCEPTION_BREAKPOINT:               return "EXCEPTION_BREAKPOINT (assert / breakpoint)";
            case EXCEPTION_DATATYPE_MISALIGNMENT:    return "EXCEPTION_DATATYPE_MISALIGNMENT";
            case EXCEPTION_FLT_DIVIDE_BY_ZERO:       return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
            case EXCEPTION_FLT_INVALID_OPERATION:    return "EXCEPTION_FLT_INVALID_OPERATION";
            case EXCEPTION_ILLEGAL_INSTRUCTION:      return "EXCEPTION_ILLEGAL_INSTRUCTION (desteklenmeyen işlemci komutu)";
            case EXCEPTION_IN_PAGE_ERROR:            return "EXCEPTION_IN_PAGE_ERROR";
            case EXCEPTION_INT_DIVIDE_BY_ZERO:       return "EXCEPTION_INT_DIVIDE_BY_ZERO (sıfıra bölme)";
            case EXCEPTION_PRIV_INSTRUCTION:         return "EXCEPTION_PRIV_INSTRUCTION";
            case EXCEPTION_STACK_OVERFLOW:           return "EXCEPTION_STACK_OVERFLOW (yığın taştı)";
            case 0xE06D7363:                         return "C++ istisnası (yakalanmadı)";
            case 0xC0000409:                         return "STATUS_STACK_BUFFER_OVERRUN / fail-fast";
            case 0xC0000374:                         return "STATUS_HEAP_CORRUPTION (bellek bozulması)";
            default:                                 return "yapılandırılmış istisna";
        }
    }

    // "C:\...\Serum_x64.dll+0x1a2b3" for an address
    void moduleOf (DWORD64 address, Text& t)
    {
        HMODULE m = nullptr;
        if (GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                (LPCWSTR) (uintptr_t) address, &m) && m != nullptr)
        {
            wchar_t w[MAX_PATH];
            char u[MAX_PATH * 3];
            GetModuleFileNameW (m, w, MAX_PATH);
            narrow (w, u, (int) sizeof (u));
            const char* base = std::strrchr (u, '\\');
            t.fmt ("%s+0x%llx", base != nullptr ? base + 1 : u, (unsigned long long) (address - (DWORD64) (uintptr_t) m));
        }
        else
            t.fmt ("0x%llx", (unsigned long long) address);
    }

    std::atomic<bool> symbolsReady { false };

    void initSymbols()
    {
        if (symbolsReady.exchange (true)) return;
        SymSetOptions (SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS);
        SymInitializeW (GetCurrentProcess(), nullptr, TRUE);
    }

    void stackTrace (const CONTEXT* source, Text& t)
    {
        initSymbols();
        HANDLE process = GetCurrentProcess(), thread = GetCurrentThread();
        SymRefreshModuleList (process); // plug-ins loaded after start-up
        CONTEXT ctx = *source;
        STACKFRAME64 frame {};
        frame.AddrPC.Offset = ctx.Rip;     frame.AddrPC.Mode = AddrModeFlat;
        frame.AddrFrame.Offset = ctx.Rbp;  frame.AddrFrame.Mode = AddrModeFlat;
        frame.AddrStack.Offset = ctx.Rsp;  frame.AddrStack.Mode = AddrModeFlat;

        alignas (SYMBOL_INFO) char symbolSpace[sizeof (SYMBOL_INFO) + 512];
        t.add ("Yığın izi:\r\n");
        for (int i = 0; i < 48; ++i)
        {
            if (! StackWalk64 (IMAGE_FILE_MACHINE_AMD64, process, thread, &frame, &ctx, nullptr,
                               SymFunctionTableAccess64, SymGetModuleBase64, nullptr))
                break;
            const DWORD64 pc = frame.AddrPC.Offset;
            if (pc == 0) break;
            t.fmt ("  #%02d  ", i);
            moduleOf (pc, t);

            auto* sym = reinterpret_cast<SYMBOL_INFO*> (symbolSpace);
            std::memset (symbolSpace, 0, sizeof (symbolSpace));
            sym->SizeOfStruct = sizeof (SYMBOL_INFO);
            sym->MaxNameLen = 500;
            DWORD64 displacement = 0;
            if (SymFromAddr (process, pc, &displacement, sym))
                t.fmt ("  %s", sym->Name);

            IMAGEHLP_LINE64 line {};
            line.SizeOfStruct = sizeof (line);
            DWORD lineDisp = 0;
            if (SymGetLineFromAddr64 (process, pc, &lineDisp, &line) && line.FileName != nullptr)
            {
                const char* f = std::strrchr (line.FileName, '\\');
                t.fmt ("  (%s:%lu)", f != nullptr ? f + 1 : line.FileName, (unsigned long) line.LineNumber);
            }
            t.add ("\r\n");
        }
    }

    void describe (EXCEPTION_POINTERS* ep, Text& t)
    {
        const auto* rec = ep->ExceptionRecord;
        t.fmt ("Hata kodu: 0x%08lX — %s\r\n", (unsigned long) rec->ExceptionCode, codeName (rec->ExceptionCode));
        t.add ("Adres: ");
        moduleOf ((DWORD64) (uintptr_t) rec->ExceptionAddress, t);
        t.add ("\r\n");
        if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2)
            t.fmt ("Erişim: %s 0x%llx\r\n", rec->ExceptionInformation[0] == 0 ? "okuma" : rec->ExceptionInformation[0] == 1 ? "yazma" : "çalıştırma",
                   (unsigned long long) rec->ExceptionInformation[1]);
        stackTrace (ep->ContextRecord, t);
    }

    void writeDump (EXCEPTION_POINTERS* ep)
    {
        wchar_t path[1100];
        wide (dumpPath, path, 1100);
        if (path[0] == 0) return;
        HANDLE f = CreateFileW (path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return;
        MINIDUMP_EXCEPTION_INFORMATION info {};
        info.ThreadId = GetCurrentThreadId();
        info.ExceptionPointers = ep;
        info.ClientPointers = FALSE;
        MiniDumpWriteDump (GetCurrentProcess(), GetCurrentProcessId(), f,
                           (MINIDUMP_TYPE) (MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithDataSegs
                                            | MiniDumpWithUnloadedModules | MiniDumpWithHandleData),
                           ep != nullptr ? &info : nullptr, nullptr, nullptr);
        CloseHandle (f);
    }

    void finish (const char* event, EXCEPTION_POINTERS* ep, const CONTEXT* ctx)
    {
        if (crashing.exchange (true)) TerminateProcess (GetCurrentProcess(), 3); // a crash inside the crash handler
        makeDumpName();
        {
            // first the one line that matters into debug.log: if anything below fails, this is still there
            char line[400];
            std::snprintf (line, sizeof (line), "ÇÖKME: %s (kod 0x%08lX) — ayrıntı: crash.log, döküm: %s", event,
                           ep != nullptr ? (unsigned long) ep->ExceptionRecord->ExceptionCode : 0ul, dumpPath);
            traceLine (line);
        }
        Text t (report, (int) sizeof (report));
        addHeader (t, event);
        if (ep != nullptr) describe (ep, t);
        else if (ctx != nullptr) stackTrace (ctx, t);
        addCrumbs (t);
        t.fmt ("Döküm dosyası: %s\r\n", dumpPath);
        appendToLog (t.p, (size_t) t.len);
        writeDump (ep);
        touchPending();
    }

    LONG WINAPI unhandled (EXCEPTION_POINTERS* ep)
    {
        finish ("Yakalanmamış istisna — program kapandı", ep, nullptr);
        TerminateProcess (GetCurrentProcess(), 3);
        return EXCEPTION_EXECUTE_HANDLER;
    }

    void fromHere (const char* event)
    {
        CONTEXT ctx {};
        RtlCaptureContext (&ctx);
        finish (event, nullptr, &ctx);
        TerminateProcess (GetCurrentProcess(), 3);
    }

    void onTerminate()
    {
        const char* what = "std::terminate (yakalanmamış C++ istisnası)";
        static char text[512];
        if (auto e = std::current_exception())
        {
            try { std::rethrow_exception (e); }
            catch (const std::exception& x) { std::snprintf (text, sizeof (text), "Yakalanmamış C++ istisnası: %s", x.what()); what = text; }
            catch (...) {}
        }
        fromHere (what);
    }

    void onPurecall()                                                                    { fromHere ("Saf sanal fonksiyon çağrısı (purecall)"); }
    void onInvalidParameter (const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) { fromHere ("CRT geçersiz parametre"); }
    void onAbort (int)                                                                   { fromHere ("abort() çağrıldı"); }

    // filter for sehRun: describes the exception into the caller's buffer and handles it; lets C++ exceptions go
    struct Caught { char* info; int size; };
    thread_local Caught caught { nullptr, 0 };

    int sehFilter (EXCEPTION_POINTERS* ep)
    {
        if (ep->ExceptionRecord->ExceptionCode == 0xE06D7363) return EXCEPTION_CONTINUE_SEARCH; // C++: the caller catches it
        if (caught.info != nullptr && caught.size > 0)
        {
            Text t (caught.info, caught.size);
            describe (ep, t);
        }
        return EXCEPTION_EXECUTE_HANDLER;
    }

    bool runGuarded (crash::Fn fn, void* ctx)
    {
       #if defined (_MSC_VER) || defined (__clang__)
        __try { fn (ctx); return true; }
        __except (sehFilter (GetExceptionInformation())) { return false; }
       #else
        fn (ctx);
        return true;
       #endif
    }

   #else // POSIX: signals, for development builds

    void appendDebug (const char* text, size_t n)
    {
        const int fd = ::open (debugPath, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd < 0) return;
        const ssize_t w = ::write (fd, text, n);
        (void) w;
        ::fsync (fd);
        ::close (fd);
    }

    void rotateDebug()
    {
        struct stat st {};
        if (::stat (debugPath, &st) != 0 || st.st_size < 4 * 1024 * 1024) return;
        char o[1100];
        std::snprintf (o, sizeof (o), "%sdebug.old.log", logDir);
        ::rename (debugPath, o);
    }

    void appendToLog (const char* text, size_t n)
    {
        struct stat st {};
        const bool big = ::stat (logPath, &st) == 0 && st.st_size > 512 * 1024;
        const int fd = ::open (logPath, O_WRONLY | O_CREAT | O_APPEND | (big ? O_TRUNC : 0), 0644);
        if (fd < 0) return;
        const ssize_t w = ::write (fd, text, n);
        (void) w;
        ::close (fd);
    }

    void touchPending()
    {
        const int fd = ::open (pendingPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) ::close (fd);
    }

    void onSignal (int sig)
    {
        if (crashing.exchange (true)) _exit (3);
        {
            char line[160];
            std::snprintf (line, sizeof (line), "ÇÖKME: sinyal %d — ayrıntı: crash.log", sig);
            traceLine (line);
        }
        Text t (report, (int) sizeof (report));
        addHeader (t, "Sinyal — program kapandı");
        t.fmt ("Sinyal: %d (%s)\r\n", sig, sig == SIGSEGV ? "SIGSEGV" : sig == SIGABRT ? "SIGABRT" : sig == SIGFPE ? "SIGFPE"
                                         : sig == SIGILL ? "SIGILL" : sig == SIGBUS ? "SIGBUS" : "?");
        void* frames[64];
        const int n = backtrace (frames, 64);
        t.add ("Yığın izi:\r\n");
        char** names = backtrace_symbols (frames, n);
        for (int i = 0; i < n; ++i)
            t.fmt ("  #%02d  %s\r\n", i, names != nullptr ? names[i] : "?");
        addCrumbs (t);
        appendToLog (t.p, (size_t) t.len);
        touchPending();
        _exit (3);
    }

    void onTerminate()
    {
        static char text[512];
        const char* what = "std::terminate (yakalanmamış C++ istisnası)";
        if (auto e = std::current_exception())
        {
            try { std::rethrow_exception (e); }
            catch (const std::exception& x) { std::snprintf (text, sizeof (text), "Yakalanmamış C++ istisnası: %s", x.what()); what = text; }
            catch (...) {}
        }
        crash::note (what);
        onSignal (SIGABRT);
    }
   #endif
}

namespace crash
{
    void install (const char* path, const char* head, const char* r)
    {
        std::snprintf (logPath, sizeof (logPath), "%s", path);
        std::snprintf (pendingPath, sizeof (pendingPath), "%s.pending", path);
        std::snprintf (logDir, sizeof (logDir), "%s", path);
        {
            char* cut = std::strrchr (logDir, '\\');
            if (char* slash = std::strrchr (logDir, '/'); slash != nullptr && (cut == nullptr || slash > cut)) cut = slash;
            if (cut != nullptr) cut[1] = 0; else logDir[0] = 0;
        }
        std::snprintf (debugPath, sizeof (debugPath), "%sdebug.log", logDir);
        dumpPath[0] = 0; // named when a crash happens
        std::snprintf (header, sizeof (header), "%s", head);
        std::snprintf (role, sizeof (role), "%s", r);
        {
            const std::lock_guard<std::mutex> lock (debugLock);
            rotateDebug();
        }
        reinstall();
        char line[600];
        std::snprintf (line, sizeof (line), "==== %s — %s ====", head, r);
        traceLine (line);
    }

    void trace (const char* utf8)
    {
        note (utf8);
        traceLine (utf8);
    }

    const char* debugLogPath() { return debugPath; }

    void reinstall()
    {
        std::set_terminate (onTerminate);
       #if defined (_WIN32)
        SetUnhandledExceptionFilter (unhandled);
        _set_purecall_handler (onPurecall);
        _set_invalid_parameter_handler (onInvalidParameter);
        _set_abort_behavior (0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
        signal (SIGABRT, onAbort);
        SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
        ULONG guarantee = 64 * 1024; // a stack overflow still leaves room for the handler to write crash.log and the dump
        SetThreadStackGuarantee (&guarantee);
       #else
        for (int s : { SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGBUS })
            std::signal (s, onSignal);
       #endif
    }

    void note (const char* utf8)
    {
        const unsigned i = crumbNext.fetch_add (1) % (unsigned) numCrumbs;
        char when[16];
        now (when, sizeof (when), false);
        std::snprintf (crumbs[i], crumbSize, "%s  %s", when, utf8 != nullptr ? utf8 : "");
    }

    void setThreadRole (const char* utf8)
    {
        std::snprintf (threadRole, sizeof (threadRole), "%s", utf8 != nullptr ? utf8 : "");
       #if defined (_WIN32)
        ULONG guarantee = 64 * 1024;
        SetThreadStackGuarantee (&guarantee);
       #endif
    }

    bool sehRun (Fn fn, void* ctx, char* info, int infoSize)
    {
       #if defined (_WIN32)
        const Caught before = caught;
        caught = { info, infoSize };
        const bool ok = runGuarded (fn, ctx);
        caught = before;
        return ok;
       #else
        (void) info; (void) infoSize;
        fn (ctx);
        return true;
       #endif
    }

    void writeHandled (const char* what, const char* info)
    {
        static char text[48 * 1024];
        Text t (text, (int) sizeof (text));
        addHeader (t, "Yakalanan hata — program açık kaldı");
        t.fmt ("İşlem adımı: %s\r\n", what);
        t.add (info);
        if (t.len > 0 && t.p[t.len - 1] != '\n') t.add ("\r\n");
        addCrumbs (t);
        appendToLog (t.p, (size_t) t.len);
        char line[400];
        std::snprintf (line, sizeof (line), "Yakalanan hata (program açık kaldı): %s", what != nullptr ? what : "");
        traceLine (line);
    }

    bool takePending()
    {
       #if defined (_WIN32)
        wchar_t path[1100];
        wide (pendingPath, path, 1100);
        return DeleteFileW (path) != 0;
       #else
        return ::unlink (pendingPath) == 0;
       #endif
    }

    void crashNow()
    {
        volatile int* nowhere = nullptr;
        *nowhere = 1;
    }
}

namespace ipc
{
   #if defined (_WIN32)
    static void localName (const char* name, wchar_t* out, int size)
    {
        char full[160];
        std::snprintf (full, sizeof (full), "Local\\%s", name);
        wide (full, out, size);
    }

    SharedMemory::~SharedMemory()
    {
        if (mem != nullptr) UnmapViewOfFile (mem);
        if (handle != nullptr) CloseHandle ((HANDLE) handle);
    }

    bool SharedMemory::create (const char* name, size_t size)
    {
        wchar_t w[200];
        localName (name, w, 200);
        handle = CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, (DWORD) ((unsigned long long) size >> 32),
                                     (DWORD) (size & 0xffffffffu), w);
        if (handle == nullptr) return false;
        mem = MapViewOfFile ((HANDLE) handle, FILE_MAP_ALL_ACCESS, 0, 0, size);
        bytes = size;
        owner = true;
        return mem != nullptr; // pagefile-backed mappings start zeroed
    }

    bool SharedMemory::open (const char* name, size_t size)
    {
        wchar_t w[200];
        localName (name, w, 200);
        handle = OpenFileMappingW (FILE_MAP_ALL_ACCESS, FALSE, w);
        if (handle == nullptr) return false;
        mem = MapViewOfFile ((HANDLE) handle, FILE_MAP_ALL_ACCESS, 0, 0, size);
        bytes = size;
        return mem != nullptr;
    }

    Event::~Event() { if (handle != nullptr) CloseHandle ((HANDLE) handle); }

    bool Event::create (const char* name)
    {
        wchar_t w[200];
        localName (name, w, 200);
        handle = CreateEventW (nullptr, FALSE, FALSE, w);
        owner = true;
        return handle != nullptr;
    }

    bool Event::open (const char* name)
    {
        wchar_t w[200];
        localName (name, w, 200);
        handle = OpenEventW (EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, w);
        return handle != nullptr;
    }

    void Event::signal()            { if (handle != nullptr) SetEvent ((HANDLE) handle); }
    bool Event::wait (int ms)       { return handle != nullptr && WaitForSingleObject ((HANDLE) handle, (DWORD) (ms < 0 ? 0 : ms)) == WAIT_OBJECT_0; }

    void boostAudioThread()
    {
        // avrt.dll is loaded on demand, so the program starts even where MMCSS is missing
        using Set = HANDLE (WINAPI*) (LPCWSTR, LPDWORD);
        if (HMODULE avrt = LoadLibraryW (L"avrt.dll"))
            if (auto set = (Set) (void*) GetProcAddress (avrt, "AvSetMmThreadCharacteristicsW"))
            {
                DWORD index = 0;
                set (L"Pro Audio", &index);
            }
        SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    }

    int currentProcessId() { return (int) GetCurrentProcessId(); }

    bool processAlive (int pid)
    {
        HANDLE h = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, (DWORD) pid);
        if (h == nullptr) return false;
        const bool running = WaitForSingleObject (h, 0) == WAIT_TIMEOUT;
        CloseHandle (h);
        return running;
    }

    bool windowExists (void* hwnd) { return hwnd != nullptr && IsWindow ((HWND) hwnd) != FALSE; }
   #else
    SharedMemory::~SharedMemory()
    {
        if (mem != nullptr) munmap (mem, bytes);
        if (owner && path[0] != 0) shm_unlink (path);
    }

    bool SharedMemory::create (const char* name, size_t size)
    {
        std::snprintf (path, sizeof (path), "/%s", name);
        const int fd = shm_open (path, O_CREAT | O_RDWR, 0600);
        if (fd < 0) return false;
        if (ftruncate (fd, (off_t) size) != 0) { ::close (fd); return false; }
        mem = mmap (nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        ::close (fd);
        if (mem == MAP_FAILED) { mem = nullptr; return false; }
        bytes = size;
        owner = true;
        return true;
    }

    bool SharedMemory::open (const char* name, size_t size)
    {
        std::snprintf (path, sizeof (path), "/%s", name);
        const int fd = shm_open (path, O_RDWR, 0600);
        if (fd < 0) return false;
        mem = mmap (nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        ::close (fd);
        if (mem == MAP_FAILED) { mem = nullptr; return false; }
        bytes = size;
        return true;
    }

    Event::~Event()
    {
        if (handle != nullptr) sem_close ((sem_t*) handle);
        if (owner && path[0] != 0) sem_unlink (path);
    }

    bool Event::create (const char* name)
    {
        std::snprintf (path, sizeof (path), "/%s", name);
        sem_unlink (path);
        auto* s = sem_open (path, O_CREAT | O_EXCL, 0600, 0);
        if (s == SEM_FAILED) return false;
        handle = s;
        owner = true;
        return true;
    }

    bool Event::open (const char* name)
    {
        std::snprintf (path, sizeof (path), "/%s", name);
        auto* s = sem_open (path, 0);
        if (s == SEM_FAILED) return false;
        handle = s;
        return true;
    }

    void Event::signal()
    {
        if (handle == nullptr) return;
        int v = 0;
        if (sem_getvalue ((sem_t*) handle, &v) == 0 && v > 0) return; // auto-reset: one pending wake is enough
        sem_post ((sem_t*) handle);
    }

    bool Event::wait (int ms)
    {
        if (handle == nullptr) return false;
        timespec ts {};
        clock_gettime (CLOCK_REALTIME, &ts);
        ts.tv_sec += ms / 1000;
        ts.tv_nsec += (long) (ms % 1000) * 1000000L;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_sec += 1; ts.tv_nsec -= 1000000000L; }
        while (sem_timedwait ((sem_t*) handle, &ts) != 0)
            if (errno != EINTR) return false;
        return true;
    }

    void boostAudioThread() {}

    int currentProcessId() { return (int) getpid(); }

    bool processAlive (int pid)
    {
        if (pid <= 0 || ::kill (pid, 0) != 0) return false;
        char path[64]; // a crashed child stays a zombie until reaped: look at its state
        std::snprintf (path, sizeof (path), "/proc/%d/stat", pid);
        if (FILE* f = std::fopen (path, "r"))
        {
            char line[512] {};
            const size_t got = std::fread (line, 1, sizeof (line) - 1, f);
            std::fclose (f);
            line[got] = 0;
            const char* close = std::strrchr (line, ')'); // the name may hold spaces: the state follows the last ')'
            if (close != nullptr && close[1] == ' ' && (close[2] == 'Z' || close[2] == 'X')) return false;
        }
        return true;
    }

    bool windowExists (void* hwnd) { return hwnd != nullptr; }
   #endif
}

namespace backdrop
{
    void roundCorners (void* hwnd)
    {
       #if defined (_WIN32)
        if (hwnd == nullptr) return;
        const DWORD corner = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute ((HWND) hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof (corner));
        const DWORD dark = 1;
        DwmSetWindowAttribute ((HWND) hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof (dark));
        const COLORREF border = RGB (12, 14, 17);
        DwmSetWindowAttribute ((HWND) hwnd, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof (border));
       #else
        (void) hwnd;
       #endif
    }

    bool enableAcrylic (void* hwnd, uint32_t tint)
    {
       #if defined (_WIN32)
        if (hwnd == nullptr) return false;
        HWND w = (HWND) hwnd;

        // Windows 11 22H2+: the system draws acrylic behind the window (DWMWA_SYSTEMBACKDROP_TYPE = 38, 3 = transient/acrylic)
        const DWORD dark = 1;
        DwmSetWindowAttribute (w, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof (dark));
        const DWORD corner = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute (w, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof (corner));
        const int type = 3;
        if (SUCCEEDED (DwmSetWindowAttribute (w, 38, &type, sizeof (type))))
        {
            MARGINS m { -1, -1, -1, -1 };
            DwmExtendFrameIntoClientArea (w, &m);
            return true;
        }

        // Windows 10: the undocumented composition attribute (accent policy 4 = acrylic blur behind)
        struct Accent { int state; int flags; uint32_t gradient; int animation; };
        struct Data { int attribute; void* data; SIZE_T size; };
        using Set = BOOL (WINAPI*) (HWND, Data*);
        static const auto set = [] { HMODULE u = GetModuleHandleW (L"user32.dll");
                                     return u != nullptr ? (Set) (void*) GetProcAddress (u, "SetWindowCompositionAttribute") : nullptr; }();
        if (set == nullptr) return false;
        // gradient colour is ABGR
        const uint32_t abgr = (tint & 0xff000000u) | ((tint & 0xffu) << 16) | (tint & 0xff00u) | ((tint >> 16) & 0xffu);
        Accent accent { 4, 2, abgr, 0 };
        Data data { 19 /* WCA_ACCENT_POLICY */, &accent, sizeof (accent) };
        return set (w, &data) != FALSE;
       #else
        (void) hwnd; (void) tint;
        return false;
       #endif
    }
}

namespace dll
{
    void* load (const char* utf8Path)
    {
       #if defined (_WIN32)
        wchar_t wide[1024] {};
        if (MultiByteToWideChar (CP_UTF8, 0, utf8Path, -1, wide, 1023) <= 0) return nullptr;
        return (void*) LoadLibraryExW (wide, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
       #else
        return dlopen (utf8Path, RTLD_NOW | RTLD_LOCAL);
       #endif
    }

    void* symbol (void* library, const char* name)
    {
        if (library == nullptr) return nullptr;
       #if defined (_WIN32)
        return (void*) GetProcAddress ((HMODULE) library, name);
       #else
        return dlsym (library, name);
       #endif
    }
}
