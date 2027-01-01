// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/dual_resources.h>
#include <global/adhd_dispatch_profile.h>
#include <global/gpu_launch_range.h>
#include <global/overflow.h>
#include <global/simplemath.h>
#include <global/simd/type.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename CmdT, typename T = u8>
concept AdhdStagingContext = requires(const CmdT& cmd, const Span<const T> values, const Span<const u8> bytes){
    { cmd.template findResidentSpan<T>(values) } -> SameAs<GpuSpan<T>>;
    { cmd.template findResidentBuffer<T>(values) } -> SameAs<GpuBuffer<T>>;
    { cmd.findResidentRaw(bytes) } -> SameAs<GpuRawBuffer>;
    { cmd.template hasPendingWriteBack<T>(values) } -> SameAs<b8>;
    { cmd.hasPendingWriteBackRaw(bytes) } -> SameAs<b8>;
};

template<typename CmdT, typename HandleT>
inline void AdhdDiscardWriteBack(CmdT& cmd, const HandleT& handle)noexcept{
    if(handle.valid && !handle.reused)
        cmd.writeBackBatch().discardLastUnrecorded(handle.entryIndex);
}

template<typename T, AdhdStagingContext<RemoveConst_T<T>> CmdT>
[[nodiscard]] inline GpuSpan<RemoveConst_T<T>> AdhdFindResidentSpan(const CmdT& cmd, const Span<const T> values)noexcept{
    return cmd.template findResidentSpan<RemoveConst_T<T>>(values);
}

template<typename T, AdhdStagingContext<RemoveConst_T<T>> CmdT>
[[nodiscard]] inline GpuBuffer<RemoveConst_T<T>> AdhdFindResidentBuffer(const CmdT& cmd, const Span<const T> values)noexcept{
    return cmd.template findResidentBuffer<RemoveConst_T<T>>(values);
}

template<AdhdStagingContext CmdT>
[[nodiscard]] inline GpuRawBuffer AdhdFindResidentRaw(const CmdT& cmd, const Span<const u8> values)noexcept{
    return cmd.findResidentRaw(values);
}

template<typename T, AdhdStagingContext<RemoveConst_T<T>> CmdT>
[[nodiscard]] inline b8 AdhdHasPendingWriteBack(const CmdT& cmd, const Span<const T> values)noexcept{
    return cmd.template hasPendingWriteBack<RemoveConst_T<T>>(values);
}

template<AdhdStagingContext CmdT>
[[nodiscard]] inline b8 AdhdHasPendingWriteBackRaw(const CmdT& cmd, const Span<const u8> values)noexcept{
    return cmd.hasPendingWriteBackRaw(values);
}

template<AdhdStagingContext CmdT>
[[nodiscard]] inline b8 AdhdHasPendingWriteBackSimdFloat4(const CmdT& cmd, const SIMDVectorSingle& vec)noexcept{
    return AdhdHasPendingWriteBackRaw(cmd, Span<const u8>(reinterpret_cast<const u8*>(&vec), sizeof(vec)));
}

template<AdhdStagingContext CmdT>
[[nodiscard]] inline b8 AdhdHasPendingWriteBackSimdDouble4(const CmdT& cmd, const SIMDVectorDouble& vec)noexcept{
    return AdhdHasPendingWriteBackRaw(cmd, Span<const u8>(reinterpret_cast<const u8*>(&vec), sizeof(vec)));
}


namespace GpuSpanDetail{
    template<typename Resource>
    [[nodiscard]] constexpr b8 RequiresCpu(const Resource& resource)noexcept{
        if constexpr(requires{ resource.validGpu(); resource.validCpu(); })
            return !resource.validGpu() && resource.validCpu();
        return false;
    }

    struct LaunchMemoryRange{
        u64 start = 0u;
        u64 size = 0u;

        [[nodiscard]] constexpr b8 overlaps(const LaunchMemoryRange& other)const noexcept{
            if(!size || !other.size)
                return false;
            return start <= other.start ? other.start - start < size : start - other.start < other.size;
        }
    };

    struct LaunchStorage{
        LaunchMemoryRange host{};
        LaunchMemoryRange device{};
        u32 slot = 0xffffffffu;

        template<typename T>
        [[nodiscard]] static LaunchStorage From(const T& resource)noexcept{
            if constexpr(requires{ resource.gpu; resource.cpuSnapshot(); }){
                LaunchStorage storage = From(resource.gpu);
                storage.host = From(resource.cpuSnapshot()).host;
                return storage;
            }
            else if constexpr(requires{ resource.gpu.slot; }){
                LaunchStorage storage = From(resource.gpu);
                if constexpr(requires{ resource.cpu.texels; })
                    storage.host = From(resource.cpu.texels).host;
                return storage;
            }
            else if constexpr(requires{ resource.gpuSrv().slot; }){
                LaunchStorage storage = From(resource.gpuSrv());
                if constexpr(requires{ resource.readCpu().texels; })
                    storage.host = From(resource.readCpu().texels).host;
                return storage;
            }
            else if constexpr(requires{ resource.texels; })
                return From(resource.texels);
            else if constexpr(requires{ resource.gpuSpan(); resource.allocatedCpuStorage(); }){
                LaunchStorage storage = From(resource.gpuSpan());
                storage.host = From(resource.allocatedCpuStorage()).host;
                return storage;
            }
            else if constexpr(requires{ resource.readCpu(); }){
                LaunchStorage storage = From(resource.readCpu());
                if constexpr(requires{ resource.gpuSpan(); })
                    storage.slot = resource.gpuSpan().slot;
                else
                    storage.slot = resource.gpuRaw().slot;
                storage.device = { 0u, storage.host.size };
                return storage;
            }
            else if constexpr(requires{ resource.data(); resource.size(); }){
                return { .host = { reinterpret_cast<u64>(resource.data()), static_cast<u64>(resource.size()) * sizeof(*resource.data()) }, .device = {}, .slot = 0xffffffffu };
            }
            else if constexpr(requires{ resource.byteOffset; resource.byteSize(); })
                return { .host = {}, .device = { resource.byteOffset, resource.byteSize() }, .slot = resource.slot };
            else
                return { .host = {}, .device = { 0u, Limit<u64>::s_Max }, .slot = resource.slot };
        }
        template<typename Command>
        [[nodiscard]] b8 overlaps(const LaunchStorage& other, Command& cmd)const noexcept{
            if(host.overlaps(other.host))
                return true;
            if(slot == 0xffffffffu || other.slot == 0xffffffffu || !device.size || !other.device.size)
                return false;
            if(slot == other.slot)
                return device.overlaps(other.device);
            if constexpr(requires{ cmd.graphics().getDevice().getDescriptorHeap().resourceViewsOverlap(slot, device.start, device.size, other.slot, other.device.start, other.device.size); }){
                return cmd.graphics().getDevice().getDescriptorHeap().resourceViewsOverlap(slot, device.start, device.size, other.slot, other.device.start, other.device.size);
            }
            return false;
        }
    };

    struct LaunchAccess{
        LaunchStorage storage;
        b8 writable;

        template<typename T>
        LaunchAccess(const T& resource, const b8 write)noexcept
            : storage(LaunchStorage::From(resource))
            , writable(write)
        {}
    };
};

template<typename Command = Nullptr>
[[nodiscard]] b8 AdhdLaunchOverlaps(const InitializerList<GpuSpanDetail::LaunchAccess> resources, Command&& cmd = nullptr)noexcept{
    for(auto a = resources.begin(); a != resources.end(); ++a){
        for(auto b = a + 1; b != resources.end(); ++b){
            if((a->writable || b->writable) && a->storage.overlaps(b->storage, cmd))
                return true;
        }
    }
    return false;
}

template<typename A, typename B, typename Command = Nullptr>
[[nodiscard]] b8 AdhdLaunchOverlaps(const A& left, const B& right, Command&& cmd = nullptr)noexcept{
    const auto a = GpuSpanDetail::LaunchStorage::From(left);
    const auto b = GpuSpanDetail::LaunchStorage::From(right);
    return a.overlaps(b, cmd);
}

struct AdhdDispatchCost{
    u64 uploadBytes = 0u;
    u64 readbackBytes = 0u;
    b8 requiresGpu = false;
    b8 requiresCpu = false;
    AdhdDispatchProfile::Limits limits;
    u32 transferBytesPerInvocation = 16u;


    template<typename Command>
    [[nodiscard]] static AdhdDispatchCost For(Command& cmd, const b8 graph){
        AdhdDispatchCost cost;
        if constexpr(requires{ cmd.graphics().adhdDispatchProfile(); }){
            const AdhdDispatchProfile& profile = cmd.graphics().adhdDispatchProfile();
            if(profile.calibrated){
                cost.limits = graph ? profile.graph : profile.direct;
                cost.transferBytesPerInvocation = 2u * sizeof(u32);
            }
        }
        return cost;
    }


private:
    [[nodiscard]] static constexpr u64 AddBytes(const u64 lhs, const u64 rhs)noexcept{
        return rhs > Limit<u64>::s_Max - lhs ? Limit<u64>::s_Max : lhs + rhs;
    }

    template<typename ContainerT>
    [[nodiscard]] static constexpr u64 ByteSize(const ContainerT& values)noexcept{
        return TryMultiply<u64>(static_cast<u64>(values.size()), sizeof(*values.data())).value_or(Limit<u64>::s_Max);
    }

public:
    template<typename ContainerT>
    constexpr AdhdDispatchCost& host(const ContainerT& values, const b8 writable, const b8 overwriteAll)noexcept{
        const u64 bytes = ByteSize(values);
        if(!overwriteAll)
            uploadBytes = AddBytes(uploadBytes, bytes);
        if(writable)
            readbackBytes = AddBytes(readbackBytes, bytes);
        return *this;
    }

    constexpr AdhdDispatchCost& cell(const u64 bytes)noexcept{
        uploadBytes = AddBytes(uploadBytes, bytes);
        readbackBytes = AddBytes(readbackBytes, bytes);
        return *this;
    }

    template<AdhdDualDispatchResource DualT>
    AdhdDispatchCost& dual(const DualT& resource, const b8 overwriteAll)noexcept{
        if(!resource.canRunCpu())
            requiresGpu = true;
        else{
            requiresCpu = requiresCpu || GpuSpanDetail::RequiresCpu(resource);
            if(!overwriteAll)
                uploadBytes = AddBytes(uploadBytes, resource.pendingUploadBytes());
        }
        return *this;
    }

    [[nodiscard]] constexpr b8 shouldRunCpu(const u64 workCount)const noexcept{
        const u64 allowance = AddBytes(uploadBytes, readbackBytes) / transferBytesPerInvocation;
        return !requiresGpu && (requiresCpu || workCount <= Min<u64>(limits.staged, AddBytes(limits.resident, allowance)));
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

