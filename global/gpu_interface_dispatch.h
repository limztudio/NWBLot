// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "array.h"
#include "atomic.h"
#include "refcount_ptr.h"
#include "span.h"
#include "sync.h"
#include "type.h"

#include <new>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuInterfaceState final{
public:
    GpuInterfaceState(const Span<const u8> bytes, const u32 byteOffset)noexcept
        : m_input(bytes)
        , m_byteOffset(byteOffset)
    {}
    GpuInterfaceState(const Span<u8> bytes, const u32 byteOffset)noexcept
        : m_input(bytes)
        , m_output(bytes)
        , m_byteOffset(byteOffset)
        , m_writeBack(true)
    {}


public:
    template<typename ConcreteT, typename CallbackT>
    [[nodiscard]] b8 invoke(CallbackT& callback)const{
        ConcreteT instance{};
        if(!ConcreteT::UnpackInterfaceState(m_input, m_byteOffset, instance))
            return false;
        callback(instance);
        return !m_writeBack || instance.packInterfaceState(m_output, m_byteOffset);
    }


private:
    Span<const u8> m_input;
    Span<u8> m_output{};
    u32 m_byteOffset;
    b8 m_writeBack = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename InterfaceT>
class GpuCpuInterfaceDispatchRegistry final{
private:
    using StatefulCallback = void(*)(void*, InterfaceT&);
    using StatefulInvokeFn = b8(*)(const GpuInterfaceState&, void*, StatefulCallback);


private:
    struct SlotRecord : RefCounter<NoCopy>{
        const u32 id;
        const InterfaceT* instance;
        const StatefulInvokeFn statefulInvoke;
        RefCountPtr<SlotRecord> next;

        SlotRecord(const u32 dispatchId, const InterfaceT* const value, const StatefulInvokeFn invoke)noexcept
            : id(dispatchId)
            , instance(value)
            , statefulInvoke(invoke)
        {}
        virtual ~SlotRecord()noexcept = default;
    };

    template<typename ConcreteT>
    struct ValueRecord final : SlotRecord{
        ConcreteT value;

        ValueRecord(const u32 dispatchId, const ConcreteT& source)noexcept(IsNothrowConstructible_V<ConcreteT, const ConcreteT&>)
            : SlotRecord(dispatchId, nullptr, StatefulInvoker<ConcreteT>())
            , value(source)
        {
            this->instance = &value;
        }
    };


private:
    using SlotPtr = RefCountPtr<SlotRecord>;


private:
    struct Buckets final{
        Array<SlotPtr, 256u> heads{};

        ~Buckets()noexcept{
            for(SlotPtr& head : heads){
                while(head.valid()){
                    SlotPtr entry = Move(head);
                    head = Move(entry.deref().next);
                }
            }
        }

        [[nodiscard]] SlotPtr& find(const u32 dispatchId)noexcept{
            SlotPtr* link = &heads[dispatchId % heads.size()];
            while(link->valid() && link->deref().id != dispatchId)
                link = &link->deref().next;
            return *link;
        }
    };

    struct Storage final{
        Futex mutex;
        Buckets slots;
        Atomic<u64> count{ 0u };
    };


public:
    class SlotHandle final{
        friend class GpuCpuInterfaceDispatchRegistry;


    private:
        SlotHandle()noexcept = default;
        explicit SlotHandle(const SlotPtr& record)noexcept
            : m_record(record)
        {}


    public:
        [[nodiscard]] const InterfaceT* instance()const noexcept{
            return m_record.valid() ? m_record.deref().instance : nullptr;
        }


    private:
        SlotPtr m_record;
    };


private:
    template<typename ConcreteT>
    [[nodiscard]] static constexpr StatefulInvokeFn StatefulInvoker()noexcept{
        if constexpr(IsDefaultConstructible_V<ConcreteT> && requires{ ConcreteT::s_InterfaceStateByteSize; }){
            return [](const GpuInterfaceState& state, void* const context, const StatefulCallback callback){
                auto invoke = [&](InterfaceT& instance){ callback(context, instance); };
                return state.invoke<ConcreteT>(invoke);
            };
        }
        return nullptr;
    }

    [[nodiscard]] static Storage& GetStorage()noexcept{
        static Storage s_Storage;
        return s_Storage;
    }

    static void Replace(const u32 dispatchId, SlotPtr replacement)noexcept{
        Storage& storage = GetStorage();
        UniqueLock<Futex> lock(storage.mutex);
        SlotPtr& link = storage.slots.find(dispatchId);
        if(link.valid()){
            if(replacement.valid()){
                replacement.deref().next = Move(link.deref().next);
            }
            else{
                storage.count.fetch_sub(1u, MemoryOrder::release);
                replacement = Move(link.deref().next);
            }
        }
        else if(replacement.valid()){
            storage.count.fetch_add(1u, MemoryOrder::release);
        }
        link.swap(replacement);
    }


public:
    template<typename ConcreteT>
    static b8 RegisterStatic(const u32 dispatchId)noexcept(IsNothrowConstructible_V<ConcreteT>){
        static const ConcreteT s_Instance{};
        SlotPtr record(new (std::nothrow) SlotRecord(dispatchId, &s_Instance, StatefulInvoker<ConcreteT>()), s_AdoptRef);
        if(!record.valid())
            return false;
        Replace(dispatchId, Move(record));
        return true;
    }

    template<typename ConcreteT>
    static b8 RegisterValue(const u32 dispatchId, const ConcreteT& value)noexcept(IsNothrowConstructible_V<ConcreteT, const ConcreteT&>){
        SlotPtr record(new (std::nothrow) ValueRecord<ConcreteT>(dispatchId, value), s_AdoptRef);
        if(!record.valid())
            return false;
        Replace(dispatchId, Move(record));
        return true;
    }

    static void Unregister(const u32 dispatchId)noexcept{
        Replace(dispatchId, {});
    }

    static void Clear()noexcept{
        Storage& storage = GetStorage();
        Buckets removed;
        UniqueLock<Futex> lock(storage.mutex);
        removed.heads.swap(storage.slots.heads);
        storage.count.store(0u, MemoryOrder::release);
    }

    [[nodiscard]] static SlotHandle Acquire(const u32 dispatchId)noexcept{
        Storage& storage = GetStorage();
        if(!storage.count.load(MemoryOrder::acquire))
            return {};
        UniqueLock<Futex> lock(storage.mutex);
        return SlotHandle(storage.slots.find(dispatchId));
    }

    template<typename CallbackT>
    [[nodiscard]] static b8 InvokeStateful(const u32 dispatchId, const GpuInterfaceState& state, CallbackT& callback){
        const SlotHandle slot = Acquire(dispatchId);
        const SlotRecord* const record = slot.m_record.get();
        if(!record || !record->statefulInvoke)
            return false;
        return record->statefulInvoke(state, &callback, [](void* const context, InterfaceT& instance){
            (*static_cast<CallbackT*>(context))(instance);
        });
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

