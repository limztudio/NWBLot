// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "global.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ValueType{
    static constexpr u8 s_ValueTypeNullBase = 0;
    enum Enum : u8{
        Null = s_ValueTypeNullBase,
        Integer,
        Double,
        String,
        Reference,
        List,
        Map,
    };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class Value final{
public:
    using StringType = MString;
    using ListType = MVector<Value>;
    using MapType = MStringMap<Value>;


public:
    [[nodiscard]] static Value Reference(MStringView val, MetaArena& arena);


public:
    template<typename Visitor, typename... Args>
    static b8 InvokeBoolVisitor(Visitor&& visitor, Args&&... args){
        if constexpr(IsSame_V<decltype(visitor(args...)), b8>)
            return visitor(args...);
        else{
            visitor(args...);
            return true;
        }
    }
    template<typename TargetT, typename Visitor>
    static b8 VisitOptionalValue(const TargetT* value, Visitor&& visitor){
        return value ? InvokeBoolVisitor(visitor, *value) : false;
    }


public:
    explicit Value(MetaArena& arena)noexcept
        : m_arena(arena)
    {}
    Value(i64 val, MetaArena& arena)noexcept;
    Value(f64 val, MetaArena& arena)noexcept;
    Value(MStringView val, MetaArena& arena);
    Value(const Value& other);
    Value(Value&& other)noexcept;
    ~Value()noexcept;


public:
    Value& operator=(const Value& other);
    Value& operator=(Value&& other);

    [[nodiscard]] Value operator+(const Value& rhs)const;
    [[nodiscard]] Value operator-(const Value& rhs)const noexcept;
    [[nodiscard]] Value operator*(const Value& rhs)const noexcept;
    [[nodiscard]] Value operator/(const Value& rhs)const noexcept;
    Value& operator+=(const Value& rhs);
    Value& operator-=(const Value& rhs)noexcept;
    Value& operator*=(const Value& rhs)noexcept;
    Value& operator/=(const Value& rhs)noexcept;


public:
    [[nodiscard]] MetaArena& arena()const noexcept{ return m_arena; }

    [[nodiscard]] ValueType::Enum type()const noexcept{ return m_type; }

    [[nodiscard]] b8 isNull()const noexcept{ return m_type == ValueType::Null; }

    [[nodiscard]] b8 isInteger()const noexcept{ return m_type == ValueType::Integer; }

    [[nodiscard]] b8 isDouble()const noexcept{ return m_type == ValueType::Double; }

    [[nodiscard]] b8 isString()const noexcept{ return m_type == ValueType::String; }

    [[nodiscard]] b8 isReference()const noexcept{ return m_type == ValueType::Reference; }

    [[nodiscard]] b8 isList()const noexcept{ return m_type == ValueType::List; }

    [[nodiscard]] b8 isMap()const noexcept{ return m_type == ValueType::Map; }

    [[nodiscard]] b8 isNumeric()const noexcept{ return m_type == ValueType::Integer || m_type == ValueType::Double; }

    [[nodiscard]] i64 asInteger()const noexcept;
    [[nodiscard]] f64 asDouble()const noexcept;
    [[nodiscard]] f64 toDouble()const noexcept;
    [[nodiscard]] MStringView asString()const noexcept;
    [[nodiscard]] MStringView asReference()const noexcept;
    [[nodiscard]] const ListType& asList()const noexcept;
    [[nodiscard]] ListType& asList()noexcept;
    [[nodiscard]] Span<const Value> listView()const noexcept{
        return isList() ? Span<const Value>(asList().data(), asList().size()) : Span<const Value>{};
    }
    [[nodiscard]] const MapType& asMap()const noexcept;
    [[nodiscard]] MapType& asMap()noexcept;
    template<typename Visitor>
    b8 forEachMapEntry(Visitor&& visitor)const{
        if(!isMap())
            return false;
        for(const auto& [key, entry] : asMap()){
            if(!InvokeBoolVisitor(visitor, MStringView(key), entry))
                return false;
        }
        return true;
    }

    void setInteger(i64 val)noexcept;
    void setDouble(f64 val)noexcept;
    void setString(MStringView val){ setStringOrReference(val, ValueType::String); }
    void setReference(MStringView val){ setStringOrReference(val, ValueType::Reference); }
    void makeList();
    void makeMap();

    Value& field(MStringView name);
    [[nodiscard]] const Value* findField(MStringView name)const noexcept;
    [[nodiscard]] Optional<NotNull<const Value*>> borrowField(MStringView name)const noexcept{
        if(const Value* value = findField(name))
            return MakeNotNull(value);
        return {};
    }
    [[nodiscard]] b8 hasField(MStringView name)const noexcept{ return findField(name) != nullptr; }
    template<typename Visitor>
    b8 visitField(MStringView name, Visitor&& visitor)const{
        return VisitOptionalValue(findField(name), visitor);
    }

    void append(Value&& val);


private:
    void setStringOrReference(MStringView val, ValueType::Enum type);
    void destroy()noexcept;
    void copyFrom(const Value& other);
    void moveFrom(Value&& other)noexcept;
    void appendListCopy(const Value& val);
    void appendListCopies(Span<const Value> values);

    [[nodiscard]] NotNull<ListType*> allocList()const;
    [[nodiscard]] NotNull<MapType*> allocMap()const;


private:
    MetaArena& m_arena;

    union{
        i64 m_integer;
        f64 m_double;
        StringType* m_string;
        ListType* m_list;
        MapType* m_map;
    } m_data{};
    ValueType::Enum m_type = ValueType::Null;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

