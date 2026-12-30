/**
 * @file wolfcrashreport.cpp
 * @brief WolfViewer: crash files at the crash, a staff ticket on the next run. See wolfcrashreport.h.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * WolfViewer — Wolf Territories Grid
 * Copyright (C) 2026 IntelligentWolf Ltd.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "wolfcrashreport.h"
#include "wolfslcompliance.h"
#include "wolfvkbridge.h"   // [VULKAN BACKEND 2026-11-08/]

#include <algorithm>
#include <atomic>        // std::atomic_flag ([W106 MEMLOG 2026-11-13] the terminate hook)
#include <cstring>       // strcmp ([W106 MEMLOG 2026-11-13] read_cpp_throw)
#include <ctime>
#include <exception>     // std::exception, std::set_terminate, std::bad_exception ([W106 MEMLOG 2026-11-13])
#include <memory>        // std::bad_weak_ptr
#include <new>           // std::bad_alloc, std::bad_array_new_length
#include <optional>      // std::bad_optional_access
#include <stdexcept>     // std::length_error, std::out_of_range
#include <chrono>
#include <thread>        // std::this_thread::sleep_for ([W106 MEMLOG 2026-11-13] the terminate hook)
#include <sstream>
#include <typeinfo>      // std::type_info ([W106 MEMLOG 2026-11-13] the terminate hook)

#include <boost/json.hpp>

#include "indra_constants.h"   // APP_NAME
#include "llagent.h"
#include "llappviewer.h"
#include "llcorehttputil.h"
#include "llcoros.h"
#include "lldir.h"
#include "lldiriterator.h"
#include "llfile.h"
#include "llgl.h"
#include "llnotificationsutil.h"
#include "llsdjson.h"
#include "llsdserialize.h"
#include "llsys.h"
#include "llversioninfo.h"
#include "llviewercontrol.h"   // gSavedSettings
#include "wolfupdate.h"         // [BETA CHANNEL 2026-11-12/] WolfUpdate::channelWord
#include "workqueue.h"
#include "wolfgrid.h"
#include "wolflogscrub.h"
#include "wolfmemorylog.h"     // [W106 MEMLOG 2026-11-13/] memory figures at the crash

#if LL_WINDOWS
#include "llwin32headers.h"
#include <dbghelp.h>     // MiniDumpWriteDump (dbghelp is linked for every Windows target: cmake/Linking.cmake)
#include <psapi.h>       // EnumProcessModules ([W106 MEMLOG 2026-11-13] the module table; psapi: cmake/Linking.cmake:60)
#include <intrin.h>      // _ReturnAddress
#include <signal.h>
#else
#include <cxxabi.h>      // abi::__cxa_current_exception_type ([W106 MEMLOG 2026-11-13] the terminate hook)
#include <dlfcn.h>       // dladdr
#include <execinfo.h>    // backtrace
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#if LL_LINUX
#include <ucontext.h>
#endif
#endif

// The files the crash handler writes into the run's dump folder, and the one the sender writes when it is done.
// APP_NAME + ".log" / ".dmp" are the names bugsplatSendLog used (llappviewerwin32.cpp FS::LogfileOut / FS::DumpFile),
// and the name the Flea Report already looks for in a crash folder (wolffloaterbugreport.cpp findLogs).
static const char* const STACK_FILE = "crash_stack.txt";
static const char* const DONE_FILE = "crash_report.txt";

// ===================================================================================================================
// At the crash. Everything below this line up to "Next time" runs in a crashed process: fixed buffers prepared at
// start-up, plain system calls, no allocation, no locks of ours, no logging.
// ===================================================================================================================

namespace
{
    const int MAX_FRAMES = 64;

    // [W106 MEMLOG 2026-11-13] This build's version, for a "viewer:" line in crash_stack.txt: the stack file is written
    // by every crash the handler sees, static_debug_info.log not by one before LLAppViewer::init reaches
    // writeDebugInfo (ticket 832's crash, from 7.2.4.104, had none, so its ticket said "not recorded").
    char sViewerVersion[160] = {};

    // Printable ASCII of src into dst (NUL-terminated, cut at cap - 1): a type name or what() text into the crash file.
    void copy_printable(char* dst, size_t cap, const char* src)
    {
        size_t n = 0;
        if (src)
        {
            for (; *src && n + 1 < cap; ++src)
            {
                const unsigned char c = static_cast<unsigned char>(*src);
                dst[n++] = (c >= 0x20 && c < 0x7f) ? static_cast<char>(c) : '?';
            }
        }
        if (cap > 0) dst[n] = '\0';
    }

    // [W106 MEMLOG 2026-11-13] The standard-library exceptions whose what() goes into the crash file. Theirs is the
    // library's own fixed wording (or numbers: libstdc++'s at() range messages); anything else - a filesystem_error with
    // a folder name, a parse error echoing its input, the viewer's own runtime_errors - is written as "?", as the file
    // goes into a ticket. Every throw of these in the viewer's own code is a fixed literal (grep 2026-11-13: llcommon.cpp,
    // llimagejpeg.cpp bad_alloc; qrcodegen.cpp length_error "Data too long"). The sending side scrubs these lines too.
    bool is_plain_std_exception(const std::type_info& t)
    {
        return t == typeid(std::bad_alloc) || t == typeid(std::bad_array_new_length) || t == typeid(std::bad_cast)
            || t == typeid(std::bad_exception) || t == typeid(std::bad_optional_access) || t == typeid(std::bad_weak_ptr)
            || t == typeid(std::length_error) || t == typeid(std::out_of_range);
    }

    // [W106 MEMLOG 2026-11-13] What an uncaught C++ exception was, when it ends in std::terminate: on Linux and macOS
    // always (then llappviewerlinux.cpp exceptionTerminateHandler's forced SIGSEGV, or the C++ library's own handler
    // and abort's SIGABRT, reach the crash handler); on Windows for a terminate the unhandled-exception filter does not
    // see first (a noexcept violation, say; an exception nobody catches is decoded from its record instead), after
    // which llappviewerwin32.cpp's exceptionTerminateHandler forces the access violation the filter writes up.
    // on_terminate notes the type and what() the way libstdc++'s __verbose_terminate_handler (libsupc++/vterminate.cc)
    // finds them - "__try { __throw_exception_again; } __catch(const exception& exc)" - then calls the handler that was
    // there before (installed after the viewer's own in main / wWinMain, so chained, not replaced). The type name is
    // the compiler's own, not demangled (that allocates, and this may be an out-of-memory crash): Linux/macOS
    // type_info::name() ("St9bad_alloc"), Windows type_info::raw_name() (".?AVbad_alloc@std@@", "the decorated name",
    // learn.microsoft.com type_info class). Windows keeps terminate handlers per thread (learn.microsoft.com
    // set_terminate (CRT): "each new thread needs to install its own"), so there this covers the main thread, as the
    // viewer's own handler does.
    char sTermType[256] = {};
    char sTermWhat[400] = {};
    // A terminate from inside this one (on Windows a rethrow with no exception active ends in terminate again) goes
    // straight on to the previous handler. Of two threads, the first in writes the buffers; the other waits up to a
    // second for it, so the crash it is about to cause does not cut the first one's note short.
    thread_local bool tInTerminate = false;
    std::atomic_flag sTermClaimed;   // C++20: default-constructed clear ([atomics.flag], P0883)
    std::atomic<bool> sTermNoted(false);
    std::terminate_handler sPrevTerminate = nullptr;

    [[noreturn]] void on_terminate()
    {
        if (tInTerminate)
        {
            sTermNoted.store(true);   // a thread waiting for this one's note need not wait out its second
            if (sPrevTerminate) sPrevTerminate();
            abort();
        }
        tInTerminate = true;
        if (sTermClaimed.test_and_set())
        {
            for (int i = 0; i < 1000 && !sTermNoted.load(); ++i)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        else
        {
#if LL_WINDOWS
            const bool active = true;   // MSVC has no __cxa_current_exception_type; see tInTerminate
#else
            const std::type_info* current = abi::__cxa_current_exception_type();
            const bool active = current != nullptr;
#endif
            if (active)
            {
                try
                {
                    throw;
                }
                catch (const std::exception& e)
                {
                    const std::type_info& t = typeid(e);
#if LL_WINDOWS
                    copy_printable(sTermType, sizeof(sTermType), t.raw_name());
#else
                    copy_printable(sTermType, sizeof(sTermType), t.name());
#endif
                    copy_printable(sTermWhat, sizeof(sTermWhat), is_plain_std_exception(t) ? e.what() : "?");
                }
                catch (...)
                {
#if LL_WINDOWS
                    copy_printable(sTermType, sizeof(sTermType), "(not a std::exception)");
#else
                    copy_printable(sTermType, sizeof(sTermType), current->name());
#endif
                }
            }
            sTermNoted.store(true);
        }
        if (sPrevTerminate) sPrevTerminate();
        abort();
    }
}

#if LL_WINDOWS

namespace
{
    const size_t PATH_CHARS = 1024;
    wchar_t sStackPath[PATH_CHARS] = {};
    wchar_t sDumpPath[PATH_CHARS] = {};
    wchar_t sLogIn[PATH_CHARS] = {};
    wchar_t sLogOut[PATH_CHARS] = {};
    bool sCopyLog = false;

    HANDLE sRequest = nullptr;          // auto-reset: a crash wants writing
    HANDLE sDone = nullptr;             // manual-reset: the files are written
    DWORD sWriterThreadId = 0;
    EXCEPTION_POINTERS* sPointers = nullptr;
    DWORD sCrashThreadId = 0;
    volatile LONG sClaimed = 0;
    LPTOP_LEVEL_EXCEPTION_FILTER sPrevFilter = nullptr;

    // Long enough for a minidump of a big process on a slow disk; short enough that a stuck writer (a crash inside
    // the loader, say) cannot keep a dead viewer on screen for ever.
    const DWORD WRITE_WAIT_MS = 60000;
    // Not a Windows code (customer bit 0x20000000 set): "abort() was called", for the SIGABRT path.
    const DWORD WOLF_ABORT_CODE = 0xE0574C46;
    // The MSVC C++ exception code, as llthread.cpp / llcoros.cpp / workqueue.cpp STATUS_MSC_EXCEPTION.
    const DWORD MSC_CPP_EXCEPTION = 0xE06D7363;

    bool copy_path(wchar_t* dst, size_t cap, const std::string& utf8)
    {
        const std::wstring w = ll_convert_string_to_wide(utf8);
        if (w.empty() || w.size() + 1 > cap) return false;
        std::copy(w.begin(), w.end(), dst);
        dst[w.size()] = L'\0';
        return true;
    }

    // Not "TextOut": wingdi.h defines that name as a macro (TextOutW).
    struct CrashText
    {
        HANDLE mFile;
        size_t mUsed;
        char mBuf[4096];
    };

    void out_flush(CrashText& o)
    {
        if (o.mUsed > 0)
        {
            DWORD written = 0;
            WriteFile(o.mFile, o.mBuf, static_cast<DWORD>(o.mUsed), &written, nullptr);
            o.mUsed = 0;
        }
    }

    void out_str(CrashText& o, const char* s)
    {
        for (; *s; ++s)
        {
            if (o.mUsed == sizeof(o.mBuf)) out_flush(o);
            o.mBuf[o.mUsed++] = *s;
        }
    }

    void out_hex(CrashText& o, unsigned long long v)
    {
        char t[20];
        int n = 0;
        do
        {
            const unsigned digit = static_cast<unsigned>(v & 0xF);
            t[n++] = static_cast<char>(digit < 10 ? '0' + digit : 'a' + digit - 10);
            v >>= 4;
        } while (v && n < 16);
        char s[20];
        int k = 0;
        s[k++] = '0';
        s[k++] = 'x';
        while (n > 0) s[k++] = t[--n];
        s[k] = '\0';
        out_str(o, s);
    }

    void out_dec(CrashText& o, unsigned long long v)
    {
        char t[24];
        int n = 0;
        do
        {
            t[n++] = static_cast<char>('0' + static_cast<int>(v % 10));
            v /= 10;
        } while (v && n < 20);
        char s[24];
        int k = 0;
        while (n > 0) s[k++] = t[--n];
        s[k] = '\0';
        out_str(o, s);
    }

    // [W106 MEMLOG 2026-11-13] The module table out_location reads at a crash. GetModuleHandleExW / GetModuleFileNameW
    // take the loader lock, which a thread that died inside LoadLibrary, FreeLibrary or a DllMain still holds: the
    // writer then waited out WRITE_WAIT_MS and the report was lost. So the names are gathered OUTSIDE the crash: once at
    // install (EnumProcessModules), then kept up to date by the loader itself (LdrRegisterDllNotification,
    // learn.microsoft.com devnotes: "Registers for notification when a DLL is first loaded. This notification occurs
    // before dynamic linking takes place."; LdrDllNotification: "The loader calls this function when a DLL is first
    // loaded", Remarks "called before dynamic linking takes place" - the page says nothing more about when, so all this
    // relies on is that a module is in the table from about the time it is mapped; reason 1 LOADED, 2 UNLOADED;
    // LDR_DLL_LOADED_NOTIFICATION_DATA { Flags, FullDllName, BaseDllName, DllBase, SizeOfImage }; no header or import
    // library - GetProcAddress on ntdll.dll; "may be changed or removed", so when it is missing the table is gathered
    // again from WolfMemoryLog's minute line instead, refreshModuleNames). At the crash: VirtualQuery(pc).AllocationBase
    // is the module's base (an image is mapped as one allocation; MEMORY_BASIC_INFORMATION AllocationBase "a pointer to
    // the base address of a range of pages allocated"), looked up here without any lock.
    //
    // 64-bit Windows only (the release workflow builds windows64 and windows64-avx2 only: .github/workflows/
    // wolfviewer.yml:72-73); a 32-bit build names no modules ("?+0x<address>").
    //
    // Each slot is a sequence lock: mSeq is odd while one writer (who took it with a compare-exchange from even to odd)
    // changes mBase / mName, even when they are stable. A reader copies both between two reads of mSeq and keeps the copy
    // only when mSeq was even and unchanged, so a slot reused while the crash writer waits cannot give it a torn name.
    bool sDllNotifications = false;
#if defined(_WIN64)
    struct ModuleName
    {
        volatile LONG mSeq;
        volatile LONG64 mBase;   // 0 = free slot, else the module's base address
        char mName[64];          // the file name only (no folder: it holds the Windows user name), ASCII
    };
    const LONG MAX_MODULES = 1024;
    ModuleName sModules[MAX_MODULES];
    volatile LONG sModuleSlots = 0;    // slots ever handed out (an upper bound for the scan)
    volatile LONG sModuleFull = 0;     // set when a module found no slot (logged once, outside the loader's callback)
    volatile LONG sModuleDropped = 0;  // set when a module lost every claim to other writers (logged the same way)
    bool sModuleFullLogged = false;
    bool sModuleDroppedLogged = false;
    bool sModuleListCutLogged = false;

    // UNICODE_STRING (learn.microsoft.com ntdef.h UNICODE_STRING: Length "in bytes", MaximumLength, Buffer)
    struct WolfUnicodeString
    {
        USHORT Length;
        USHORT MaximumLength;
        PWSTR Buffer;
    };
    struct WolfDllNotificationData   // LDR_DLL_LOADED_NOTIFICATION_DATA = LDR_DLL_UNLOADED_NOTIFICATION_DATA
    {
        ULONG Flags;
        const WolfUnicodeString* FullDllName;
        const WolfUnicodeString* BaseDllName;
        PVOID DllBase;
        ULONG SizeOfImage;
    };
    const ULONG LDR_DLL_NOTIFICATION_REASON_LOADED = 1;
    const ULONG LDR_DLL_NOTIFICATION_REASON_UNLOADED = 2;
    typedef VOID (CALLBACK* WolfDllNotificationFn)(ULONG reason, const WolfDllNotificationData* data, PVOID context);
    typedef LONG (NTAPI* WolfLdrRegisterDllNotificationFn)(ULONG flags, WolfDllNotificationFn fn, PVOID context, PVOID* cookie);

    // The last path component of a wide string, ASCII (anything else as '?') into dst. No calls into other modules:
    // the loader's callback may not make any ("It is unsafe for the notification callback to call functions in ANY
    // other module other than itself", learn.microsoft.com LdrDllNotification).
    void copy_base_name(char* dst, size_t cap, const wchar_t* src, size_t chars)
    {
        size_t from = 0;
        for (size_t i = 0; i < chars; ++i)
        {
            if (src[i] == L'\\' || src[i] == L'/') from = i + 1;
        }
        size_t n = 0;
        for (size_t i = from; i < chars && src[i] && n + 1 < cap; ++i)
        {
            const wchar_t c = src[i];
            dst[n++] = (c > 0x20 && c < 0x7f && c != L'+') ? static_cast<char>(c) : '?';   // no space or '+': crashlib.php's frame pattern
        }
        dst[n] = '\0';
    }

    LONG slots_in_use()
    {
        const LONG used = sModuleSlots;
        return used < MAX_MODULES ? used : MAX_MODULES;
    }

    // Take slot i for writing: its sequence from even to odd. False when another writer has it.
    bool slot_lock(LONG i)
    {
        const LONG seq = sModules[i].mSeq;
        return (seq & 1) == 0 && _InterlockedCompareExchange(&sModules[i].mSeq, seq + 1, seq) == seq;
    }

    void slot_unlock(LONG i)
    {
        _InterlockedIncrement(&sModules[i].mSeq);   // odd -> even, a full barrier: the writes above are visible first
    }

    // A stable copy of slot i (false while it is being written or if it changed under the copy).
    bool slot_read(LONG i, LONG64& base, char* name, size_t cap)
    {
        const LONG seq = sModules[i].mSeq;
        _ReadWriteBarrier();
        if (seq & 1) return false;
        base = sModules[i].mBase;
        size_t n = 0;
        for (; n + 1 < cap && n < sizeof(sModules[i].mName) && sModules[i].mName[n]; ++n) name[n] = sModules[i].mName[n];
        if (cap > 0) name[n] = '\0';
        // x64 does not reorder a load with an earlier load, so a compiler barrier and a plain volatile read are an
        // acquire here (no write to the slot from the reader)
        _ReadWriteBarrier();
        const LONG after = sModules[i].mSeq;
        return after == seq;
    }

    // Lock-free; intrinsics only (the loader's callback calls it). A slot that already has this base is rewritten (a new
    // module mapped where an old one was), else a free slot is taken, else a new one; a claim lost to another writer is
    // tried again on another slot (the ones it failed on are skipped). One slot per base is not strict: two writers
    // adding the same base at once can each take a slot. That is harmless - both hold the same name, and the reader
    // takes the first that matches.
    void module_add(ULONG_PTR base, const wchar_t* name, size_t chars)
    {
        if (base == 0) return;
        const int MAX_TRIES = 16;
        LONG failed[MAX_TRIES];
        int failed_count = 0;
        for (int attempt = 0; attempt < MAX_TRIES; ++attempt)
        {
            LONG target = -1;
            const LONG used = slots_in_use();
            auto skipped = [&](LONG i)
            {
                for (int k = 0; k < failed_count; ++k)
                {
                    if (failed[k] == i) return true;
                }
                return false;
            };
            for (LONG i = 0; i < used && target < 0; ++i)
            {
                if (static_cast<ULONG_PTR>(sModules[i].mBase) == base && !skipped(i)) target = i;
            }
            for (LONG i = 0; i < used && target < 0; ++i)
            {
                if (sModules[i].mBase == 0 && !skipped(i)) target = i;
            }
            if (target < 0)
            {
                if (sModuleSlots >= MAX_MODULES)
                {
                    _InterlockedExchange(&sModuleFull, 1);
                    return;
                }
                _InterlockedIncrement(&sModuleSlots);   // a new free slot; claimed below like any other
                continue;
            }
            if (!slot_lock(target))
            {
                failed[failed_count++] = target;   // another writer has it: try a different slot next
                continue;
            }
            const LONG64 now = sModules[target].mBase;
            if (now != 0 && static_cast<ULONG_PTR>(now) != base)
            {
                slot_unlock(target);   // taken for another module meanwhile: look again elsewhere
                failed[failed_count++] = target;
                continue;
            }
            copy_base_name(sModules[target].mName, sizeof(sModules[target].mName), name, chars);
            sModules[target].mBase = static_cast<LONG64>(base);
            slot_unlock(target);
            return;
        }
        _InterlockedExchange(&sModuleDropped, 1);
    }

    void module_remove(ULONG_PTR base)
    {
        const LONG used = slots_in_use();
        for (LONG i = 0; i < used; ++i)
        {
            if (static_cast<ULONG_PTR>(sModules[i].mBase) != base) continue;
            for (int attempt = 0; attempt < 16; ++attempt)
            {
                if (!slot_lock(i)) continue;
                if (static_cast<ULONG_PTR>(sModules[i].mBase) == base)
                {
                    sModules[i].mBase = 0;
                    sModules[i].mName[0] = '\0';
                }
                slot_unlock(i);
                break;
            }
        }
    }

    VOID CALLBACK on_dll_notification(ULONG reason, const WolfDllNotificationData* data, PVOID)
    {
        if (!data || !data->DllBase) return;
        const ULONG_PTR base = reinterpret_cast<ULONG_PTR>(data->DllBase);
        if (reason == LDR_DLL_NOTIFICATION_REASON_LOADED)
        {
            const WolfUnicodeString* n = data->BaseDllName ? data->BaseDllName : data->FullDllName;
            if (n && n->Buffer) module_add(base, n->Buffer, n->Length / sizeof(wchar_t));
        }
        else if (reason == LDR_DLL_NOTIFICATION_REASON_UNLOADED)
        {
            module_remove(base);
        }
    }

    // The modules loaded now (outside a crash: this takes the loader lock). With prune (the fallback, no loader notices)
    // entries no longer in the list are dropped, so a module that went away cannot name a later one at its address.
    void snapshot_modules(bool prune)
    {
        static HMODULE mods[MAX_MODULES];   // main thread only (install, then WolfMemoryLog's minute line)
        DWORD needed = 0;
        BOOL ok = EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &needed);
        if (!ok) ok = EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &needed);   // once more: a module may have come or gone mid-list
        if (!ok)
        {
            LL_WARNS("WolfCrashReport") << "EnumProcessModules failed (" << GetLastError() << "): crash frames may name no module" << LL_ENDL;
            return;
        }
        if (needed > sizeof(mods) && !sModuleListCutLogged)
        {
            sModuleListCutLogged = true;
            LL_WARNS("WolfCrashReport") << "The process has " << needed / sizeof(HMODULE) << " modules; the crash handler lists the first "
                                        << MAX_MODULES << LL_ENDL;
        }
        const DWORD count = needed / sizeof(HMODULE) < static_cast<DWORD>(MAX_MODULES) ? needed / sizeof(HMODULE) : static_cast<DWORD>(MAX_MODULES);
        if (prune)
        {
            const LONG used = slots_in_use();
            for (LONG i = 0; i < used; ++i)
            {
                const ULONG_PTR base = static_cast<ULONG_PTR>(sModules[i].mBase);
                if (base == 0) continue;
                bool present = false;
                for (DWORD k = 0; k < count && !present; ++k) present = reinterpret_cast<ULONG_PTR>(mods[k]) == base;
                if (!present) module_remove(base);
            }
        }
        for (DWORD i = 0; i < count; ++i)
        {
            // still loaded? (it may have been unloaded since the list was taken: then its unload notice may already have
            // gone by). Fine here - the main thread, outside any crash. An entry left stale anyway can only be met at a
            // crash if another image is mapped at that address, and that image's load notice rewrites the slot (module_add).
            HMODULE again = nullptr;
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    reinterpret_cast<LPCWSTR>(mods[i]), &again) || again != mods[i])
            {
                continue;
            }
            wchar_t path[1024] = {};
            const DWORD len = GetModuleFileNameW(mods[i], path, 1024);
            if (len > 0) module_add(reinterpret_cast<ULONG_PTR>(mods[i]), path, len);
        }
    }

    void log_table_full_once()
    {
        if (sModuleFull && !sModuleFullLogged)
        {
            sModuleFullLogged = true;
            LL_WARNS("WolfCrashReport") << "Crash handler's module table is full (" << MAX_MODULES << "): later modules are named \"?\" in a crash" << LL_ENDL;
        }
        if (sModuleDropped && !sModuleDroppedLogged)
        {
            sModuleDroppedLogged = true;
            LL_WARNS("WolfCrashReport") << "A module could not be added to the crash handler's table (every slot it tried was busy): it is named \"?\" in a crash" << LL_ENDL;
        }
    }

    void install_module_names()
    {
        // first the loader's own notices, then the list: a module loaded in between is in one or the other (or both:
        // module_add keeps one slot per base)
        if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll"))
        {
            const WolfLdrRegisterDllNotificationFn reg = reinterpret_cast<WolfLdrRegisterDllNotificationFn>(
                reinterpret_cast<void*>(GetProcAddress(ntdll, "LdrRegisterDllNotification")));
            PVOID cookie = nullptr;
            sDllNotifications = reg && reg(0, on_dll_notification, nullptr, &cookie) == 0;   // 0 = STATUS_SUCCESS
        }
        if (!sDllNotifications)
        {
            LL_WARNS("WolfCrashReport") << "No loader notices (LdrRegisterDllNotification): the module list is gathered again once a minute" << LL_ENDL;
        }
        snapshot_modules(false);
        log_table_full_once();
    }
#else
    void install_module_names() {}
    void log_table_full_once() {}
    void snapshot_modules(bool) {}
#endif

    // "<module file name>+0x<offset>": the file name only, never its folder (which holds the Windows user name). The
    // same shape as before (crashlib.php crParseStack: "[^\\s+]{1,128}\\+0x[0-9a-f]{1,16}"), so signatures do not change.
    // A module the table does not know: "?+0x<offset from its base>"; no module at all: "?+0x<address>", as before.
    void out_location(CrashText& o, DWORD64 pc)
    {
#if defined(_WIN64)
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(reinterpret_cast<LPCVOID>(static_cast<ULONG_PTR>(pc)), &mbi, sizeof(mbi)) == sizeof(mbi)
            && mbi.State == MEM_COMMIT && mbi.Type == MEM_IMAGE && mbi.AllocationBase)
        {
            const ULONG_PTR base = reinterpret_cast<ULONG_PTR>(mbi.AllocationBase);
            const LONG used = slots_in_use();
            for (LONG i = 0; i < used; ++i)
            {
                LONG64 slot_base = 0;
                char name[sizeof(sModules[0].mName)];
                if (static_cast<ULONG_PTR>(sModules[i].mBase) != base) continue;
                if (slot_read(i, slot_base, name, sizeof(name)) && static_cast<ULONG_PTR>(slot_base) == base && name[0])
                {
                    out_str(o, name);
                    out_str(o, "+");
                    out_hex(o, pc - static_cast<DWORD64>(base));
                    return;
                }
            }
            out_str(o, "?+");
            out_hex(o, pc - static_cast<DWORD64>(base));
            return;
        }
#endif
        out_str(o, "?+");
        out_hex(o, pc);
    }

#if defined(_M_X64)
    // Walk the crashed thread's stack from its exception context with the x64 unwind tables (RtlLookupFunctionEntry
    // / RtlVirtualUnwind, kernel32): no symbols, no allocation. A damaged stack ends the walk (the __except), it does
    // not crash the writer. No C++ objects here, so __try is allowed (C2712).
    int walk_stack(CONTEXT* ctx, DWORD64* pcs, int max)
    {
        int n = 0;
        __try
        {
            while (n < max && ctx->Rip != 0)
            {
                pcs[n++] = ctx->Rip;
                DWORD64 image_base = 0;
                PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx->Rip, &image_base, nullptr);
                if (!fn)
                {
                    // A leaf function has no unwind data: its return address is on top of the stack.
                    ctx->Rip = *reinterpret_cast<const DWORD64*>(static_cast<ULONG_PTR>(ctx->Rsp));
                    ctx->Rsp += 8;
                }
                else
                {
                    PVOID handler_data = nullptr;
                    DWORD64 establisher = 0;
                    // 0 = UNW_FLAG_NHANDLER: unwind only, call no handler.
                    RtlVirtualUnwind(0, image_base, ctx->Rip, fn, ctx, &handler_data, &establisher, nullptr);
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
        return n;
    }
#endif

    // [W106 MEMLOG 2026-11-13] What a C++ exception (0xE06D7363) threw, from its exception record. Tickets 799 and 838
    // stopped at KERNELBASE RaiseException < VCRUNTIME140 _CxxThrowException < the viewer, and only the release's own
    // files could say what it was (799: std::bad_alloc, "bad allocation", worked out by hand from the W103 CI build).
    //
    // Layout. Raymond Chen, "Decoding the parameters of a thrown C++ exception (0xE06D7363)", The Old New Thing
    // (devblogs.microsoft.com/oldnewthing/20100730-00/?p=13273): parameter 1 is the thrown object, parameter 2 the
    // information that describes it, parameter 3 (64-bit only) the module that threw it; in that information "go to
    // the fourth DWORD" (the catchable type array), in that "the second DWORD" (its first entry), in that "the second
    // DWORD" (the type descriptor), then "skip over the first two void*s and the rest is the class name"; on 64-bit
    // each of those is an offset from parameter 3. clang/lib/CodeGen/MicrosoftCXXABI.cpp, which emits the same
    // structures: ThrowInfo { Flags, CleanupFn, ForwardCompat, CatchableTypeArray }, CatchableTypeArray { NumEntries,
    // CatchableTypes[] }, CatchableType { Flags, TypeDescriptor, NonVirtualAdjustment, OffsetToVBPtr, VBTableIndex,
    // Size, CopyCtor }, all image-relative "on every target but 32-bit x86". Checked against ticket 799's minidump and
    // the W103 build: parameter 0 0x19930520, two entries ".?AVbad_alloc@std@@" and ".?AVexception@std@@", each with
    // NonVirtualAdjustment 0 and OffsetToVBPtr -1 (no virtual base).
    // Parameter 0: 0x19930520 in ticket 799's record. Wine's msvcrt (dlls/msvcrt/cppexcept.h is_cxx_exception)
    // accepts CXX_FRAME_MAGIC_VC6 0x19930520 to CXX_FRAME_MAGIC_VC8 0x19930522 and reads the same throw information
    // for all three.
    const ULONG_PTR MSC_THROW_MAGIC_FIRST = 0x19930520;
    const ULONG_PTR MSC_THROW_MAGIC_LAST = 0x19930522;
    // The decorated names of is_plain_std_exception's types, as found in the W103 build's own RTTI (.?AV = a class).
    const char* const PLAIN_STD_DECORATED[] = {
        ".?AVbad_alloc@std@@", ".?AVbad_array_new_length@std@@", ".?AVbad_cast@std@@", ".?AVbad_exception@std@@",
        ".?AVbad_optional_access@std@@", ".?AVbad_weak_ptr@std@@", ".?AVlength_error@std@@", ".?AVout_of_range@std@@",
    };
    const int MAX_THROWN_TYPES = 6;
    const size_t THROWN_NAME_CHARS = 160;
    const size_t THROWN_WHAT_CHARS = 400;

    struct ThrownInfo
    {
        int mCount;
        char mNames[MAX_THROWN_TYPES][THROWN_NAME_CHARS];
        char mWhat[THROWN_WHAT_CHARS];
    };
    ThrownInfo sThrown;   // filled and read on the writer thread only

    // Only plain C here: __try cannot be used in a function with C++ objects to unwind (C2712). Everything it reads
    // is the crashed process's own memory, which a damaged record could make unreadable: the __except keeps what was
    // read so far. Returns false when the record is not one this can read.
    bool read_cpp_throw(const EXCEPTION_RECORD* rec, ThrownInfo* out)
    {
        out->mCount = 0;
        out->mWhat[0] = '\0';
#if defined(_WIN64)
        if (rec->NumberParameters < 4 || rec->ExceptionInformation[0] < MSC_THROW_MAGIC_FIRST
            || rec->ExceptionInformation[0] > MSC_THROW_MAGIC_LAST) return false;
        const ULONG_PTR object = rec->ExceptionInformation[1];
        const ULONG_PTR throw_info = rec->ExceptionInformation[2];
        const ULONG_PTR image = rec->ExceptionInformation[3];
        if (!throw_info || !image) return false;
        bool plain = false;   // the thrown type (the array's first entry) is one of PLAIN_STD_DECORATED
        __try
        {
            const ULONG_PTR types = image + *reinterpret_cast<const DWORD*>(throw_info + 12);   // ThrowInfo.CatchableTypeArray
            const int count = *reinterpret_cast<const int*>(types);                              // NumEntries
            for (int i = 0; i < count && out->mCount < MAX_THROWN_TYPES; ++i)
            {
                const ULONG_PTR type = image + *reinterpret_cast<const DWORD*>(types + 4 + 4 * static_cast<ULONG_PTR>(i));
                const ULONG_PTR descriptor = image + *reinterpret_cast<const DWORD*>(type + 4);   // CatchableType.TypeDescriptor
                const char* name = reinterpret_cast<const char*>(descriptor + 2 * sizeof(void*)); // after pVFTable, spare
                copy_printable(out->mNames[out->mCount], THROWN_NAME_CHARS, name);
                if (out->mCount == 0)
                {
                    for (const char* known : PLAIN_STD_DECORATED)
                    {
                        if (strcmp(name, known) == 0) plain = true;
                    }
                }
                ++out->mCount;
                // what() only for those types, through the std::exception base: the entry's NonVirtualAdjustment finds
                // it inside the thrown object (a virtual base, OffsetToVBPtr != -1, is not followed), and its virtual
                // table pointer must lie in a loaded module's image before anything is called through it. VirtualQuery,
                // not GetModuleHandleExW: that takes the loader lock, which a thread that died inside LoadLibrary or
                // DllMain still holds. Source: learn.microsoft.com MEMORY_BASIC_INFORMATION - State MEM_COMMIT
                // "committed pages"; Type MEM_IMAGE "mapped into the view of an image section".
                if (plain && object && !out->mWhat[0] && strcmp(name, ".?AVexception@std@@") == 0
                    && *reinterpret_cast<const int*>(type + 12) == -1)
                {
                    const ULONG_PTR base = object + static_cast<ULONG_PTR>(static_cast<LONG_PTR>(*reinterpret_cast<const int*>(type + 8)));
                    const ULONG_PTR vtable = *reinterpret_cast<const ULONG_PTR*>(base);
                    MEMORY_BASIC_INFORMATION mbi;
                    if (vtable && VirtualQuery(reinterpret_cast<LPCVOID>(vtable), &mbi, sizeof(mbi)) == sizeof(mbi)
                        && mbi.State == MEM_COMMIT && mbi.Type == MEM_IMAGE)
                    {
                        const std::exception* e = reinterpret_cast<const std::exception*>(base);
                        copy_printable(out->mWhat, THROWN_WHAT_CHARS, e->what());
                    }
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
        return out->mCount > 0;
#else
        (void)rec;
        return false;   // 32-bit x86 keeps absolute pointers here; WolfViewer ships 64-bit Windows builds only
#endif
    }

    void write_cpp_throw(CrashText& o, const EXCEPTION_RECORD* rec)
    {
        if (!read_cpp_throw(rec, &sThrown))
        {
            out_str(o, "thrown: (the exception record has no type information)\n");
            return;
        }
        // The compiler's own type names (".?AVbad_alloc@std@@" is std::bad_alloc), the thrown type first, then the
        // types it can be caught as.
        out_str(o, "thrown: ");
        for (int i = 0; i < sThrown.mCount; ++i)
        {
            if (i > 0) out_str(o, " < ");
            out_str(o, sThrown.mNames[i]);
        }
        out_str(o, "\n");
        out_str(o, "what: ");
        out_str(o, sThrown.mWhat[0] ? sThrown.mWhat : "?");   // "?": not one of the plain standard types (see above)
        out_str(o, "\n");
    }

    // [W106 MEMLOG 2026-11-13] The process's and the computer's memory now, and the viewer's own figures from its last
    // log line (wolfmemorylog.cpp). A healthy thread writes this, so GetPerformanceInfo's slow read is fine here.
    void write_memory(CrashText& o)
    {
        char line[1024];
        if (WolfMemoryLog::formatSystemNow(line, sizeof(line), true) > 0)
        {
            out_str(o, "memory: ");
            out_str(o, line);
            out_str(o, "\n");
        }
        if (WolfMemoryLog::formatLastViewer(line, sizeof(line)) > 0)
        {
            out_str(o, "viewer memory: ");
            out_str(o, line);
            out_str(o, "\n");
        }
    }

    void write_stack_file()
    {
        HANDLE f = CreateFileW(sStackPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return;
        CrashText o;
        o.mFile = f;
        o.mUsed = 0;
        out_str(o, "WolfViewer crash stack\nformat: 1\nplatform: windows\n");
        if (sViewerVersion[0])
        {
            out_str(o, "viewer: ");
            out_str(o, sViewerVersion);
            out_str(o, "\n");
        }
        const EXCEPTION_RECORD* rec = sPointers ? sPointers->ExceptionRecord : nullptr;
        if (rec)
        {
            out_str(o, "exception: ");
            out_hex(o, static_cast<unsigned long long>(rec->ExceptionCode));
            out_str(o, rec->ExceptionCode == WOLF_ABORT_CODE ? " (abort)\n" : "\n");
            out_str(o, "address: ");
            out_location(o, static_cast<DWORD64>(reinterpret_cast<ULONG_PTR>(rec->ExceptionAddress)));
            out_str(o, "\n");
            if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2)
            {
                // ExceptionInformation[0]: 0 read, 1 write, 8 execute (DEP); [1] the address it tried to use.
                const ULONG_PTR kind = rec->ExceptionInformation[0];
                out_str(o, kind == 0 ? "access: read of " : kind == 1 ? "access: write to " : kind == 8 ? "access: execute at " : "access: ");
                out_hex(o, static_cast<unsigned long long>(rec->ExceptionInformation[1]));
                out_str(o, "\n");
            }
            if (rec->ExceptionCode == MSC_CPP_EXCEPTION)
            {
                write_cpp_throw(o, rec);
            }
            else if (sTermType[0])
            {
                // the access violation exceptionTerminateHandler forces after on_terminate noted the exception
                out_str(o, "thrown: ");
                out_str(o, sTermType);
                out_str(o, " (std::terminate)\nwhat: ");
                out_str(o, sTermWhat[0] ? sTermWhat : "?");
                out_str(o, "\n");
            }
        }
        out_str(o, "thread: ");
        out_dec(o, sCrashThreadId);
        out_str(o, "\n");
        write_memory(o);
#if defined(_M_X64)
        if (sPointers && sPointers->ContextRecord)
        {
            CONTEXT ctx = *sPointers->ContextRecord;
            DWORD64 pcs[MAX_FRAMES];
            const int n = walk_stack(&ctx, pcs, MAX_FRAMES);
            for (int i = 0; i < n; ++i)
            {
                out_str(o, "frame ");
                out_dec(o, static_cast<unsigned long long>(i));
                out_str(o, ": ");
                out_location(o, pcs[i]);
                out_str(o, "\n");
            }
        }
#endif
        out_flush(o);
        CloseHandle(f);
    }

    void write_minidump()
    {
        HANDLE f = CreateFileW(sDumpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return;
        MINIDUMP_EXCEPTION_INFORMATION mei;
        mei.ThreadId = sCrashThreadId;
        mei.ExceptionPointers = sPointers;
        mei.ClientPointers = FALSE;   // the pointers are in this process
        // Thread stacks, thread times and the module lists; no heap, no data segments (llwindebug.cpp, which is not
        // built for release, used WithDataSegs | WithIndirectlyReferencedMemory: far bigger and far more personal).
        const MINIDUMP_TYPE type = (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, type, sPointers ? &mei : nullptr, nullptr, nullptr);
        CloseHandle(f);
    }

    // Started at start-up and parked: writing from a healthy thread works after a stack overflow, and MiniDumpWriteDump
    // is meant to be called from a thread other than the one that crashed.
    DWORD WINAPI crash_writer(LPVOID)
    {
        if (WaitForSingleObject(sRequest, INFINITE) != WAIT_OBJECT_0) return 0;
        write_stack_file();
        write_minidump();
        if (sCopyLog)
        {
            CopyFileW(sLogIn, sLogOut, FALSE);   // as bugsplatSendLog copies FS::LogfileIn to FS::LogfileOut
        }
        SetEvent(sDone);
        return 0;
    }

    void write_crash(EXCEPTION_POINTERS* ep)
    {
        if (!sRequest || !sDone || GetCurrentThreadId() == sWriterThreadId) return;
        if (InterlockedCompareExchange(&sClaimed, 1, 0) != 0)
        {
            // Another thread is already writing its crash: wait, so this one does not end the process under it.
            WaitForSingleObject(sDone, WRITE_WAIT_MS);
            return;
        }
        sPointers = ep;
        sCrashThreadId = GetCurrentThreadId();
        if (SetEvent(sRequest))
        {
            WaitForSingleObject(sDone, WRITE_WAIT_MS);
        }
    }

    LONG WINAPI unhandled_filter(EXCEPTION_POINTERS* ep)
    {
        write_crash(ep);
        return sPrevFilter ? sPrevFilter(ep) : EXCEPTION_CONTINUE_SEARCH;
    }

    // abort() (an assert, a CRT check) raises SIGABRT before it ends the process; there is no exception, so the
    // context is this handler's own and the walk starts here.
    void __cdecl on_sigabrt(int)
    {
        CONTEXT ctx;
        RtlCaptureContext(&ctx);
        EXCEPTION_RECORD rec;
        memset(&rec, 0, sizeof(rec));
        rec.ExceptionCode = WOLF_ABORT_CODE;
        rec.ExceptionAddress = _ReturnAddress();
        EXCEPTION_POINTERS ep;
        ep.ExceptionRecord = &rec;
        ep.ContextRecord = &ctx;
        write_crash(&ep);
    }

    bool install_platform(const std::string& stack, const std::string& dump, const std::string& log_in,
                          const std::string& log_out, bool copy_log)
    {
        if (!copy_path(sStackPath, PATH_CHARS, stack) || !copy_path(sDumpPath, PATH_CHARS, dump)) return false;
        install_module_names();   // [W106 MEMLOG 2026-11-13] for out_location, without the loader lock at the crash
        sCopyLog = copy_log && copy_path(sLogIn, PATH_CHARS, log_in) && copy_path(sLogOut, PATH_CHARS, log_out);
        sRequest = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        sDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!sRequest || !sDone) return false;
        HANDLE t = CreateThread(nullptr, 0, crash_writer, nullptr, 0, &sWriterThreadId);
        if (!t)
        {
            CloseHandle(sRequest);
            CloseHandle(sDone);
            sRequest = sDone = nullptr;
            return false;
        }
        CloseHandle(t);   // it runs on; the handle is not needed
        sPrevFilter = SetUnhandledExceptionFilter(unhandled_filter);
        signal(SIGABRT, on_sigabrt);
        // [W106 MEMLOG 2026-11-13] after llappviewerwin32.cpp wWinMain's own set_terminate, so it is chained
        sPrevTerminate = std::set_terminate(on_terminate);
        return true;
    }
}

void WolfCrashReport::refreshModuleNames()
{
    // [W106 MEMLOG 2026-11-13] the list again only when the loader's notices are not available (see install_module_names)
    if (!sRequest) return;
    if (!sDllNotifications) snapshot_modules(true);
    log_table_full_once();
}

bool WolfCrashReport::writeForException(void* exception_pointers)
{
    EXCEPTION_POINTERS* ep = static_cast<EXCEPTION_POINTERS*>(exception_pointers);
    if (!ep || !ep->ExceptionRecord || !sRequest) return false;
    if (ep->ExceptionRecord->ExceptionCode == MSC_CPP_EXCEPTION) return false;
    if (GetCurrentThreadId() == sWriterThreadId) return false;
    write_crash(ep);
    return true;
}

#else // ! LL_WINDOWS: Linux and macOS, from LLApp's fatal-signal handler (llapp.cpp default_unix_signal_handler)

namespace
{
    char sStackPath[2048] = {};
    char sLogIn[2048] = {};
    char sLogOut[2048] = {};
    bool sCopyLog = false;
    // Once per process. std::atomic_flag "shall be lock-free" ([atomics.flag]) and a lock-free atomic operation may
    // be used in a signal handler ([support.signal]), so two threads crashing at once cannot both get past it.
    std::atomic_flag sWritten;   // C++20: default-constructed clear ([atomics.flag], P0883)
    const off_t LOG_COPY_MAX = 8 * 1024 * 1024;

    bool copy_path(char* dst, size_t cap, const std::string& s)
    {
        if (s.empty() || s.size() + 1 > cap) return false;
        memcpy(dst, s.c_str(), s.size() + 1);
        return true;
    }

    struct CrashText
    {
        int mFd;
        size_t mUsed;
        char mBuf[4096];
    };

    void write_all(int fd, const char* p, size_t n)
    {
        while (n > 0)
        {
            const ssize_t w = write(fd, p, n);
            if (w <= 0) return;
            p += w;
            n -= static_cast<size_t>(w);
        }
    }

    void out_flush(CrashText& o)
    {
        write_all(o.mFd, o.mBuf, o.mUsed);
        o.mUsed = 0;
    }

    void out_str(CrashText& o, const char* s)
    {
        for (; *s; ++s)
        {
            if (o.mUsed == sizeof(o.mBuf)) out_flush(o);
            o.mBuf[o.mUsed++] = *s;
        }
    }

    void out_hex(CrashText& o, unsigned long long v)
    {
        char t[20];
        int n = 0;
        do
        {
            const unsigned digit = static_cast<unsigned>(v & 0xF);
            t[n++] = static_cast<char>(digit < 10 ? '0' + digit : 'a' + digit - 10);
            v >>= 4;
        } while (v && n < 16);
        char s[20];
        int k = 0;
        s[k++] = '0';
        s[k++] = 'x';
        while (n > 0) s[k++] = t[--n];
        s[k] = '\0';
        out_str(o, s);
    }

    void out_dec(CrashText& o, unsigned long long v)
    {
        char t[24];
        int n = 0;
        do
        {
            t[n++] = static_cast<char>('0' + static_cast<int>(v % 10));
            v /= 10;
        } while (v && n < 20);
        char s[24];
        int k = 0;
        while (n > 0) s[k++] = t[--n];
        s[k] = '\0';
        out_str(o, s);
    }

    // "<file name>+0x<offset>", the file name only (its folder holds the home folder's name).
    void out_location(CrashText& o, const void* pc)
    {
        Dl_info info;
        if (pc && dladdr(pc, &info) && info.dli_fname && info.dli_fbase)
        {
            const char* base = info.dli_fname;
            for (const char* p = info.dli_fname; *p; ++p)
            {
                if (*p == '/') base = p + 1;
            }
            out_str(o, *base ? base : "?");
            out_str(o, "+");
            out_hex(o, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(pc) - reinterpret_cast<uintptr_t>(info.dli_fbase)));
            return;
        }
        out_str(o, "?+");
        out_hex(o, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(pc)));
    }

    const char* signal_name(int signum)
    {
        switch (signum)
        {
        case SIGSEGV: return "SIGSEGV";
        case SIGBUS: return "SIGBUS";
        case SIGILL: return "SIGILL";
        case SIGFPE: return "SIGFPE";
        case SIGABRT: return "SIGABRT";
        case SIGQUIT: return "SIGQUIT";
        default: return "signal";
        }
    }

    // The faulting instruction, from the signal's machine context. Linux only; on macOS the frames name the place.
    const void* faulting_pc(void* ucontext)
    {
        if (!ucontext) return nullptr;
#if LL_LINUX && defined(__x86_64__)
        return reinterpret_cast<const void*>(static_cast<ucontext_t*>(ucontext)->uc_mcontext.gregs[REG_RIP]);
#elif LL_LINUX && defined(__aarch64__)
        return reinterpret_cast<const void*>(static_cast<ucontext_t*>(ucontext)->uc_mcontext.pc);
#else
        return nullptr;
#endif
    }

    void copy_log_tail()
    {
        const int in = open(sLogIn, O_RDONLY | O_CLOEXEC);
        if (in < 0) return;
        const int out = open(sLogOut, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (out >= 0)
        {
            const off_t size = lseek(in, 0, SEEK_END);
            lseek(in, size > LOG_COPY_MAX ? size - LOG_COPY_MAX : 0, SEEK_SET);
            static char buf[65536];
            ssize_t n;
            while ((n = read(in, buf, sizeof(buf))) > 0)
            {
                write_all(out, buf, static_cast<size_t>(n));
            }
            close(out);
        }
        close(in);
    }

    void on_fatal_signal(int signum, void* siginfo, void* ucontext)
    {
        if (sWritten.test_and_set()) return;
        const int fd = open(sStackPath, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd >= 0)
        {
            CrashText o;
            o.mFd = fd;
            o.mUsed = 0;
#if LL_DARWIN
            out_str(o, "WolfViewer crash stack\nformat: 1\nplatform: mac\n");
#else
            out_str(o, "WolfViewer crash stack\nformat: 1\nplatform: linux\n");
#endif
            if (sViewerVersion[0])
            {
                out_str(o, "viewer: ");
                out_str(o, sViewerVersion);
                out_str(o, "\n");
            }
            out_str(o, "signal: ");
            out_dec(o, static_cast<unsigned long long>(signum));
            out_str(o, " (");
            out_str(o, signal_name(signum));
            out_str(o, ")\n");
            if (siginfo && (signum == SIGSEGV || signum == SIGBUS || signum == SIGILL || signum == SIGFPE))
            {
                out_str(o, "fault at: ");
                out_hex(o, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(static_cast<siginfo_t*>(siginfo)->si_addr)));
                out_str(o, "\n");
            }
            if (const void* pc = faulting_pc(ucontext))
            {
                out_str(o, "address: ");
                out_location(o, pc);
                out_str(o, "\n");
            }
            if (sTermType[0])
            {
                out_str(o, "thrown: ");
                out_str(o, sTermType);
                out_str(o, "\nwhat: ");
                out_str(o, sTermWhat[0] ? sTermWhat : "?");   // as on Windows: "?" when there is no plain what() text
                out_str(o, "\n");
            }
            {   // [W106 MEMLOG 2026-11-13] memory now and the viewer's last figures (wolfmemorylog.cpp). Static, not on
                // the crashed thread's stack (this handler runs on it; once per process: sWritten).
                static char line[1024];
                if (WolfMemoryLog::formatSystemNow(line, sizeof(line), true) > 0)
                {
                    out_str(o, "memory: ");
                    out_str(o, line);
                    out_str(o, "\n");
                }
                if (WolfMemoryLog::formatLastViewer(line, sizeof(line)) > 0)
                {
                    out_str(o, "viewer memory: ");
                    out_str(o, line);
                    out_str(o, "\n");
                }
            }
            // backtrace() from inside the handler: the first frames are this handler and LLApp's, then the signal
            // trampoline, then the code that crashed. The website's signature starts at the "address:" frame.
            void* frames[MAX_FRAMES];
            const int n = backtrace(frames, MAX_FRAMES);
            for (int i = 0; i < n; ++i)
            {
                out_str(o, "frame ");
                out_dec(o, static_cast<unsigned long long>(i));
                out_str(o, ": ");
                out_location(o, frames[i]);
                out_str(o, "\n");
            }
            out_flush(o);
            close(fd);
        }
        if (sCopyLog) copy_log_tail();
    }

    bool install_platform(const std::string& stack, const std::string& /*dump*/, const std::string& log_in,
                          const std::string& log_out, bool copy_log)
    {
        if (!copy_path(sStackPath, sizeof(sStackPath), stack)) return false;
        sCopyLog = copy_log && copy_path(sLogIn, sizeof(sLogIn), log_in) && copy_path(sLogOut, sizeof(sLogOut), log_out);
        // The first backtrace() call loads libgcc's unwinder (dlopen, malloc); do it now, not in a crashed process.
        void* warm[2];
        backtrace(warm, 2);
        LLApp::setFatalSignalHook(on_fatal_signal);
        // [W106 MEMLOG 2026-11-13] after llappviewerlinux.cpp main's own set_terminate (macOS has none), so it is chained
        sPrevTerminate = std::set_terminate(on_terminate);
        return true;
    }
}

#endif // ! LL_WINDOWS

void WolfCrashReport::installHandler(bool second_instance)
{
#if defined(LL_BUGSPLAT)
    (void)second_instance;   // BugSplat writes and sends its own (llappviewerwin32.cpp bugsplatSendLog)
    (void)&install_platform;   // built but not used: no unused-function warning
#else
    // The run's dump folder: llappviewer.cpp's constructor points the debug files at LL_PATH_DUMP (setDebugFileNames),
    // which made it (lldir.cpp getDumpDir). The log: initLoggingAndGetLastDuration logs to LL_PATH_LOGS APP_NAME.log.
    const std::string dir = gDirUtilp->getDumpDir();
    const std::string sep = gDirUtilp->getDirDelimiter();
    // [W106 MEMLOG 2026-11-13] the build's version, written into crash_stack.txt as "viewer:" (see sViewerVersion)
    copy_printable(sViewerVersion, sizeof(sViewerVersion), LLVersionInfo::instance().getChannelAndVersion().c_str());
    const bool ok = install_platform(dir + sep + STACK_FILE, dir + sep + APP_NAME + ".dmp",
                                     gDirUtilp->getExpandedFilename(LL_PATH_LOGS, APP_NAME + ".log"), dir + sep + APP_NAME + ".log",
                                     !second_instance);
    if (ok)
    {
        LL_INFOS("WolfCrashReport") << "Crash files for this run go to " << dir << LL_ENDL;
    }
    else
    {
        LL_WARNS("WolfCrashReport") << "Crash handler not installed (dump folder " << dir << ")" << LL_ENDL;
    }
#endif
}

// ===================================================================================================================
// Next time: find, pack and send.
// ===================================================================================================================

namespace
{
    const char* CRASH_API = "https://www.wolf-grid.com/viewercrashreport.php";
    // Matches viewercrashreport.php: CR_MAX_TEXT_GZ for each text file, CR_MAX_DUMP_GZ / CR_MAX_DUMP_RAW for the dump.
    const S64 MAX_LOG_BYTES = 4 * 1024 * 1024;          // the log's tail, before scrubbing, as the Flea Report
    const S64 MAX_STACK_BYTES = 64 * 1024;
    const S64 MAX_DUMP_RAW = 32 * 1024 * 1024;
    const size_t MAX_DUMP_GZ = 8 * 1024 * 1024;
    const time_t SEND_MAX_AGE = 7 * 24 * 60 * 60;      // older crashes are not sent (Flea Report CRASH_MAX_AGE)
    const time_t KEEP_FOLDER_AGE = 30 * 24 * 60 * 60;  // crash folders on this computer are deleted after this
    const size_t MAX_PER_RUN = 3;

    struct Part
    {
        std::string mField;
        std::string mFileName;
        std::string mType;
        std::string mData;
    };

    struct Package
    {
        std::string mDir;
        std::vector<std::pair<std::string, std::string>> mFields;
        std::vector<Part> mParts;
    };

    struct Found
    {
        std::string mDir;
        std::string mCrashId;
        time_t mWhen = 0;
    };

    time_t file_time(const std::string& path)
    {
        llstat st;
        return LLFile::stat(path, &st) == 0 ? st.st_mtime : 0;
    }

    void write_done(const std::string& dir, const std::string& text)
    {
        llofstream out((dir + gDirUtilp->getDirDelimiter() + DONE_FILE).c_str());
        if (out.is_open()) out << text << "\n";
    }

    std::string utc_text(time_t t)
    {
        struct tm g;
#if LL_WINDOWS
        gmtime_s(&g, &t);
#else
        gmtime_r(&t, &g);
#endif
        char buf[32];
        strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S UTC", &g);
        return buf;
    }

    // Crash folders of earlier runs. Deletes the ones older than KEEP_FOLDER_AGE (no eternal logs on the resident's
    // computer either); returns those from the last SEND_MAX_AGE that hold crash files and have not been dealt with.
    std::vector<Found> find_crashes()
    {
        std::vector<Found> found;
        const std::string logdir = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "");
        const std::string sep = gDirUtilp->getDirDelimiter();
        const std::string this_run = gDirUtilp->dumpDirExists() ? gDirUtilp->getBaseFileName(gDirUtilp->getDumpDir()) : std::string();
        const time_t now = time(nullptr);
        std::vector<std::string> names;
        {
            LLDirIterator it(logdir, "dump-*");
            std::string name;
            while (it.next(name)) names.push_back(name);
        }
        for (const std::string& name : names)
        {
            // Only folders named as lldir.cpp getDumpDir names them: "dump-" + a UUID (36 characters).
            if (name == this_run || name.size() != 41 || name.compare(0, 5, "dump-") != 0) continue;
            const std::string id = name.substr(5);
            const std::string dir = logdir + name;
            if (!LLUUID::validate(id) || !LLFile::isdir(dir)) continue;
            const time_t stack_time = file_time(dir + sep + STACK_FILE);
            const time_t dump_time = file_time(dir + sep + APP_NAME + ".dmp");
            const time_t newest = std::max({ stack_time, dump_time, file_time(dir + sep + "static_debug_info.log"), file_time(dir) });
            if (newest > 0 && now - newest > KEEP_FOLDER_AGE)
            {
                LL_INFOS("WolfCrashReport") << "Deleting old crash folder " << name << LL_ENDL;
                gDirUtilp->deleteDirAndContents(dir);
                continue;
            }
            const time_t when = std::max(stack_time, dump_time);
            if (when == 0 || now - when > SEND_MAX_AGE || file_time(dir + sep + DONE_FILE) != 0) continue;
            Found f;
            f.mDir = dir;
            f.mCrashId = id;
            f.mWhen = when;
            found.push_back(f);
        }
        std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.mWhen > b.mWhen; });
        return found;
    }

    bool read_file(const std::string& path, S64 max_bytes, std::string& out)
    {
        llifstream in(path.c_str(), std::ios::in | std::ios::binary);
        if (!in.is_open()) return false;
        in.seekg(0, std::ios::end);
        const std::streamoff size = in.tellg();
        if (size <= 0 || size > max_bytes) return false;
        in.seekg(0, std::ios::beg);
        out.assign(static_cast<size_t>(size), '\0');
        in.read(&out[0], static_cast<std::streamsize>(out.size()));
        out.resize(static_cast<size_t>(in.gcount()));
        return !out.empty();
    }

    std::string one_line(std::string s, size_t max)
    {
        for (char& c : s)
        {
            if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        }
        LLStringUtil::trim(s);
        if (s.size() > max) s.resize(max);
        return s;
    }

    // The fields of static_debug_info.log (llappviewer.cpp writeDebugInfo / initCrashReporting gDebugInfo) that help
    // with a crash. Not sent: AgentID and LoginName (the website knows who sent it), SettingsFilename, ViewerExePath
    // and CurrentPath (folders with the computer's user name), ParcelMediaURL / ParcelMusicURL, SLLog.
    std::string debug_info_text(const LLSD& info, const std::vector<std::string>& secrets, std::vector<std::pair<std::string, std::string>>& fields)
    {
        static const char* const KEYS[][2] = {
            { "ClientInfo", "Name" }, { "ClientInfo", "Version" }, { "ClientInfo", "Platform" }, { "ClientInfo", "AddressSize" },
            { "ClientInfo", "Flavor" }, { "CPUInfo", "CPUString" }, { "RAMInfo", "Physical" }, { "RAMInfo", "Allocated" },
            { "OSInfo", "" }, { "GraphicsCard", "" }, { "GridName", "" }, { "StartupState", "" }, { "CurrentRegion", "" },
            { "CurrentSimHost", "" }, { "MainloopTimeoutState", "" }, { "FirstLogin", "" }, { "FirstRunThisInstall", "" },
            { "FoundOtherInstanceAtStartup", "" }, { "FatalMessage", "" },
            { "WolfReleaseChannel", "" },   // [BETA CHANNEL 2026-11-12/] llappviewer.cpp wolf_write_client_info
        };
        std::string text = "WolfViewer crash: from static_debug_info.log\n";
        for (const auto& k : KEYS)
        {
            if (!info.has(k[0])) continue;
            const LLSD& v = k[1][0] ? info[k[0]][k[1]] : info[k[0]];
            if (v.isUndefined() || v.isMap() || v.isArray()) continue;
            const std::string name = k[1][0] ? std::string(k[0]) + "." + k[1] : std::string(k[0]);
            text += name + ": " + one_line(v.asString(), 2000) + "\n";
        }
        text = WolfLogScrub::wolf_scrub_log(text, secrets);
        if (info.has("ClientInfo"))
        {
            fields.emplace_back("crashed_viewer", one_line(info["ClientInfo"]["Name"].asString() + " " + info["ClientInfo"]["Version"].asString(), 120));
        }
        // [BETA CHANNEL 2026-11-12] whether the crashed run was a beta (viewercrashreport.php also works it out from its own feeds)
        if (info.has("WolfReleaseChannel")) fields.emplace_back("crashed_channel", one_line(info["WolfReleaseChannel"].asString(), 16));
        if (info.has("CurrentRegion")) fields.emplace_back("crashed_region", one_line(info["CurrentRegion"].asString(), 128));
        if (info.has("StartupState")) fields.emplace_back("startup_state", one_line(info["StartupState"].asString(), 64));
        if (info.has("GraphicsCard")) fields.emplace_back("crashed_gpu", one_line(info["GraphicsCard"].asString(), 200));
        // [VULKAN BACKEND 2026-11-08] gDebugInfo["WolfVulkan"] (llappviewer.cpp): which renderer drew, and the Vulkan device
        if (info.has("WolfVulkan"))
        {
            fields.emplace_back("crashed_renderer", one_line(info["WolfVulkan"]["renderer"].asString(), 16));
            fields.emplace_back("crashed_vulkan_device", one_line(info["WolfVulkan"]["vulkan_device"].asString(), 120));
            fields.emplace_back("crashed_vulkan_driver", one_line(info["WolfVulkan"]["vulkan_driver"].asString(), 120));
            fields.emplace_back("crashed_vulkan_api", one_line(info["WolfVulkan"]["vulkan_api"].asString(), 32));
        }
        if (info.has("FatalMessage"))
        {
            fields.emplace_back("fatal", one_line(WolfLogScrub::wolf_scrub_log(info["FatalMessage"].asString(), secrets), 500));
        }
        return text;
    }

    // Runs on the "General" work queue: read and pack every crash folder found.
    std::vector<Package> prepare(const std::vector<Found>& crashes, const std::vector<std::string>& secrets,
                                 const std::vector<std::pair<std::string, std::string>>& common)
    {
        std::vector<Package> packages;
        const std::string sep = gDirUtilp->getDirDelimiter();
        for (const Found& c : crashes)
        {
            Package p;
            p.mDir = c.mDir;
            p.mFields = common;
            p.mFields.emplace_back("crashid", c.mCrashId);
            p.mFields.emplace_back("crashtime", llformat("%lld", static_cast<long long>(c.mWhen)));

            std::string text, gz;
            std::string stack_viewer;   // [W106 MEMLOG 2026-11-13] the stack file's "viewer:" line (write_stack_file / on_fatal_signal)
            if (read_file(c.mDir + sep + STACK_FILE, MAX_STACK_BYTES, text))
            {
                // the "viewer:" line, and the "thrown:" / "what:" lines through the Flea Report's scrub (they come from
                // the crashed program's own exception text)
                std::istringstream lines(text);
                std::string line, kept;
                while (std::getline(lines, line))
                {
                    if (stack_viewer.empty() && line.compare(0, 8, "viewer: ") == 0)
                    {
                        stack_viewer = one_line(line.substr(8), 120);
                    }
                    else if (line.compare(0, 8, "thrown: ") == 0 || line.compare(0, 6, "what: ") == 0)
                    {
                        const size_t colon = line.find(": ") + 2;
                        line = line.substr(0, colon) + one_line(WolfLogScrub::wolf_scrub_log(line.substr(colon), secrets), 600);
                    }
                    kept += line;
                    kept += '\n';
                }
                text = kept;
                if (WolfLogScrub::gzip_string(text, gz)) p.mParts.push_back({ "stack", "crash-stack.txt.gz", "application/gzip", gz });
            }

            std::string raw;
            std::string sl_grid_name;
            std::string sl_sim_host;
            if (read_file(c.mDir + sep + "static_debug_info.log", 1024 * 1024, raw))
            {
                LLSD info;
                std::istringstream in(raw);
                if (LLSDSerialize::fromXML(info, in, false) > 0 && info.isMap())
                {
                    if (info.has("GridName")) sl_grid_name = info["GridName"].asString();
                    if (info.has("CurrentSimHost")) sl_sim_host = info["CurrentSimHost"].asString();
                    if (wolfIsSecondLifeCrash(sl_grid_name, sl_sim_host, std::string()))
                    {
                        write_done(c.mDir, "not sent: Second Life session crash");
                        continue;
                    }
                    const std::string info_text = debug_info_text(info, secrets, p.mFields);
                    if (WolfLogScrub::gzip_string(info_text, gz)) p.mParts.push_back({ "info", "crash-info.txt.gz", "application/gzip", gz });
                }
            }
            // [W106 MEMLOG 2026-11-13] no static_debug_info.log (a crash before writeDebugInfo): the version from the stack
            // file, so viewercrashreport.php's "Crashed viewer:" is not "(not recorded ...)"
            const bool has_version = std::any_of(p.mFields.begin(), p.mFields.end(),
                [](const std::pair<std::string, std::string>& f) { return f.first == "crashed_viewer"; });
            if (!has_version && !stack_viewer.empty()) p.mFields.emplace_back("crashed_viewer", stack_viewer);

            // The log as the crash left it (copied by the handler). WolfViewer.old is not used: after more than one
            // run it may be a different session's.
            if (WolfLogScrub::read_tail(c.mDir + sep + APP_NAME + ".log", text, MAX_LOG_BYTES))
            {
                if (wolfIsSecondLifeCrash(sl_grid_name, sl_sim_host, text))
                {
                    write_done(c.mDir, "not sent: Second Life session crash");
                    continue;
                }
                if (WolfLogScrub::gzip_string(WolfLogScrub::wolf_scrub_log(text, secrets), gz))
                {
                    p.mParts.push_back({ "log", "crash-" + APP_NAME + ".log.gz", "application/gzip", gz });
                }
            }

            // The minidump, only if it really is one ("MDMP", minidumpapiset.h MINIDUMP_SIGNATURE) and fits.
            std::string dmp;
            if (read_file(c.mDir + sep + APP_NAME + ".dmp", MAX_DUMP_RAW, dmp))
            {
                if (dmp.size() >= 4 && dmp.compare(0, 4, "MDMP") == 0 && WolfLogScrub::gzip_string(dmp, gz) && gz.size() <= MAX_DUMP_GZ)
                {
                    p.mParts.push_back({ "dump", APP_NAME + ".dmp.gz", "application/gzip", gz });
                }
                else
                {
                    p.mFields.emplace_back("dump_skipped", llformat("%d bytes, not a minidump or too large compressed", static_cast<S32>(dmp.size())));
                }
            }
            if (!p.mParts.empty()) packages.push_back(p);
        }
        return packages;
    }

    // multipart/form-data (RFC 7578), as wolffloaterbugreport.cpp sendCoro. Returns the HTTP status (0 = no answer)
    // and the JSON reply.
    S32 post_package(const Package& p, LLSD& reply)
    {
        LLUUID rnd;
        rnd.generate();
        const std::string boundary = "----WolfCrashReport" + rnd.asString();
        LLCore::BufferArray::ptr_t raw(new LLCore::BufferArray());
        auto put = [&raw](const std::string& s) { raw->append(s.data(), s.size()); };
        for (const auto& f : p.mFields)
        {
            put("--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + f.first + "\"\r\n"
                "Content-Type: text/plain; charset=utf-8\r\n\r\n" + f.second + "\r\n");
        }
        for (const Part& part : p.mParts)
        {
            put("--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + part.mField + "\"; filename=\"" + part.mFileName + "\"\r\n"
                "Content-Type: " + part.mType + "\r\n\r\n");
            put(part.mData);
            put("\r\n");
        }
        put("--" + boundary + "--\r\n");

        LLCoreHttpUtil::HttpCoroutineAdapter::ptr_t adapter =
            std::make_shared<LLCoreHttpUtil::HttpCoroutineAdapter>("WolfCrashReport", LLCore::HttpRequest::DEFAULT_POLICY_ID);
        LLCore::HttpRequest::ptr_t request = std::make_shared<LLCore::HttpRequest>();
        LLCore::HttpOptions::ptr_t options = WolfGrid::makeVerifiedHttpOptions();
        options->setTimeout(180);
        LLCore::HttpHeaders::ptr_t headers = std::make_shared<LLCore::HttpHeaders>();
        headers->append(HTTP_OUT_HEADER_ACCEPT, "application/json");
        headers->append(HTTP_OUT_HEADER_CONTENT_TYPE, "multipart/form-data; boundary=" + boundary);
        headers->append("X-Wolf-Agent", gAgentID.asString());
        headers->append("X-Wolf-Session", gAgentSessionID.asString());
        LLSD result = adapter->postRawAndSuspend(request, CRASH_API, raw, options, headers);

        LLCore::HttpStatus status = LLCoreHttpUtil::HttpCoroutineAdapter::getStatusFromLLSD(
            result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS]);
        reply = LLSD();
        if (result.has(LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW))
        {
            const LLSD::Binary& bin = result[LLCoreHttpUtil::HttpCoroutineAdapter::HTTP_RESULTS_RAW].asBinary();
            boost::system::error_code ec;
            boost::json::value v = boost::json::parse(std::string(bin.begin(), bin.end()), ec);
            if (!ec) reply = LlsdFromJson(v);
        }
        if (status) return 200;
        return status.isHttpStatus() ? static_cast<S32>(status.getType()) : 0;
    }

    void send_coro(std::vector<Package> packages)
    {
        S32 sent = 0;
        for (const Package& p : packages)
        {
            if (LLApp::isExiting()) return;
            LLSD reply;
            const S32 http = post_package(p, reply);
            const bool ok = reply.isMap() && reply["success"].asBoolean();
            if (ok)
            {
                // A repeat (the reply to an earlier send was lost) is fine: the website keeps one per crash id.
                write_done(p.mDir, "sent " + utc_text(time(nullptr)) + (reply["duplicate"].asBoolean() ? " (already received)" : ""));
                if (!reply["duplicate"].asBoolean()) ++sent;
                LL_INFOS("WolfCrashReport") << "Crash report sent from " << gDirUtilp->getBaseFileName(p.mDir) << LL_ENDL;
            }
            else if (http >= 400 && http < 500 && http != 401 && http != 403 && http != 408 && http != 429)
            {
                // The website will never take this one (too big, damaged): record it so it is not tried every run.
                const std::string why = reply.isMap() ? reply["error"].asString() : std::string();
                write_done(p.mDir, "refused " + utc_text(time(nullptr)) + " (HTTP " + std::to_string(http) + "): " + why);
                LL_WARNS("WolfCrashReport") << "Crash report refused (HTTP " << http << "): " << why << LL_ENDL;
            }
            else
            {
                // No answer, a server error, a rate limit or a session problem: left for a later run (up to 7 days).
                LL_WARNS("WolfCrashReport") << "Crash report not sent now (HTTP " << http << "); will try again next time" << LL_ENDL;
                break;
            }
        }
        if (sent > 0)
        {
            LLNotificationsUtil::add("WolfCrashReportSent");
        }
    }
}

void WolfCrashReport::sendPendingOnce()
{
    static bool done = false;
    if (done) return;
    done = true;

    LLAppViewer* app = LLAppViewer::instance();
    if (!app || app->isSecondInstance()) return;   // the first instance deals with the folders

    std::vector<Found> crashes = find_crashes();   // also deletes folders older than 30 days
    if (crashes.empty()) return;

    if (!gSavedSettings.getBOOL("WolfCrashReportsAuto"))
    {
        // Turned off: these are never sent, not even if it is turned on again later.
        for (const Found& c : crashes) write_done(c.mDir, "not sent: automatic crash reports were off");
        LL_INFOS("WolfCrashReport") << crashes.size() << " crash(es) not sent: WolfCrashReportsAuto is off" << LL_ENDL;
        return;
    }
    // The request carries this login's agent and session ids: only to Wolf's own site, only from a Wolf login. A
    // crash found on another grid stays for the next Wolf Territories login.
    if (!WolfGrid::isWolfTerritories()) return;

    if (crashes.size() > MAX_PER_RUN) crashes.resize(MAX_PER_RUN);   // the newest; the rest wait for later runs

    std::vector<std::pair<std::string, std::string>> common;
    common.emplace_back("viewer", LLVersionInfo::instance().getChannelAndVersion());
    // [BETA CHANNEL 2026-11-12] the viewer sending the report: its channel, and whether "Get beta versions" is ticked
    common.emplace_back("release_channel", WolfUpdate::channelWord());
    common.emplace_back("beta_optin", gSavedSettings.getBOOL("WolfViewerGetBetaVersions") ? "1" : "0");
    common.emplace_back("os", LLOSInfo::instance().getOSString());
    common.emplace_back("gpu", gGLManager.getRawGLString());
    {   // [VULKAN BACKEND 2026-11-08] the renderer now, and the Vulkan device of this PC
        const LLSD vk = WolfVkBridge::reportFields();
        common.emplace_back("renderer", vk["renderer"].asString());
        common.emplace_back("vulkan_device", vk["vulkan_device"].asString());
        common.emplace_back("vulkan_driver", vk["vulkan_driver"].asString());
        common.emplace_back("vulkan_api", vk["vulkan_api"].asString());
        common.emplace_back("vulkan_hand_over", vk["vulkan_hand_over"].asString());   // [SHARED IMAGES 2026-11-08/]
    }
#if LL_WINDOWS
    common.emplace_back("platform", "windows");
#elif LL_DARWIN
    common.emplace_back("platform", "mac");
#else
    common.emplace_back("platform", "linux");
#endif
    const std::vector<std::string> secrets = { gAgentSessionID.asString(), gAgent.getSecureSessionID().asString() };

    auto launch = [](std::vector<Package> packages)
    {
        if (packages.empty()) return;
        LLCoros::instance().launch("WolfCrashReport", [packages]() { send_coro(packages); });
    };
    LL::WorkQueue::ptr_t main_queue = LL::WorkQueue::getInstance("mainloop");
    LL::WorkQueue::ptr_t general_queue = LL::WorkQueue::getInstance("General");
    if (!main_queue || !general_queue
        || !main_queue->postTo(general_queue, [crashes, secrets, common]() { return prepare(crashes, secrets, common); }, launch))
    {
        launch(prepare(crashes, secrets, common));
    }
}

// ===================================================================================================================
// [NVIDIA DRIVER CRASHES 2026-11-01] Tickets 343, 370, 373 (Linux, driver 615.71.09) and 406 (Windows, 621.01), two
// residents, both on a GeForce RTX 3050: a null read on a thread the NVIDIA OpenGL driver started itself, no viewer code
// on that thread's stack (Linux: __memcmpeq_avx2 / libnvidia-glcore.so frames down to start_thread and clone; Windows:
// nvoglv64.dll frames down to the thread start in kernel32/ntdll). The viewer always turned the driver's Threaded
// Optimisation on (llappviewerwin32.cpp ll_nvapi_init on Windows, linux_tools/wrapper.sh on Linux) - it hands the
// driver's GL work to a worker thread of its own. The driver's symbols are not public, so which of its threads it was
// cannot be proven; what the viewer can do is stop forcing that worker on a computer where the driver has crashed on
// its own thread. Source: region-terrain-work/nvidia-crashes-2026-11-01/README.md.
// ===================================================================================================================

namespace
{
    const char* const NV_THREADED = "WolfNvidiaThreadedOptimization";
    const char* const NV_CHECKED = "WolfNvidiaDriverCrashChecked";
#if LL_LINUX
    // linux_tools/wrapper.sh looks for this file in the user folder (lldir_linux.cpp initAppDirs: $WOLFVIEWER_X64_USER_DIR
    // or ~/.wolfviewer_x64) before it starts the viewer: there = __GL_THREADED_OPTIMIZATIONS=0.
    const char* const NV_OFF_FLAG = "nvidia_threaded_optimisation_off";
#endif
    bool sNvidiaNotice = false;

    // A frame as out_location writes it, "<module file name>+0x<offset>" (or "?+0x<address>"): its module, lower case.
    std::string frame_module(const std::string& loc)
    {
        const size_t plus = loc.rfind('+');
        std::string m = plus == std::string::npos ? loc : loc.substr(0, plus);
        LLStringUtil::toLower(m);
        return m;
    }

    bool is_nvidia_gl(const std::string& m)
    {
        // Ticket 406: nvoglv64.dll (the 64-bit NVIDIA OpenGL driver); 343/370/373: libnvidia-glcore.so.<driver version>
        return m == "nvoglv64.dll" || m.compare(0, 19, "libnvidia-glcore.so") == 0;
    }

    bool is_thread_system(const std::string& m)
    {
        // What else is on a driver-started thread in those four: libc.so.6 (__memcmpeq_avx2, start_thread, __clone -
        // Ubuntu glibc 2.43-2ubuntu2), KERNEL32.DLL and ntdll.dll (the Windows thread start)
        return m == "kernel32.dll" || m == "ntdll.dll" || m.compare(0, 7, "libc.so") == 0;
    }

    // crash_stack.txt (write_stack_file / on_fatal_signal above): true when the crashed thread is the NVIDIA OpenGL
    // driver's own - every frame from the faulting address down is the driver or the system's thread start.
    bool driver_thread_crash(const std::string& text)
    {
        std::string address;
        std::vector<std::string> frames;
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.compare(0, 9, "address: ") == 0)
            {
                address = line.substr(9);
            }
            else if (line.compare(0, 6, "frame ") == 0)
            {
                const size_t colon = line.find(": ");
                if (colon != std::string::npos) frames.push_back(line.substr(colon + 2));
            }
        }
        if (address.empty()) return false;
        // Linux: backtrace() from the handler lists the handler and the signal trampoline first (on_fatal_signal), so
        // the crashed code starts at the frame that is the address; Windows: frame 0 is the address.
        size_t at = 0;
        while (at < frames.size() && frames[at] != address) ++at;
        if (at == frames.size()) return false;
        bool nvidia = false;
        for (size_t i = at; i < frames.size(); ++i)
        {
            const std::string m = frame_module(frames[i]);
            if (is_nvidia_gl(m))
            {
                nvidia = true;
            }
            else if (!is_thread_system(m))
            {
                return false;   // the viewer's own code (or anything else) is on that stack: some other crash
            }
        }
        return nvidia;
    }

    void sync_linux_flag()
    {
#if LL_LINUX
        const std::string path = gDirUtilp->getOSUserAppDir() + gDirUtilp->getDirDelimiter() + NV_OFF_FLAG;
        if (gSavedSettings.getBOOL(NV_THREADED))
        {
            if (LLFile::isfile(path) && LLFile::remove(path) != 0)
            {
                LL_WARNS("WolfCrashReport") << "Could not remove " << path << LL_ENDL;
            }
        }
        else if (!LLFile::isfile(path))
        {
            llofstream out(path.c_str());
            if (out.is_open())
            {
                out << "WolfViewer: NVIDIA Threaded Optimisation is off (Preferences > Graphics > Hardware Settings). "
                       "The launcher (wolfviewer) reads this file and starts the viewer with __GL_THREADED_OPTIMIZATIONS=0.\n";
            }
            else
            {
                LL_WARNS("WolfCrashReport") << "Could not write " << path << LL_ENDL;
            }
        }
#endif
    }
}

std::string WolfCrashReport::thisRunFolder()
{
    return gDirUtilp->dumpDirExists() ? gDirUtilp->getBaseFileName(gDirUtilp->getDumpDir()) : std::string();
}

bool WolfCrashReport::runLeftCrashStack(const std::string& folder)
{
    // the same folder shape and stack file checkDriverCrash and find_crashes look at
    if (folder.size() != 41 || folder.compare(0, 5, "dump-") != 0 || !LLUUID::validate(folder.substr(5))) return false;
    const std::string stack = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "") + folder + gDirUtilp->getDirDelimiter() + STACK_FILE;
    return file_time(stack) != 0;
}

std::string WolfCrashReport::runFatalMessage(const std::string& folder)
{
    if (folder.size() != 41 || folder.compare(0, 5, "dump-") != 0 || !LLUUID::validate(folder.substr(5))) return std::string();
    const std::string path = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "") + folder + gDirUtilp->getDirDelimiter() + "static_debug_info.log";
    std::string raw;
    if (!read_file(path, 1024 * 1024, raw)) return std::string();
    LLSD info;
    std::istringstream in(raw);
    if (LLSDSerialize::fromXML(info, in, false) <= 0 || !info.isMap() || !info.has("FatalMessage")) return std::string();
    return one_line(info["FatalMessage"].asString(), 500);
}

time_t WolfCrashReport::newestCrashOfThisBuild(S32 revision, time_t after)
{
    // The folders checkDriverCrash looks at (sent or not), as it finds them.
    const std::string logdir = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "");
    const std::string sep = gDirUtilp->getDirDelimiter();
    const std::string this_run = gDirUtilp->dumpDirExists() ? gDirUtilp->getBaseFileName(gDirUtilp->getDumpDir()) : std::string();
    const time_t now = time(nullptr);
    const time_t program_time = file_time(gDirUtilp->getExecutablePathAndName());
    const std::string mine = std::to_string(revision);   // llappviewer.cpp wolf_write_client_info: BuildVersion = std::to_string(getBuild())
    std::vector<std::string> names;
    {
        LLDirIterator it(logdir, "dump-*");
        std::string name;
        while (it.next(name)) names.push_back(name);
    }
    time_t newest = 0;
    for (const std::string& name : names)
    {
        if (name == this_run || name.size() != 41 || name.compare(0, 5, "dump-") != 0 || !LLUUID::validate(name.substr(5))) continue;
        const std::string dir = logdir + name;
        const time_t when = file_time(dir + sep + STACK_FILE);
        if (when == 0 || when <= after || when <= newest || now - when > KEEP_FOLDER_AGE) continue;
        std::string build;
        std::string raw;
        if (read_file(dir + sep + "static_debug_info.log", 1024 * 1024, raw))
        {
            LLSD info;
            std::istringstream in(raw);
            if (LLSDSerialize::fromXML(info, in, false) > 0 && info.isMap() && info.has("ClientInfo"))
            {
                build = info["ClientInfo"]["BuildVersion"].asString();
            }
        }
        if (build.empty() ? (program_time != 0 && when > program_time) : build == mine) newest = when;
    }
    return newest;
}

void WolfCrashReport::checkDriverCrash()
{
    static bool done = false;
    if (done) return;
    done = true;

    LLAppViewer* app = LLAppViewer::instance();
    if (!app || app->isSecondInstance()) return;   // as sendPendingOnce: the first instance deals with the folders

    // The crash folders find_crashes looks at, sent or not (343-406 had all been sent), from after the last check and
    // no older than the 30 days a folder is kept.
    const std::string logdir = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, "");
    const std::string sep = gDirUtilp->getDirDelimiter();
    const std::string this_run = gDirUtilp->dumpDirExists() ? gDirUtilp->getBaseFileName(gDirUtilp->getDumpDir()) : std::string();
    const time_t now = time(nullptr);
    const time_t checked = static_cast<time_t>(gSavedSettings.getU32(NV_CHECKED));
    std::vector<std::string> names;
    {
        LLDirIterator it(logdir, "dump-*");
        std::string name;
        while (it.next(name)) names.push_back(name);
    }
    std::string found;
    for (const std::string& name : names)
    {
        if (name == this_run || name.size() != 41 || name.compare(0, 5, "dump-") != 0 || !LLUUID::validate(name.substr(5))) continue;
        const std::string stack = logdir + name + sep + STACK_FILE;
        const time_t when = file_time(stack);
        if (when == 0 || when <= checked || now - when > KEEP_FOLDER_AGE) continue;
        std::string text;
        if (read_file(stack, MAX_STACK_BYTES, text) && driver_thread_crash(text))
        {
            found = name;
        }
    }
    gSavedSettings.setU32(NV_CHECKED, static_cast<U32>(now));

    if (!found.empty())
    {
        if (gSavedSettings.getBOOL(NV_THREADED))
        {
            gSavedSettings.setBOOL(NV_THREADED, false);
            sNvidiaNotice = true;
            LL_WARNS("WolfCrashReport") << "An earlier run crashed on the NVIDIA OpenGL driver's own thread (" << found
                                        << "): NVIDIA Threaded Optimisation is now off from the next start" << LL_ENDL;
        }
        else
        {
            LL_INFOS("WolfCrashReport") << "An earlier run crashed on the NVIDIA OpenGL driver's own thread (" << found
                                        << "); NVIDIA Threaded Optimisation was already off" << LL_ENDL;
        }
    }
    LL_INFOS("WolfCrashReport") << "NVIDIA Threaded Optimisation: " << (gSavedSettings.getBOOL(NV_THREADED) ? "on" : "off") << LL_ENDL;

    // Linux: the launcher reads the flag before the next start, so it follows the setting at once, not one run late.
    sync_linux_flag();
    if (LLControlVariable* control = gSavedSettings.getControl(NV_THREADED))
    {
        control->getSignal()->connect([](LLControlVariable*, const LLSD&, const LLSD&) { sync_linux_flag(); });
    }
}

void WolfCrashReport::showDriverNoticeOnce()
{
    static bool done = false;
    if (done || !sNvidiaNotice) return;
    done = true;
    LLNotificationsUtil::add("WolfNvidiaThreadedOff", LLSD(), LLSD(), [](const LLSD& notification, const LLSD& response)
    {
        // Option 1: "Turn it back on" (notifications.xml WolfNvidiaThreadedOff, okcancelbuttons index 1)
        if (LLNotificationsUtil::getSelectedOption(notification, response) == 1)
        {
            gSavedSettings.setBOOL(NV_THREADED, true);
        }
    });
}
