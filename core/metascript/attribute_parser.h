// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "parser_cursor.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ParsedAttributeArg{
    MStringView name;
    MStringView text;
    TokenType::Enum kind = TokenType::Identifier;
    b8 isExpression = false;
    u32 line = 1;
    u32 column = 1;
    u32 fileIndex = 0;
    ParserCursor::Checkpoint startCheckpoint{};
    b8 hasStartCheckpoint = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ParsedAttribute{
    MStringView name;
    MVector<ParsedAttributeArg> arguments;
    u32 line = 1;
    u32 column = 1;
    u32 fileIndex = 0;


public:
    explicit ParsedAttribute(MetaArena& arena)noexcept
        : arguments(arena)
    {}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AttributeParser final{
public:
    [[nodiscard]] static b8 ParseOptionalList(ParserCursor& cursor, MVector<ParsedAttribute>& outAttributes);
    [[nodiscard]] static b8 HasNamedArguments(const ParsedAttribute& attr)noexcept{
        for(const ParsedAttributeArg& arg : attr.arguments){
            if(!arg.name.empty())
                return true;
        }
        return false;
    }


public:
    explicit AttributeParser(ParserCursor& cursor)noexcept
        : m_cursor(cursor)
    {}


public:
    [[nodiscard]] b8 parseSingleBracketList(MVector<ParsedAttribute>& outAttributes);


private:
    [[nodiscard]] b8 parseAttributeItem(MVector<ParsedAttribute>& outAttributes);


private:
    ParserCursor& m_cursor;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

