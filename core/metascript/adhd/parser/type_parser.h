// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../ast/ast_decl.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] ParamPassingMode::Enum MatchParamPassingMode(ParserCursor& cursor);
[[nodiscard]] b8 TryParseShaderIoAttribute(
    const ParsedAttribute& attr,
    b8 allowIoAttributes,
    MStringView& inOutSemantic,
    MStringView& inOutVkLocation,
    b8& inOutHasVkLocation,
    u8& inOutInterpMask,
    b8& inOutRowMajor,
    const char*& outErrorMsg
)noexcept;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class TypeParser final{
public:
    explicit TypeParser(ParserCursor& cursor)noexcept
        : m_cursor(cursor)
    {}


public:
    [[nodiscard]] TypeRef* parseType(b8 allowRefMode = false, b8 allowAuto = false, b8 allowTemplateConstOp = false);
    [[nodiscard]] b8 parseTemplateParamList(MVector<TemplateParamDecl>& outParams);
    [[nodiscard]] b8 parseTypeArgList(MVector<TypeArg>& outArgs);
    [[nodiscard]] b8 parseParamList(MVector<ParamDecl>& outParams, b8 allowAuto = false, b8 isExtern = false, usize* outMinArgCount = nullptr, b8* outHasDefaultArgs = nullptr, b8* outIsVariadic = nullptr);
    [[nodiscard]] b8 expectClosingAngle();
    [[nodiscard]] b8 hasPendingRightAngles()const noexcept{ return m_pendingRightAngles > 0u; }
    void resetPendingRightAngles()noexcept{ m_pendingRightAngles = 0u; }


private:
    ParserCursor& m_cursor;
    u32 m_pendingRightAngles = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

