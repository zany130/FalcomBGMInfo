#pragma once

#include <windows.h>
#include <cstring>
#include <map>
#include <mutex>

// Patch a pointer, not the target function's machine code: preserve existing
// overlay detours and only intercept the relevant import/vtable entry.
namespace bgm_graphics {
class PointerHooks {
    std::mutex mutex_;
    std::map<void**, void*> originals_;
public:
    bool install(void** slot, void* replacement) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (originals_.count(slot)) return *slot == replacement;
        if (!*slot || *slot == replacement) return false;
        DWORD oldProtection;
        if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &oldProtection))
            return false;
        void* previous = *slot;
        originals_.emplace(slot, previous);
        bool installed = InterlockedCompareExchangePointer(
            reinterpret_cast<void* volatile*>(slot), replacement, previous) == previous;
        if (!installed) originals_.erase(slot);
        DWORD ignored;
        VirtualProtect(slot, sizeof(*slot), oldProtection, &ignored);
        return installed;
    }
    template<class Fn>
    Fn original(void** slot) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto found = originals_.find(slot);
        return found == originals_.end() ? nullptr : reinterpret_cast<Fn>(found->second);
    }
};

inline void** vtable_slot(void* object, size_t index) {
    return *reinterpret_cast<void***>(object) + index;
}

// The host's PE import table has already been validated/mapped by the loader.
// Do not modify dependency modules or resolve an export behind another mod.
inline void** find_import(HMODULE module, const char* library, const char* function) {
    if (!module) return nullptr;
    auto* base = reinterpret_cast<unsigned char*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
    auto directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!directory.VirtualAddress || !directory.Size) return nullptr;
    auto* entries = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress);
    for (size_t i = 0; i < directory.Size / sizeof(*entries) && entries[i].Name; ++i) {
        auto& entry = entries[i];
        if (_stricmp(reinterpret_cast<const char*>(base + entry.Name), library) ||
            !entry.OriginalFirstThunk || !entry.FirstThunk) continue;
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA*>(base + entry.OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + entry.FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            auto* name = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(name->Name), function) == 0)
                return reinterpret_cast<void**>(&slots->u1.Function);
        }
    }
    return nullptr;
}
}
