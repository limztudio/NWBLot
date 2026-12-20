// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../nwb_global_session.h"

#include <core/alloc/general.h>

#include <global/containers.h>
#include <global/sync.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::Slang{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class SlangSessionLease final : NoCopy{
private:
    static constexpr usize s_Capacity = 8u;

    struct Pool{
        Futex lock;
        ConditionVariableAny available;
        Array<::Slang::ComPtr<slang::IGlobalSession>, s_Capacity> sessions;
        Array<b8, s_Capacity> busy = {};
    };

    [[nodiscard]] static Pool& SharedPool(){
        static Pool s_Pool;
        return s_Pool;
    }

public:
    ~SlangSessionLease(){
        if(m_slot == s_Capacity)
            return;
        Pool& pool = SharedPool();
        {
            UniqueLock<Futex> guard(pool.lock);
            pool.busy[m_slot] = false;
        }
        pool.available.notify_one();
    }

    [[nodiscard]] b8 acquire(){
        if(m_slot != s_Capacity)
            return true;
        Pool& pool = SharedPool();
        UniqueLock<Futex> guard(pool.lock);
        for(;;){
            for(usize i = 0u; i < s_Capacity; ++i){
                if(pool.busy[i])
                    continue;
                if(!pool.sessions[i] && !CreateGlobalSession(pool.sessions[i])){
                    pool.available.notify_one();
                    return false;
                }
                pool.busy[i] = true;
                m_slot = i;
                return true;
            }
            pool.available.wait(guard);
        }
    }

    [[nodiscard]] slang::IGlobalSession& session()const{ return *SharedPool().sessions[m_slot].get(); }

private:
    usize m_slot = s_Capacity;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class SlangCompilationSession final : NoCopy{
private:
    using GlobalString = AString<Core::Alloc::GlobalArena>;


public:
    explicit SlangCompilationSession(Core::Alloc::GlobalArena& arena)
        : m_arguments(arena)
        , m_paths(arena)
        , m_macros(arena)
    {}

    [[nodiscard]] b8 acquire(){ return m_global.acquire(); }

    [[nodiscard]] b8 parse(const Span<const GlobalString> arguments){
        if(arguments.size() > static_cast<usize>(Limit<i32>::s_Max))
            return false;
        m_arguments.reserve(arguments.size());
        for(const GlobalString& value : arguments)
            m_arguments.push_back(value.c_str());
        m_desc.structureSize = sizeof(m_desc);
        return SLANG_SUCCEEDED(m_global.session().parseCommandLineArguments(static_cast<i32>(m_arguments.size()), m_arguments.empty() ? nullptr : m_arguments.data(), &m_desc, m_aux.writeRef()));
    }

    [[nodiscard]] SlangMatrixLayoutMode matrixLayout()const{ return m_desc.defaultMatrixLayoutMode; }
    void setMatrixLayout(const SlangMatrixLayoutMode mode){ m_desc.defaultMatrixLayoutMode = mode; }

    [[nodiscard]] usize searchPathCount()const{ return m_desc.searchPaths && m_desc.searchPathCount > 0 ? static_cast<usize>(m_desc.searchPathCount) : 0u; }
    [[nodiscard]] AStringView searchPath(const usize index)const{
        const char* path = m_desc.searchPaths[index];
        return path ? AStringView(path) : AStringView{};
    }

    [[nodiscard]] usize macroCount()const{ return m_desc.preprocessorMacros && m_desc.preprocessorMacroCount > 0 ? static_cast<usize>(m_desc.preprocessorMacroCount) : 0u; }
    [[nodiscard]] AStringView macroName(const usize index)const{
        const char* name = m_desc.preprocessorMacros[index].name;
        return name ? AStringView(name) : AStringView{};
    }
    [[nodiscard]] AStringView macroValue(const usize index)const{
        const char* value = m_desc.preprocessorMacros[index].value;
        return value ? AStringView(value) : AStringView{};
    }

    [[nodiscard]] b8 create(const Span<const GlobalString> directories, const Span<const GlobalString> names, const Span<const GlobalString> values){
        if(names.size() != values.size())
            return false;
        m_paths.reserve(directories.size());
        for(const GlobalString& dir : directories)
            m_paths.push_back(dir.c_str());
        m_macros.reserve(names.size());
        for(usize i = 0u; i < names.size(); ++i)
            m_macros.push_back(slang::PreprocessorMacroDesc{ names[i].c_str(), values[i].c_str() });
        m_desc.searchPaths = m_paths.empty() ? nullptr : m_paths.data();
        m_desc.searchPathCount = static_cast<SlangInt>(m_paths.size());
        m_desc.preprocessorMacros = m_macros.empty() ? nullptr : m_macros.data();
        m_desc.preprocessorMacroCount = static_cast<SlangInt>(m_macros.size());
        return SLANG_SUCCEEDED(m_global.session().createSession(m_desc, m_session.writeRef())) && m_session;
    }

    [[nodiscard]] b8 load(const GlobalString& name, const GlobalString& path, const GlobalString& source){
        m_module = m_session->loadModuleFromSourceString(name.c_str(), path.c_str(), source.c_str(), m_diagnostics.writeRef());
        return m_module != nullptr;
    }

    [[nodiscard]] b8 entry(const GlobalString& name, const SlangStage stage){
        return SLANG_SUCCEEDED(m_module->findAndCheckEntryPoint(name.c_str(), stage, m_entry.writeRef(), m_diagnostics.writeRef())) && m_entry;
    }

    [[nodiscard]] b8 compose(){
        Array<slang::IComponentType*, 2u> components{ m_module, m_entry.get() };
        return SLANG_SUCCEEDED(m_session->createCompositeComponentType(components.data(), static_cast<SlangInt>(components.size()), m_composite.writeRef(), m_diagnostics.writeRef())) && m_composite;
    }

    [[nodiscard]] b8 link(){
        return SLANG_SUCCEEDED(m_composite->link(m_linked.writeRef(), m_diagnostics.writeRef())) && m_linked;
    }

    [[nodiscard]] b8 emit(const SlangInt entryIndex, const SlangInt targetIndex){
        return SLANG_SUCCEEDED(m_linked->getEntryPointCode(entryIndex, targetIndex, m_code.writeRef(), m_diagnostics.writeRef())) && m_code;
    }

    [[nodiscard]] AStringView diagnostics()const{
        if(!m_diagnostics || !m_diagnostics->getBufferPointer())
            return {};
        return {static_cast<const char*>(m_diagnostics->getBufferPointer()), m_diagnostics->getBufferSize()};
    }

    [[nodiscard]] Span<const u8> bytes()const{
        if(!m_code || !m_code->getBufferPointer())
            return {};
        return {static_cast<const u8*>(m_code->getBufferPointer()), m_code->getBufferSize()};
    }

private:
    SlangSessionLease m_global;
    Vector<const char*, Core::Alloc::GlobalArena> m_arguments;
    Vector<const char*, Core::Alloc::GlobalArena> m_paths;
    Vector<slang::PreprocessorMacroDesc, Core::Alloc::GlobalArena> m_macros;
    slang::SessionDesc m_desc{};
    ::Slang::ComPtr<ISlangUnknown> m_aux;
    ::Slang::ComPtr<slang::ISession> m_session;
    slang::IModule* m_module = nullptr;
    ::Slang::ComPtr<slang::IEntryPoint> m_entry;
    ::Slang::ComPtr<slang::IComponentType> m_composite;
    ::Slang::ComPtr<slang::IComponentType> m_linked;
    ::Slang::ComPtr<slang::IBlob> m_diagnostics;
    ::Slang::ComPtr<slang::IBlob> m_code;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

