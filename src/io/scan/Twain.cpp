#include "Scanner.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <objbase.h>
#include <windows.h>

namespace wp::scan {
namespace {
    // Windows TWAIN ABI, twain.h 2-byte packing. Use the 1.9 application
    // protocol with the installed DSM and native Windows global-memory DIBs.
    using Word = std::uint16_t;
    using Long = std::uint32_t;
#pragma pack(push, 2)
    struct Version {
        Word major, minor, language, country;
        char info[34];
    };
    struct Identity {
        Long id;
        Version version;
        Word major, minor;
        Long groups;
        char manufacturer[34], family[34], name[34];
    };
    struct Capability {
        Word cap, type;
        HGLOBAL handle;
    };
    struct One {
        Word type;
        Long item;
    };
    struct Event {
        MSG *message;
        Word code;
    };
    struct Ui {
        Word show, modal;
        HWND parent;
    };
    struct Pending {
        Word count;
        Long endJob;
    };
    struct Condition {
        Word code, data;
    };
#pragma pack(pop)
    static_assert(sizeof(Identity) == 156 && sizeof(One) == 6 && sizeof(Pending) == 6);
    static_assert(sizeof(Capability) == 4 + sizeof(void *) && sizeof(Event) == 2 + sizeof(void *));
    using Entry = Word(WINAPI *)(Identity *, Identity *, Long, Word, Word, void *);
    constexpr Long control = 1, image = 2;
    constexpr Word capability = 1, event = 2, identity = 3, parent = 4, pending = 5, status = 8,
                   userInterface = 9, nativeTransfer = 0x104;
    constexpr Word get = 1, first = 4, next = 5, set = 6, reset = 7, ready = 0x101,
                   closeRequest = 0x102, closeOk = 0x103, openManager = 0x301, closeManager = 0x302,
                   openSource = 0x401, closeSource = 0x402, disable = 0x501, enable = 0x502,
                   process = 0x601, endTransfer = 0x701;
    constexpr Word success = 0, failure = 1, checkStatus = 2, cancelled = 3, dsEvent = 4,
                   notDsEvent = 5, done = 6, endOfList = 7;
    constexpr Word xferCount = 1, xferMechanism = 0x103, feederEnabled = 0x1002, autoFeed = 0x1007;
    constexpr Word oneValue = 5, int16Type = 1, uint16Type = 4, boolType = 6, noMedia = 29;

    std::string field(const char (&text)[34])
    {
        return { text, std::find(text, text + 34, '\0') };
    }
    Device device(const Identity &ds)
    {
        auto name = field(ds.name);
        auto maker = field(ds.manufacturer);
        return { maker + '\0' + field(ds.family) + '\0' + name, name + " (" + maker + ")" };
    }

    struct Memory {
        HGLOBAL handle = nullptr;
        void *data = nullptr;
        ~Memory()
        {
            if (data)
                GlobalUnlock(handle);
            if (handle)
                GlobalFree(handle);
        }
    };

    // Each operation owns its DSM, source and message window on one worker
    // thread. Unwind the protocol states in reverse on every early exit.
    class Session {
        const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        HMODULE library = nullptr;
        HWND window = nullptr;
        Entry call = nullptr;
        Identity app { 0, { 1, 0, 13, 1, "WiderPro" }, 1, 9, control | image, "qsynk", "Animation",
            "WiderPro" };
        Identity ds { };
        Ui ui { };
        bool manager = false, opened = false, enabled = false, transferring = false;
        Word command(Word dat, Word msg, void *info)
        {
            return call(&app, &ds, control, dat, msg, info);
        }
        Result error(Status reason)
        {
            Condition info { };
            call(&app, opened ? &ds : nullptr, control, status, get, &info);
            return { reason, info.code };
        }
        bool configure(Word cap, Word type, Long value)
        {
            Memory valueBlock;
            valueBlock.handle = GlobalAlloc(GHND, sizeof(One));
            if (!valueBlock.handle)
                return false;
            valueBlock.data = GlobalLock(valueBlock.handle);
            if (!valueBlock.data)
                return false;
            *static_cast<One *>(valueBlock.data) = { type, value };
            GlobalUnlock(valueBlock.handle);
            valueBlock.data = nullptr;
            Capability c { cap, oneValue, valueBlock.handle };
            return command(capability, set, &c) == success;
        }
        Result waitReady(const std::atomic_bool &cancel)
        {
            const auto started = GetTickCount64();
            while (!cancel.load()) {
                if (GetTickCount64() - started > 120000)
                    return { Status::Timeout };
                MSG msg { };
                if (!PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    MsgWaitForMultipleObjectsEx(0, nullptr, 50, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                    continue;
                }
                if (msg.message == WM_QUIT)
                    return { Status::Cancelled };
                Event e { &msg, 0 };
                auto rc = command(event, process, &e);
                if (rc != dsEvent && rc != notDsEvent)
                    return error(Status::Transfer);
                if (e.code == ready) {
                    transferring = true;
                    return { };
                }
                if (e.code == closeRequest || e.code == closeOk)
                    return { Status::Cancelled };
                if (rc == notDsEvent) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            }
            return { Status::Cancelled };
        }

    public:
        ~Session()
        {
            Pending left { };
            if (transferring)
                command(pending, reset, &left);
            if (enabled)
                command(userInterface, disable, &ui);
            if (opened)
                call(&app, nullptr, control, identity, closeSource, &ds);
            if (manager)
                call(&app, nullptr, control, parent, closeManager, &window);
            if (window)
                DestroyWindow(window);
            if (library)
                FreeLibrary(library);
            if (SUCCEEDED(apartment))
                CoUninitialize();
        }
        Result enumerate(std::vector<Device> &out, const std::atomic_bool &cancel,
            const std::string *selected = nullptr)
        {
            out.clear();
            if (cancel.load())
                return { Status::Cancelled };
            if (FAILED(apartment))
                return { Status::Manager };
            library = LoadLibraryExW(L"TWAINDSM.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!library)
                return { Status::Unavailable };
            const auto symbol = GetProcAddress(library, "DSM_Entry");
            static_assert(sizeof(symbol) == sizeof(call));
            std::memcpy(&call, &symbol, sizeof(call));
            if (!call)
                return { Status::Unavailable };
            window = CreateWindowExW(0, L"STATIC", L"WiderPro TWAIN", WS_POPUP, 0, 0, 1, 1, nullptr,
                nullptr, GetModuleHandleW(nullptr), nullptr);
            if (!window || call(&app, nullptr, control, parent, openManager, &window) != success)
                return { Status::Manager };
            manager = true;
            Word msg = first;
            int matches = 0;
            Identity candidate { };
            while (!cancel.load()) {
                auto rc = call(&app, nullptr, control, identity, msg, &candidate);
                if (rc == endOfList)
                    break;
                if (rc != success || out.size() >= 256)
                    return error(Status::Manager);
                out.push_back(device(candidate));
                if (selected && out.back().id == *selected) {
                    ds = candidate;
                    ++matches;
                }
                msg = next;
            }
            if (cancel.load())
                return { Status::Cancelled };
            if (selected && matches != 1)
                return { Status::Source };
            return { };
        }
        Result acquire(
            bool feeder, int limit, const Receive &receive, const std::atomic_bool &cancel)
        {
            if (call(&app, nullptr, control, identity, openSource, &ds) != success)
                return error(Status::Source);
            opened = true;
            if (!configure(xferMechanism, uint16Type, 0))
                return error(Status::Transfer);
            if (!configure(feederEnabled, boolType, feeder ? 1 : 0) && feeder)
                return error(Status::Feeder);
            if (feeder)
                configure(autoFeed, boolType, 1);
            // The application cap is enforced even if the driver accepts only
            // its default transfer count.
            configure(xferCount, int16Type, static_cast<Long>(limit));
            if (cancel.load())
                return { Status::Cancelled };
            ui = { 0, 0, window };
            auto rc = command(userInterface, enable, &ui);
            if (rc == cancelled)
                return { Status::Cancelled };
            if (rc != success && rc != checkStatus)
                return error(Status::Source);
            enabled = true;
            auto result = waitReady(cancel);
            if (result.status != Status::Ok)
                return result;
            for (int i = 0; i < limit; ++i) {
                if (cancel.load())
                    return { Status::Cancelled };
                Memory page;
                rc = call(&app, &ds, image, nativeTransfer, get, &page.handle);
                if (rc != done && rc != cancelled) {
                    auto problem = error(Status::Transfer);
                    if (rc == failure && i > 0 && problem.condition == noMedia)
                        return { };
                    return problem;
                }
                Pending left { };
                if (command(pending, endTransfer, &left) != success)
                    return error(Status::Transfer);
                transferring = left.count != 0;
                if (rc == cancelled || cancel.load())
                    return { Status::Cancelled };
                if (!page.handle || !(page.data = GlobalLock(page.handle)))
                    return { Status::Transfer };
                if (!receive(
                        static_cast<const unsigned char *>(page.data), GlobalSize(page.handle)))
                    return { Status::Rejected };
                if (!transferring)
                    break;
            }
            return cancel.load() ? Result { Status::Cancelled } : Result { };
        }
    };
}
Result Twain::devices(std::vector<Device> &out, const std::atomic_bool &cancel)
{
    Session session;
    return session.enumerate(out, cancel);
}
Result Twain::scan(const std::string &id, bool feeder, int limit, const Receive &receive,
    const std::atomic_bool &cancel)
{
    if (limit < 1 || limit > 100 || (!feeder && limit != 1))
        return { Status::Rejected };
    Session session;
    std::vector<Device> sources;
    auto result = session.enumerate(sources, cancel, &id);
    if (result.status != Status::Ok)
        return result;
    return session.acquire(feeder, limit, receive, cancel);
}
}
#else
namespace wp::scan {
Result Twain::devices(std::vector<Device> &out, const std::atomic_bool &)
{
    out.clear();
    return { Status::Unavailable };
}
Result Twain::scan(const std::string &, bool, int, const Receive &, const std::atomic_bool &)
{
    return { Status::Unavailable };
}
}
#endif
