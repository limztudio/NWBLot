// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "array.h"
#include "atomic.h"
#include "sync.h"
#include "type.h"

#include <new>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename InterfaceT>
class GpuCpuInterfaceDispatchRegistry final{
private:
    static constexpr u32 s_DenseCapacity = 256u;

    struct SparseEntry final{
        u32 id = 0u;
        const InterfaceT* instance = nullptr;
    };

    struct Storage final{
        Array<Atomic<const InterfaceT*>, s_DenseCapacity> dense{};
        Atomic<u32> sparseCount{ 0u };
        Futex sparseMutex;
        SparseEntry* sparseEntries = nullptr;
        u32 sparseSize = 0u;
        u32 sparseCapacity = 0u;

        ~Storage()noexcept{
            ::operator delete[](sparseEntries, std::nothrow);
        }
    };


    [[nodiscard]] static Storage& GetStorage()noexcept{
        static Storage s_Storage;
        return s_Storage;
    }

    [[nodiscard]] static u32 FindSparseIndex(const Storage& storage, const u32 dispatchId)noexcept{
        for(u32 i = 0u; i < storage.sparseSize; ++i){
            if(storage.sparseEntries[i].id == dispatchId)
                return i;
        }
        return storage.sparseSize;
    }


public:
    static void Register(const u32 dispatchId, const InterfaceT* const instance)noexcept{
        Storage& storage = GetStorage();
        if(dispatchId < s_DenseCapacity){
            storage.dense[dispatchId].store(instance, MemoryOrder::release);
            return;
        }
        UniqueLock<Futex> lock(storage.sparseMutex);
        const u32 existing = FindSparseIndex(storage, dispatchId);
        if(existing < storage.sparseSize){
            storage.sparseEntries[existing].instance = instance;
            return;
        }
        if(storage.sparseSize == storage.sparseCapacity){
            const u32 nextCap = storage.sparseCapacity == 0u ? 16u : storage.sparseCapacity * 2u;
            SparseEntry* const nextEntries = static_cast<SparseEntry*>(::operator new[](static_cast<usize>(nextCap) * sizeof(SparseEntry), std::nothrow));
            if(!nextEntries)
                return;
            for(u32 i = 0u; i < storage.sparseSize; ++i)
                nextEntries[i] = storage.sparseEntries[i];
            ::operator delete[](storage.sparseEntries, std::nothrow);
            storage.sparseEntries = nextEntries;
            storage.sparseCapacity = nextCap;
        }
        storage.sparseEntries[storage.sparseSize++] = SparseEntry{ dispatchId, instance };
        storage.sparseCount.store(storage.sparseSize, MemoryOrder::release);
    }

    template<typename ConcreteT>
    static void RegisterStatic(const u32 dispatchId)noexcept{
        static const ConcreteT s_Instance{};
        Register(dispatchId, &s_Instance);
    }

    static void Unregister(const u32 dispatchId)noexcept{
        Storage& storage = GetStorage();
        if(dispatchId < s_DenseCapacity){
            storage.dense[dispatchId].store(nullptr, MemoryOrder::release);
            return;
        }
        UniqueLock<Futex> lock(storage.sparseMutex);
        const u32 existing = FindSparseIndex(storage, dispatchId);
        if(existing < storage.sparseSize){
            storage.sparseEntries[existing] = storage.sparseEntries[--storage.sparseSize];
            storage.sparseCount.store(storage.sparseSize, MemoryOrder::release);
        }
    }

    static void Clear()noexcept{
        Storage& storage = GetStorage();
        for(auto& slot : storage.dense)
            slot.store(nullptr, MemoryOrder::release);
        UniqueLock<Futex> lock(storage.sparseMutex);
        storage.sparseSize = 0u;
        storage.sparseCount.store(0u, MemoryOrder::release);
    }

    [[nodiscard]] static const InterfaceT* Find(const u32 dispatchId)noexcept{
        Storage& storage = GetStorage();
        if(dispatchId < s_DenseCapacity)
            return storage.dense[dispatchId].load(MemoryOrder::acquire);
        if(storage.sparseCount.load(MemoryOrder::acquire) == 0u)
            return nullptr;
        UniqueLock<Futex> lock(storage.sparseMutex);
        const u32 existing = FindSparseIndex(storage, dispatchId);
        return existing < storage.sparseSize ? storage.sparseEntries[existing].instance : nullptr;
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
