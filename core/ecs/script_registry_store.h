// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "global.h"

#include <core/common/log.h>
#include <global/algorithm.h>
#include <global/sync.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ECSDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename Info, typename Factory>
class ScriptRegistryStore final : NoCopy{
private:
    struct Record{
        Info info;
        Factory factory;
    };


public:
    explicit ScriptRegistryStore(const Name& arenaName)noexcept
        : m_arena(arenaName)
        , m_records(m_arena)
    {}


public:
    [[nodiscard]] b8 registerRecord(const Info& info, const Factory factory, const TStringView registryName, const TStringView kind){
        if(!info.typeName || info.typeNameText.empty() || info.className.empty() || !factory){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("{}: invalid registration for {} '{}'"), registryName, kind, ConvertString(info.typeNameText));
            return false;
        }

        ScopedLock lock(m_mutex);
        for(const Record& existing : m_records){
            if(existing.info.typeName != info.typeName)
                continue;
            if(existing.factory == factory && existing.info.className == info.className)
                return true;
            NWB_LOGGER_ERROR(
                FOUNDATION_TEXT("{}: conflicting registration for {} '{}' (existing '{}', incoming '{}')"),
                registryName,
                kind,
                ConvertString(info.typeNameText),
                ConvertString(existing.info.className),
                ConvertString(info.className)
            );
            return false;
        }

        m_records.push_back(Record{ info, factory });
        Sort(m_records.begin(), m_records.end(), [](const Record& lhs, const Record& rhs)noexcept{
            return lhs.info.typeNameText < rhs.info.typeNameText;
        });
        return true;
    }

    [[nodiscard]] Factory findFactory(const Name& typeName)const noexcept{
        if(!typeName)
            return nullptr;
        NothrowScopedLock lock(m_mutex);
        for(const Record& record : m_records){
            if(record.info.typeName == typeName)
                return record.factory;
        }
        return nullptr;
    }

    [[nodiscard]] auto create(const Name& typeName, ::ArenaBase& arena)const -> decltype(DeclVal<Factory>()(arena)){
        const Factory factory = findFactory(typeName);
        if(!factory)
            return {};
        return factory(arena);
    }

    [[nodiscard]] usize count()const noexcept{
        NothrowScopedLock lock(m_mutex);
        return m_records.size();
    }

    [[nodiscard]] Info at(const usize index)const noexcept{
        NothrowScopedLock lock(m_mutex);
        if(index >= m_records.size())
            return {};
        return m_records[index].info;
    }


private:
    mutable Futex m_mutex;
    Alloc::GlobalArena m_arena;
    Vector<Record, Alloc::GlobalArena> m_records;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

