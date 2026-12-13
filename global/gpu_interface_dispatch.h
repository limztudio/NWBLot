// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "array.h"
#include "atomic.h"
#include "span.h"
#include "sync.h"
#include "type.h"

#include <new>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename InterfaceT>
class GpuCpuInterfaceDispatchRegistry final{
public:
    using StatefulInvokeFn = b8(*)(
        Span<const u8> stateRo,
        Span<u8> stateRw,
        u32 byteOffset,
        b8 writeBack,
        void* callbackCtx,
        void(*callback)(void* ctx, InterfaceT& inst)noexcept
    )noexcept;


private:
    static constexpr u32 s_DenseCapacity = 256u;

    struct SlotRecord final{
        u32 id = 0u;
        const InterfaceT* instance = nullptr;
        StatefulInvokeFn statefulInvoke = nullptr;
        void* ownedPtr = nullptr;
        void (*destroy)(void*)noexcept = nullptr;
        Atomic<u32> refCount{ 1u };
        SlotRecord* nextRetired = nullptr;
    };

    struct Storage final{
        Array<Atomic<SlotRecord*>, s_DenseCapacity> dense{};
        Futex mutex;
        SlotRecord** sparseEntries = nullptr;
        u32 sparseSize = 0u;
        u32 sparseCapacity = 0u;
        SlotRecord* retiredHead = nullptr;
        Atomic<u32> activeReaders{ 0u };

        ~Storage()noexcept{
            for(u32 i = 0u; i < s_DenseCapacity; ++i){
                SlotRecord* const r = dense[i].exchange(nullptr, MemoryOrder::acq_rel);
                if(r)
                    DestroyRecord(r);
            }
            for(u32 i = 0u; i < sparseSize; ++i){
                if(sparseEntries[i])
                    DestroyRecord(sparseEntries[i]);
            }
            ::operator delete[](sparseEntries, std::nothrow);
            while(retiredHead){
                SlotRecord* const next = retiredHead->nextRetired;
                DestroyRecord(retiredHead);
                retiredHead = next;
            }
        }
    };

    static void DestroyRecord(SlotRecord* const r)noexcept{
        if(!r)
            return;
        if(r->ownedPtr && r->destroy)
            r->destroy(r->ownedPtr);
        delete r;
    }

    static void ReleaseOrRetireLocked(Storage& storage, SlotRecord* const r)noexcept{
        if(!r)
            return;
        if(r->refCount.fetch_sub(1u, MemoryOrder::acq_rel) == 1u){
            if(storage.activeReaders.load(MemoryOrder::acquire) == 0u){
                DestroyRecord(r);
                return;
            }
            r->refCount.store(0u, MemoryOrder::release);
            r->nextRetired = storage.retiredHead;
            storage.retiredHead = r;
        }
    }

    static void ReclaimRetiredLocked(Storage& storage)noexcept{
        if(storage.activeReaders.load(MemoryOrder::acquire) != 0u)
            return;
        SlotRecord* prev = nullptr;
        SlotRecord* cur = storage.retiredHead;
        while(cur){
            SlotRecord* const next = cur->nextRetired;
            if(cur->refCount.load(MemoryOrder::acquire) == 0u){
                if(prev)
                    prev->nextRetired = next;
                else
                    storage.retiredHead = next;
                DestroyRecord(cur);
            }
            else{
                prev = cur;
            }
            cur = next;
        }
    }


    [[nodiscard]] static Storage& GetStorage()noexcept{
        static Storage s_Storage;
        return s_Storage;
    }

    [[nodiscard]] static u32 FindSparseIndex(const Storage& storage, const u32 dispatchId)noexcept{
        for(u32 i = 0u; i < storage.sparseSize; ++i){
            if(storage.sparseEntries[i] && storage.sparseEntries[i]->id == dispatchId)
                return i;
        }
        return storage.sparseSize;
    }

    template<typename ConcreteT>
    static b8 InvokeStatefulImpl(
        const Span<const u8> stateRo,
        const Span<u8> stateRw,
        const u32 byteOffset,
        const b8 writeBack,
        void* const callbackCtx,
        void(* const callback)(void* ctx, InterfaceT& inst)noexcept
    )noexcept{
        ConcreteT inst{};
        if constexpr(requires{ ConcreteT::UnpackInterfaceState(stateRo, byteOffset, inst); }){
            if(!ConcreteT::UnpackInterfaceState(stateRo, byteOffset, inst))
                return false;
        }
        else{
            (void)stateRo;
            (void)byteOffset;
        }
        if(callback)
            callback(callbackCtx, inst);
        if(writeBack){
            if constexpr(requires{ inst.packInterfaceState(stateRw, byteOffset); }){
                if(!inst.packInterfaceState(stateRw, byteOffset))
                    return false;
            }
            else{
                (void)stateRw;
            }
        }
        else{
            (void)stateRw;
        }
        return true;
    }

    static b8 RegisterRecordImpl(
        const u32 dispatchId,
        const InterfaceT* const instance,
        const StatefulInvokeFn statefulInvoke,
        void* const ownedPtr,
        void (* const destroyFn)(void*)noexcept
    )noexcept{
        SlotRecord* const rec = new (std::nothrow) SlotRecord{
            dispatchId,
            instance,
            statefulInvoke,
            ownedPtr,
            destroyFn,
            Atomic<u32>{ 1u },
            nullptr
        };
        if(!rec)
            return false;
        Storage& storage = GetStorage();
        UniqueLock<Futex> lock(storage.mutex);
        ReclaimRetiredLocked(storage);
        if(dispatchId < s_DenseCapacity){
            SlotRecord* const oldRec = storage.dense[dispatchId].exchange(rec, MemoryOrder::acq_rel);
            ReleaseOrRetireLocked(storage, oldRec);
            return true;
        }
        const u32 existing = FindSparseIndex(storage, dispatchId);
        if(existing < storage.sparseSize){
            SlotRecord* const oldRec = storage.sparseEntries[existing];
            storage.sparseEntries[existing] = rec;
            ReleaseOrRetireLocked(storage, oldRec);
            return true;
        }
        if(storage.sparseSize == storage.sparseCapacity){
            const u32 nextCap = storage.sparseCapacity == 0u ? 16u : storage.sparseCapacity * 2u;
            SlotRecord** const nextEntries = static_cast<SlotRecord**>(::operator new[](static_cast<usize>(nextCap) * sizeof(SlotRecord*), std::nothrow));
            if(!nextEntries){
                delete rec;
                return false;
            }
            for(u32 i = 0u; i < storage.sparseSize; ++i)
                nextEntries[i] = storage.sparseEntries[i];
            ::operator delete[](storage.sparseEntries, std::nothrow);
            storage.sparseEntries = nextEntries;
            storage.sparseCapacity = nextCap;
        }
        storage.sparseEntries[storage.sparseSize++] = rec;
        return true;
    }


public:
    class ReadGuard final{
    public:
        ReadGuard()noexcept{
            GetStorage().activeReaders.fetch_add(1u, MemoryOrder::acq_rel);
        }
        ~ReadGuard()noexcept{
            GetStorage().activeReaders.fetch_sub(1u, MemoryOrder::acq_rel);
        }
        ReadGuard(const ReadGuard&) = delete;
        ReadGuard& operator=(const ReadGuard&) = delete;
    };

    class SlotHandle final{
    public:
        SlotHandle()noexcept = default;
        explicit SlotHandle(SlotRecord* const inRecord)noexcept
            : m_record(inRecord)
        {}
        SlotHandle(const SlotHandle&) = delete;
        SlotHandle& operator=(const SlotHandle&) = delete;
        SlotHandle(SlotHandle&& other)noexcept
            : m_record(other.m_record)
        {
            other.m_record = nullptr;
        }
        SlotHandle& operator=(SlotHandle&& other)noexcept{
            if(this != &other){
                reset();
                m_record = other.m_record;
                other.m_record = nullptr;
            }
            return *this;
        }
        ~SlotHandle()noexcept{ reset(); }

        void reset()noexcept{
            if(m_record){
                if(m_record->refCount.fetch_sub(1u, MemoryOrder::acq_rel) == 1u)
                    DestroyRecord(m_record);
                m_record = nullptr;
            }
        }

        [[nodiscard]] explicit operator bool()const noexcept{ return m_record != nullptr && m_record->instance != nullptr; }
        [[nodiscard]] const InterfaceT* instance()const noexcept{ return m_record ? m_record->instance : nullptr; }
        [[nodiscard]] const InterfaceT* operator->()const noexcept{ return instance(); }
        [[nodiscard]] StatefulInvokeFn statefulInvoke()const noexcept{ return m_record ? m_record->statefulInvoke : nullptr; }

    private:
        SlotRecord* m_record = nullptr;
    };

    static b8 Register(const u32 dispatchId, const InterfaceT* const instance, const StatefulInvokeFn statefulInvoke = nullptr)noexcept{
        return RegisterRecordImpl(dispatchId, instance, statefulInvoke, nullptr, nullptr);
    }

    template<typename ConcreteT>
    static b8 RegisterStatic(const u32 dispatchId)noexcept{
        static const ConcreteT s_Instance{};
        return Register(dispatchId, &s_Instance, &InvokeStatefulImpl<ConcreteT>);
    }

    template<typename ConcreteT>
    static b8 RegisterValue(const u32 dispatchId, const ConcreteT& value)noexcept{
        ConcreteT* const copy = new (std::nothrow) ConcreteT(value);
        if(!copy)
            return false;
        const b8 ok = RegisterRecordImpl(
            dispatchId,
            copy,
            &InvokeStatefulImpl<ConcreteT>,
            static_cast<void*>(copy),
            [](void* const p)noexcept{ delete static_cast<ConcreteT*>(p); }
        );
        if(!ok)
            delete copy;
        return ok;
    }

    static void Unregister(const u32 dispatchId)noexcept{
        Storage& storage = GetStorage();
        UniqueLock<Futex> lock(storage.mutex);
        ReclaimRetiredLocked(storage);
        if(dispatchId < s_DenseCapacity){
            SlotRecord* const oldRec = storage.dense[dispatchId].exchange(nullptr, MemoryOrder::acq_rel);
            ReleaseOrRetireLocked(storage, oldRec);
            return;
        }
        const u32 existing = FindSparseIndex(storage, dispatchId);
        if(existing < storage.sparseSize){
            SlotRecord* const oldRec = storage.sparseEntries[existing];
            storage.sparseEntries[existing] = storage.sparseEntries[--storage.sparseSize];
            ReleaseOrRetireLocked(storage, oldRec);
        }
    }

    static void Clear()noexcept{
        Storage& storage = GetStorage();
        UniqueLock<Futex> lock(storage.mutex);
        for(u32 i = 0u; i < s_DenseCapacity; ++i){
            SlotRecord* const oldRec = storage.dense[i].exchange(nullptr, MemoryOrder::acq_rel);
            ReleaseOrRetireLocked(storage, oldRec);
        }
        for(u32 i = 0u; i < storage.sparseSize; ++i){
            ReleaseOrRetireLocked(storage, storage.sparseEntries[i]);
            storage.sparseEntries[i] = nullptr;
        }
        storage.sparseSize = 0u;
        ReclaimRetiredLocked(storage);
    }

    [[nodiscard]] static SlotHandle Acquire(const u32 dispatchId)noexcept{
        Storage& storage = GetStorage();
        if(dispatchId < s_DenseCapacity){
            ReadGuard guard;
            SlotRecord* const rec = storage.dense[dispatchId].load(MemoryOrder::acquire);
            if(rec){
                u32 expected = rec->refCount.load(MemoryOrder::acquire);
                while(expected > 0u){
                    if(rec->refCount.compare_exchange_weak(expected, expected + 1u, MemoryOrder::acq_rel, MemoryOrder::acquire))
                        return SlotHandle(rec);
                }
            }
        }
        UniqueLock<Futex> lock(storage.mutex);
        SlotRecord* rec = nullptr;
        if(dispatchId < s_DenseCapacity){
            rec = storage.dense[dispatchId].load(MemoryOrder::acquire);
        }
        else{
            const u32 existing = FindSparseIndex(storage, dispatchId);
            rec = (existing < storage.sparseSize) ? storage.sparseEntries[existing] : nullptr;
        }
        if(rec)
            rec->refCount.fetch_add(1u, MemoryOrder::acq_rel);
        return SlotHandle(rec);
    }

};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

