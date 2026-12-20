// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>

#include <global/generic.h>
#include <global/span.h>
#include <global/string_view.h>

#pragma push_macro("interface")
#undef interface
#include <nlohmann/json.hpp>
#pragma pop_macro("interface")


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::Json{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class Value final{
public:
    Value() = default;
    explicit Value(const nlohmann::json& value)noexcept : m_value(&value){}

    [[nodiscard]] b8 present()const noexcept{ return m_value != nullptr; }
    [[nodiscard]] b8 object()const noexcept{ return m_value && m_value->is_object(); }
    [[nodiscard]] b8 array()const noexcept{ return m_value && m_value->is_array(); }
    [[nodiscard]] b8 number()const noexcept{ return m_value && m_value->is_number(); }
    [[nodiscard]] b8 integer()const noexcept{ return m_value && m_value->is_number_integer(); }
    [[nodiscard]] b8 unsignedInteger()const noexcept{ return m_value && m_value->is_number_unsigned(); }
    [[nodiscard]] b8 boolean()const noexcept{ return m_value && m_value->is_boolean(); }
    [[nodiscard]] b8 string()const noexcept{ return m_value && m_value->is_string(); }
    [[nodiscard]] usize size()const noexcept{ return array() ? m_value->size() : 0u; }

    [[nodiscard]] Value field(const AStringView name)const{
        if(!object())
            return {};
        const auto it = m_value->find(name);
        if(it == m_value->end())
            return {};
        return Value(*it);
    }
    [[nodiscard]] Value at(const usize index)const{
        if(index >= size())
            return {};
        return Value((*m_value)[index]);
    }
    [[nodiscard]] AStringView text()const{
        if(!string())
            return {};
        const auto& value = m_value->get_ref<const nlohmann::json::string_t&>();
        return {value.data(), value.size()};
    }
    [[nodiscard]] u64 asUint()const{ return m_value->get<u64>(); }
    [[nodiscard]] i64 asInt()const{ return m_value->get<i64>(); }
    [[nodiscard]] f64 asNumber()const{ return m_value->get<f64>(); }
    [[nodiscard]] b8 asBool()const{ return m_value->get<b8>(); }

private:
    const nlohmann::json* m_value = nullptr;
};

class Document final : NoCopy{
public:
    [[nodiscard]] b8 parse(const Span<const u8> bytes){
        m_root = nlohmann::json::parse(bytes.begin(), bytes.end(), nullptr, false);
        return !m_root.is_discarded();
    }

    [[nodiscard]] Value root()const noexcept{ return Value(m_root); }

private:
    nlohmann::json m_root;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

