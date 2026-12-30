// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <tests/common/gtest_sdk.h>
#include <tests/unit/graphics/resource_test_helpers.h>

#include <core/common/log.h>
#include <core/graphics/runtime/runtime.h>
#include <core/perf/timing.h>
#include <core/task/cpu/scheduler.h>
#include <core/task/gpu/scheduler.h>

#include <global/environment.h>
#include <global/adhd_dispatch_profile.h>
#include <global/scope_exit.h>

#include <adhd_gpu_suite.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::EcsGraphics{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class HeadlessDeviceFixture final : NoCopy{
public:
    HeadlessDeviceFixture() = default;


public:
    [[nodiscard]] b8 initialized()const noexcept{ return m_session.initialized && m_session.device() != nullptr; }
    [[nodiscard]] Core::GraphicsBackend::Device& device()const noexcept{ return *MakeNotNull(m_session.device()); }


private:
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession m_session;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void RecordAdhdAdapterProperties(Core::Alloc::GlobalArena& arena, const Core::AdapterInfo& info, const AStringView prefix, const Core::GraphicsRuntime* const graphics = nullptr){
    const auto record = [&](const AStringView key, const AStringView value){
        if(prefix.empty()){
            RecordTestProperty(key, value);
            return;
        }
        AString<Core::Alloc::GlobalArena> fullKey(prefix, arena);
        fullKey.append(key);
        RecordTestProperty(fullKey, value);
    };
    const auto recordNumber = [&](const AStringView key, const u32 value){
        Array<char, s_UsizeDecimalDigitCount> text{};
        record(key, FormatDecimal(value, text));
    };
    record("adapter_name", info.name);
    record("driver_name", info.driverName);
    recordNumber("vendor_id", info.vendorID);
    recordNumber("device_id", info.deviceID);
    recordNumber("driver_id", info.driverID);
    recordNumber("driver_version", info.driverVersion);
    recordNumber("software", info.isSoftware);
    recordNumber("translation", info.isTranslation);
    AString<Core::Alloc::GlobalArena> uuid(arena);
    AString<Core::Alloc::GlobalArena> luid(arena);
    if(info.hasUUID){
        for(const u8 byte : info.uuid)
            AppendHexByte(byte, uuid);
    }
    if(info.hasLUID){
        for(const u8 byte : info.luid)
            AppendHexByte(byte, luid);
    }
    record("uuid", uuid);
    record("luid", luid);
    if(!graphics)
        return;
    record("suite_sha256", NWB_ADHD_HARDWARE_INPUT_SHA256);
    recordNumber("wave_size", graphics->queryWaveLaneCount());
    recordNumber("shader_int8", graphics->queryFeatureSupport(Core::Feature::ShaderInt8));
    recordNumber("storage_buffer_8bit", graphics->queryFeatureSupport(Core::Feature::StorageBuffer8BitAccess));
    recordNumber("shader_float64", graphics->queryFeatureSupport(Core::Feature::ShaderFloat64));

    const AdhdDispatchProfile& profile = graphics->adhdDispatchProfile();
    if(profile.calibrated){
        AString<Core::Alloc::GlobalArena> encoded("v1:", arena);
        encoded.append(uuid);
        for(const u32 value : { info.driverVersion, profile.direct.resident, profile.direct.staged, profile.graph.resident, profile.graph.staged }){
            encoded.push_back(':');
            AppendUnsignedDecimal(encoded, value);
        }
        RecordTestProperty("active_profile", encoded);
    }
}

[[nodiscard]] inline b8 RecordAdhdAdapterInventory(){
    Core::Alloc::GlobalArena arena(Name("tests/unit/ecs_graphics/adapter_inventory"));
    Core::GraphicsAllocator allocator(arena);
    Core::DeviceCreationParameters params(allocator.getObjectArena());
    params.headlessDevice = true;
    Core::SwapChainRuntimeState swapChainState;
    Core::GraphicsBackend::Backend backend(params, swapChainState, allocator, Core::SharedCpuTaskScheduler());
    ScopeExit cleanup([&]()noexcept{
        if(!backend.destroy())
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("EcsGraphics: Failed to destroy adapter inventory backend"));
    });
    if(!backend.createInstance())
        return false;
    const auto adapters = backend.enumerateAdapters();
    if(!adapters || adapters->empty())
        return false;
    Array<char, s_UsizeDecimalDigitCount> text{};
    RecordTestProperty("adapter_count", FormatDecimal(adapters->size(), text));
    for(usize i = 0u; i < adapters->size(); ++i){
        AString<Core::Alloc::GlobalArena> prefix("adapter_", arena);
        AppendUnsignedDecimal(prefix, i);
        prefix.push_back('_');
        RecordAdhdAdapterProperties(arena, (*adapters)[i], prefix);
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class HeadlessGraphicsRuntimeFixture final : NoCopy{
public:
    HeadlessGraphicsRuntimeFixture()
        : m_arena(Name("tests/unit/ecs_graphics/headless_runtime"))
        , m_allocator(m_arena)
        , m_timingRecorder(m_arena)
        , m_graphics(m_allocator, Core::SharedCpuTaskScheduler(), m_gpuTasks, m_timingRecorder)
    {
        m_graphics.setBindlessHeapAbi(Core::s_DefaultBindlessHeapAbi);
        const auto adapter = ReadEnvironmentVariable(m_arena, "NWB_ADHD_TEST_ADAPTER");
        if(!adapter.has_value())
            return;
        if(adapter.value().has_value()){
            const auto index = ParseU64(adapter.value().value());
            if(!index.has_value() || index.value() > static_cast<u64>(Limit<i32>::s_Max) || !m_graphics.setAdapterIndex(static_cast<i32>(index.value())))
                return;
        }
        m_initialized = m_graphics.initHeadless();
        if(m_initialized){
            if(const auto selected = m_graphics.getSelectedAdapterInfo(); selected.has_value())
                RecordAdhdAdapterProperties(m_arena, selected.value(), {}, &m_graphics);
        }
    }
    ~HeadlessGraphicsRuntimeFixture()noexcept{
        if(!m_graphics.destroy())
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("EcsGraphics: Failed to destroy headless graphics runtime"));
    }


public:
    [[nodiscard]] b8 initialized()const noexcept{ return m_initialized; }
    [[nodiscard]] Core::GraphicsRuntime& graphics()noexcept{ return m_graphics; }
    [[nodiscard]] Core::GraphicsBackend::Device& device()const noexcept{ return m_graphics.getDevice(); }


private:
    Core::Alloc::GlobalArena m_arena;
    Core::GraphicsAllocator m_allocator;
    Core::Perf::TimingRecorder m_timingRecorder;
    Core::GpuTaskScheduler m_gpuTasks;
    Core::GraphicsRuntime m_graphics;
    b8 m_initialized = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

