// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "entity.h"

#include <global/name.h>
#include <global/not_null.h>
#include <global/optional.h>
#include <global/simd/type_vector_unaligned.h>
#include <global/span.h>
#include <global/unique_ptr.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace LogicFieldKind{
    enum Enum : u8{
        None = 0u,
        Bool = 1u,
        I8 = 2u,
        I16 = 3u,
        I32 = 4u,
        I64 = 5u,
        U8 = 6u,
        U16 = 7u,
        U32 = 8u,
        U64 = 9u,
        F32 = 10u,
        F64 = 11u,
        F32x2 = 12u,
        F32x3 = 13u,
        F32x4 = 14u,
        I32x2 = 15u,
        I32x3 = 16u,
        I32x4 = 17u,
        U32x2 = 18u,
        U32x3 = 19u,
        U32x4 = 20u,
        Name = 21u,
        String = 22u,
        CompactString = 23u,
        AssetRef = 24u,
        EnumValue = 25u,
        AssetRefList = 26u,
        kCount = 27u
    };
};


struct LogicEnumEntryDescriptor{
    AStringView name{};
    i64 value = 0;
};


struct LogicFieldDescriptor{
    AStringView name{};
    LogicFieldKind::Enum kind = LogicFieldKind::None;
    AStringView auxTypeName{};
    Span<const LogicEnumEntryDescriptor> enumEntries{};
};


class LogicText final{
public:
    static constexpr usize s_MaxLength = 254u;


public:
    constexpr LogicText()noexcept = default;


public:
    [[nodiscard]] b8 assign(const AStringView text)noexcept{
        const usize textSize = text.size();
        if(textSize == 0u){
            clear();
            return true;
        }
        if(textSize > s_MaxLength){
            clear();
            return false;
        }
        for(usize i = 0u; i < textSize; ++i){
            if(text[i] == '\0'){
                clear();
                return false;
            }
            m_storage[i] = text[i];
        }
        m_size = static_cast<u8>(textSize);
        m_storage[m_size] = '\0';
        return true;
    }

    void clear()noexcept{
        m_storage[0] = '\0';
        m_size = 0u;
    }

    [[nodiscard]] AStringView view()const noexcept{ return AStringView(m_storage, static_cast<usize>(m_size)); }
    [[nodiscard]] const char* c_str()const noexcept{ return m_storage; }
    [[nodiscard]] usize size()const noexcept{ return static_cast<usize>(m_size); }
    [[nodiscard]] b8 empty()const noexcept{ return m_size == 0u; }

    [[nodiscard]] b8 operator==(const LogicText& other)const noexcept{ return view() == other.view(); }
    [[nodiscard]] b8 operator!=(const LogicText& other)const noexcept{ return !(*this == other); }
    [[nodiscard]] b8 operator<(const LogicText& other)const noexcept{ return view() < other.view(); }


private:
    char m_storage[s_MaxLength + 1u]{};
    u8 m_size = 0u;
};


struct LogicFieldValue{
    LogicFieldKind::Enum kind = LogicFieldKind::None;
    b8 boolValue = false;
    i64 intValue = 0;
    u64 uintValue = 0u;
    f64 floatValue = 0.0;
    Float4U floatVec{};
    Int4U intVec{};
    UInt4U uintVec{};
    Name nameValue = s_NameNone;
    LogicText textValue{};


public:
    [[nodiscard]] static LogicFieldValue FromBool(const b8 value)noexcept{
        LogicFieldValue out;
        out.kind = LogicFieldKind::Bool;
        out.boolValue = value;
        return out;
    }

    [[nodiscard]] static LogicFieldValue FromSigned(const LogicFieldKind::Enum fieldKind, const i64 value)noexcept{
        LogicFieldValue out;
        out.kind = fieldKind;
        out.intValue = value;
        return out;
    }

    [[nodiscard]] static LogicFieldValue FromUnsigned(const LogicFieldKind::Enum fieldKind, const u64 value)noexcept{
        LogicFieldValue out;
        out.kind = fieldKind;
        out.uintValue = value;
        return out;
    }

    [[nodiscard]] static LogicFieldValue FromFloat(const LogicFieldKind::Enum fieldKind, const f64 value)noexcept{
        LogicFieldValue out;
        out.kind = fieldKind;
        out.floatValue = value;
        return out;
    }

    [[nodiscard]] static LogicFieldValue FromFloatVec(const LogicFieldKind::Enum fieldKind, const f32 x, const f32 y, const f32 z = 0.0f, const f32 w = 0.0f)noexcept{
        LogicFieldValue out;
        out.kind = fieldKind;
        out.floatVec = Float4U(x, y, z, w);
        return out;
    }

    [[nodiscard]] static LogicFieldValue FromIntVec(const LogicFieldKind::Enum fieldKind, const i32 x, const i32 y, const i32 z = 0, const i32 w = 0)noexcept{
        LogicFieldValue out;
        out.kind = fieldKind;
        out.intVec = Int4U(x, y, z, w);
        return out;
    }

    [[nodiscard]] static LogicFieldValue FromUintVec(const LogicFieldKind::Enum fieldKind, const u32 x, const u32 y, const u32 z = 0u, const u32 w = 0u)noexcept{
        LogicFieldValue out;
        out.kind = fieldKind;
        out.uintVec = UInt4U(x, y, z, w);
        return out;
    }

    [[nodiscard]] static LogicFieldValue FromName(const Name value)noexcept{
        LogicFieldValue out;
        out.kind = LogicFieldKind::Name;
        out.nameValue = value;
        return out;
    }

    [[nodiscard]] static LogicFieldValue FromAssetRef(const Name value)noexcept{
        LogicFieldValue out;
        out.kind = LogicFieldKind::AssetRef;
        out.nameValue = value;
        return out;
    }

    [[nodiscard]] static LogicFieldValue FromEnum(const i64 value)noexcept{
        LogicFieldValue out;
        out.kind = LogicFieldKind::EnumValue;
        out.intValue = value;
        return out;
    }

    [[nodiscard]] static b8 TryFromText(const LogicFieldKind::Enum fieldKind, const AStringView text, LogicFieldValue& outValue)noexcept{
        outValue = LogicFieldValue{};
        outValue.kind = fieldKind;
        return outValue.textValue.assign(text);
    }

    [[nodiscard]] b8 operator==(const LogicFieldValue& other)const noexcept;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class LogicContext final : NoCopy{
public:
    LogicContext(World& world, const EntityID entityId, const ComponentInstanceId instanceId)noexcept
        : m_world(world)
        , m_entityId(entityId)
        , m_instanceId(instanceId)
    {}


public:
    [[nodiscard]] World& world()noexcept{ return m_world; }
    [[nodiscard]] const World& world()const noexcept{ return m_world; }
    [[nodiscard]] EntityID entityId()const noexcept{ return m_entityId; }
    [[nodiscard]] Entity entity()noexcept{ return m_world.entity(m_entityId); }
    [[nodiscard]] ComponentInstanceId instanceId()const noexcept{ return m_instanceId; }


private:
    World& m_world;
    EntityID m_entityId;
    ComponentInstanceId m_instanceId;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ILogic : NoCopy{
public:
    virtual ~ILogic()noexcept = default;


public:
    [[nodiscard]] virtual const Name& logicScriptPath()const noexcept = 0;
    [[nodiscard]] virtual AStringView logicClassName()const noexcept = 0;

    virtual void onStart([[maybe_unused]] LogicContext& context){}
    virtual void onUpdate([[maybe_unused]] LogicContext& context, [[maybe_unused]] f32 delta){}
    virtual void onFixedUpdate([[maybe_unused]] LogicContext& context, [[maybe_unused]] f32 fixedDelta){}
    virtual void onDestroy([[maybe_unused]] LogicContext& context){}

    [[nodiscard]] virtual b8 hasUpdate()const noexcept{ return false; }
    [[nodiscard]] virtual b8 hasFixedUpdate()const noexcept{ return false; }

    [[nodiscard]] virtual usize logicFieldCount()const noexcept{ return 0u; }
    [[nodiscard]] virtual LogicFieldDescriptor logicFieldDescriptor([[maybe_unused]] usize index)const noexcept{ return {}; }
    [[nodiscard]] virtual b8 readLogicField([[maybe_unused]] usize index, [[maybe_unused]] LogicFieldValue& outValue)const{ return false; }
    [[nodiscard]] virtual b8 writeLogicField([[maybe_unused]] usize index, [[maybe_unused]] const LogicFieldValue& value){ return false; }

    [[nodiscard]] b8 findLogicFieldIndex(AStringView fieldName, usize& outIndex)const noexcept;
    [[nodiscard]] b8 readLogicFieldByName(AStringView fieldName, LogicFieldValue& outValue)const;
    [[nodiscard]] b8 writeLogicFieldByName(AStringView fieldName, const LogicFieldValue& value);
};


template<typename T>
[[nodiscard]] inline Optional<NotNull<T*>> TryCastLogic(ILogic& logic)noexcept{
    if(logic.logicScriptPath() != T::LogicScriptPath())
        return {};
    return MakeNotNull(static_cast<T*>(&logic));
}

template<typename T>
[[nodiscard]] inline Optional<NotNull<const T*>> TryCastLogic(const ILogic& logic)noexcept{
    if(logic.logicScriptPath() != T::LogicScriptPath())
        return {};
    return MakeNotNull(static_cast<const T*>(&logic));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using LogicFactoryFunction = UniquePtr<ILogic> (*)(::ArenaBase&);

struct LogicRegistrationInfo{
    Name scriptPath = s_NameNone;
    AStringView scriptPathText{};
    AStringView className{};
};

class LogicAutoRegistrar final : NoCopy{
public:
    LogicAutoRegistrar(const Name& scriptPath, AStringView scriptPathText, AStringView className, LogicFactoryFunction factory)noexcept;
};

class LogicRegistry final{
public:
    [[nodiscard]] static b8 Register(const Name& scriptPath, AStringView scriptPathText, AStringView className, LogicFactoryFunction factory);
    [[nodiscard]] static UniquePtr<ILogic> Create(const Name& scriptPath, ::ArenaBase& arena);
    [[nodiscard]] static b8 Contains(const Name& scriptPath)noexcept;
    [[nodiscard]] static usize RegisteredCount()noexcept;
    [[nodiscard]] static LogicRegistrationInfo RegisteredAt(usize index)noexcept;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
