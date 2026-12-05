// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast_common.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct BracketOperatorInfo{
    TokenType::Enum openToken;
    TokenType::Enum closeToken;
    MStringView symbol;
    usize minMemberParams;
    usize maxMemberParams;
    MStringView missingCloseError;
};

struct OperatorTokenInfo{
    TokenType::Enum token;
    MStringView symbol;
    u8 precedence;
    usize minMemberParams;
    usize maxMemberParams;
    b8 isOverloadable;
    b8 isAssignment;
    b8 returnsBool;
    b8 isBitwiseFlagOp;
    b8 isPrefixUnary;
    b8 isIncDec;
    b8 prohibitsUnaryOverload;
};

struct ProhibitedOpErrorInfo{
    TokenType::Enum token;
    MStringView errorMessage;
};

struct SimdBinaryOpInfo{
    TokenType::Enum binaryToken;
    TokenType::Enum assignToken;
    MStringView paddedBinarySymbol;
    b8 isIntLaneFallback;
    MStringView bitwiseIntrinsicSingle;
    MStringView bitwiseIntrinsicDouble;
};

struct MemberOperatorArityErrorInfo{
    MStringView prohibitsUnaryZeroMsg;
    MStringView zeroMaxParamsMsg;
    MStringView optionalParamMsg;
    MStringView binaryOrIndexMsg;
};


class OperatorSemantics final{
public:
    inline static constexpr Array<BracketOperatorInfo, 1> s_BracketOperators = {{
        {
            .openToken = TokenType::LeftBracket,
            .closeToken = TokenType::RightBracket,
            .symbol = "[]",
            .minMemberParams = 1u,
            .maxMemberParams = 1u,
            .missingCloseError = "expected ']' after '[' in 'operator[]'",
        },
    }};

    inline static constexpr MStringView s_SubscriptSymbol = s_BracketOperators[0].symbol;

    inline static constexpr Array<OperatorTokenInfo, 33> s_OperatorTokens = {{
        { .token = TokenType::Equal,               .symbol = "=",   .precedence = 0u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = false, .isAssignment = true,  .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::PipePipe,            .symbol = "||",  .precedence = 1u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = false, .isAssignment = false, .returnsBool = true,  .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::AmpersandAmpersand,  .symbol = "&&",  .precedence = 2u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = false, .isAssignment = false, .returnsBool = true,  .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::Plus,                .symbol = "+",   .precedence = 9u,  .minMemberParams = 0u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = true,  .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::Minus,               .symbol = "-",   .precedence = 9u,  .minMemberParams = 0u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = true,  .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::Star,                .symbol = "*",   .precedence = 10u, .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = true  },
        { .token = TokenType::Slash,               .symbol = "/",   .precedence = 10u, .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::Percent,             .symbol = "%",   .precedence = 10u, .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::PlusEqual,           .symbol = "+=",  .precedence = 0u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = true,  .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::MinusEqual,          .symbol = "-=",  .precedence = 0u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = true,  .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::StarEqual,           .symbol = "*=",  .precedence = 0u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = true,  .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::SlashEqual,          .symbol = "/=",  .precedence = 0u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = true,  .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::PercentEqual,        .symbol = "%=",  .precedence = 0u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = true,  .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::Pipe,                .symbol = "|",   .precedence = 3u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = false, .isBitwiseFlagOp = true,  .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::Ampersand,           .symbol = "&",   .precedence = 5u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = false, .isBitwiseFlagOp = true,  .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = true  },
        { .token = TokenType::Caret,               .symbol = "^",   .precedence = 4u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = false, .isBitwiseFlagOp = true,  .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::Tilde,               .symbol = "~",   .precedence = 0u,  .minMemberParams = 0u, .maxMemberParams = 0u, .isOverloadable = true,  .isAssignment = false, .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = true,  .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::Bang,                .symbol = "!",   .precedence = 0u,  .minMemberParams = 0u, .maxMemberParams = 0u, .isOverloadable = false, .isAssignment = false, .returnsBool = true,  .isBitwiseFlagOp = false, .isPrefixUnary = true,  .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::LessLess,            .symbol = "<<",  .precedence = 8u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::GreaterGreater,      .symbol = ">>",  .precedence = 8u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::PipeEqual,           .symbol = "|=",  .precedence = 0u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = true,  .returnsBool = false, .isBitwiseFlagOp = true,  .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::AmpersandEqual,      .symbol = "&=",  .precedence = 0u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = true,  .returnsBool = false, .isBitwiseFlagOp = true,  .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::CaretEqual,          .symbol = "^=",  .precedence = 0u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = true,  .returnsBool = false, .isBitwiseFlagOp = true,  .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::LessLessEqual,       .symbol = "<<=", .precedence = 0u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = true,  .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::GreaterGreaterEqual, .symbol = ">>=", .precedence = 0u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = true,  .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::EqualEqual,          .symbol = "==",  .precedence = 6u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = true,  .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::BangEqual,           .symbol = "!=",  .precedence = 6u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = true,  .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::Less,                .symbol = "<",   .precedence = 7u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = true,  .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::LessEqual,           .symbol = "<=",  .precedence = 7u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = true,  .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::Greater,             .symbol = ">",   .precedence = 7u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = true,  .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::GreaterEqual,        .symbol = ">=",  .precedence = 7u,  .minMemberParams = 1u, .maxMemberParams = 1u, .isOverloadable = true,  .isAssignment = false, .returnsBool = true,  .isBitwiseFlagOp = false, .isPrefixUnary = false, .isIncDec = false, .prohibitsUnaryOverload = false },
        { .token = TokenType::PlusPlus,            .symbol = "++",  .precedence = 0u,  .minMemberParams = 0u, .maxMemberParams = 0u, .isOverloadable = false, .isAssignment = false, .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = true,  .isIncDec = true,  .prohibitsUnaryOverload = false },
        { .token = TokenType::MinusMinus,          .symbol = "--",  .precedence = 0u,  .minMemberParams = 0u, .maxMemberParams = 0u, .isOverloadable = false, .isAssignment = false, .returnsBool = false, .isBitwiseFlagOp = false, .isPrefixUnary = true,  .isIncDec = true,  .prohibitsUnaryOverload = false },
    }};

    inline static constexpr Array<ProhibitedOpErrorInfo, 2> s_ProhibitedUnaryOps = {{
        { .token = TokenType::Star,      .errorMessage = "unary '*' dereference is prohibited in adhd" },
        { .token = TokenType::Ampersand, .errorMessage = "unary '&' address-of is prohibited in adhd" },
    }};

    inline static constexpr Array<ProhibitedOpErrorInfo, 2> s_ProhibitedOperatorOverloads = {{
        { .token = TokenType::AmpersandAmpersand, .errorMessage = "overloading 'operator&&' and 'operator||' is prohibited in adhd" },
        { .token = TokenType::PipePipe,           .errorMessage = "overloading 'operator&&' and 'operator||' is prohibited in adhd" },
    }};

    inline static constexpr Array<SimdBinaryOpInfo, 10> s_SimdBinaryOps = {{
        { .binaryToken = TokenType::Plus,           .assignToken = TokenType::PlusEqual,           .paddedBinarySymbol = " + ",  .isIntLaneFallback = false, .bitwiseIntrinsicSingle = "",                   .bitwiseIntrinsicDouble = "" },
        { .binaryToken = TokenType::Minus,          .assignToken = TokenType::MinusEqual,          .paddedBinarySymbol = " - ",  .isIntLaneFallback = false, .bitwiseIntrinsicSingle = "",                   .bitwiseIntrinsicDouble = "" },
        { .binaryToken = TokenType::Star,           .assignToken = TokenType::StarEqual,           .paddedBinarySymbol = " * ",  .isIntLaneFallback = true,  .bitwiseIntrinsicSingle = "",                   .bitwiseIntrinsicDouble = "" },
        { .binaryToken = TokenType::Slash,          .assignToken = TokenType::SlashEqual,          .paddedBinarySymbol = " / ",  .isIntLaneFallback = true,  .bitwiseIntrinsicSingle = "",                   .bitwiseIntrinsicDouble = "" },
        { .binaryToken = TokenType::Percent,        .assignToken = TokenType::PercentEqual,        .paddedBinarySymbol = " % ",  .isIntLaneFallback = true,  .bitwiseIntrinsicSingle = "",                   .bitwiseIntrinsicDouble = "" },
        { .binaryToken = TokenType::Ampersand,      .assignToken = TokenType::AmpersandEqual,      .paddedBinarySymbol = " & ",  .isIntLaneFallback = false, .bitwiseIntrinsicSingle = "::VectorAndInt(",    .bitwiseIntrinsicDouble = "::VectorDoubleAndInt(" },
        { .binaryToken = TokenType::Pipe,           .assignToken = TokenType::PipeEqual,           .paddedBinarySymbol = " | ",  .isIntLaneFallback = false, .bitwiseIntrinsicSingle = "::VectorOrInt(",     .bitwiseIntrinsicDouble = "::VectorDoubleOrInt(" },
        { .binaryToken = TokenType::Caret,          .assignToken = TokenType::CaretEqual,          .paddedBinarySymbol = " ^ ",  .isIntLaneFallback = false, .bitwiseIntrinsicSingle = "::VectorXorInt(",    .bitwiseIntrinsicDouble = "::VectorDoubleXorInt(" },
        { .binaryToken = TokenType::LessLess,       .assignToken = TokenType::LessLessEqual,       .paddedBinarySymbol = " << ", .isIntLaneFallback = true,  .bitwiseIntrinsicSingle = "",                   .bitwiseIntrinsicDouble = "" },
        { .binaryToken = TokenType::GreaterGreater, .assignToken = TokenType::GreaterGreaterEqual, .paddedBinarySymbol = " >> ", .isIntLaneFallback = true,  .bitwiseIntrinsicSingle = "",                   .bitwiseIntrinsicDouble = "" },
    }};

    inline static constexpr MemberOperatorArityErrorInfo s_MemberOperatorArityError{
        .prohibitsUnaryZeroMsg = "unary 'operator*' (dereference) and unary 'operator&' (address-of) overloads are prohibited in adhd",
        .zeroMaxParamsMsg = "member 'operator~' cannot take parameters",
        .optionalParamMsg = "member 'operator+' and 'operator-' may take at most 1 parameter",
        .binaryOrIndexMsg = "binary or indexing member operator overload must take exactly 1 parameter",
    };


public:
    [[nodiscard]] static constexpr const OperatorTokenInfo* FindOperatorToken(const TokenType::Enum op)noexcept{
        for(const OperatorTokenInfo& entry : s_OperatorTokens){
            if(entry.token == op)
                return &entry;
        }
        return nullptr;
    }

    [[nodiscard]] static constexpr const OperatorTokenInfo* FindOperatorBySymbol(const MStringView sym)noexcept{
        for(const OperatorTokenInfo& entry : s_OperatorTokens){
            if(entry.symbol == sym)
                return &entry;
        }
        return nullptr;
    }

    [[nodiscard]] static constexpr b8 IsOverloadableOperatorToken(const TokenType::Enum op)noexcept{
        const OperatorTokenInfo* entry = FindOperatorToken(op);
        return entry && entry->isOverloadable;
    }

    [[nodiscard]] static constexpr b8 IsPrefixUnaryOperatorToken(const TokenType::Enum op)noexcept{
        const OperatorTokenInfo* entry = FindOperatorToken(op);
        return entry && entry->isPrefixUnary;
    }

    [[nodiscard]] static constexpr b8 IsIncrementOrDecrementOperatorToken(const TokenType::Enum op)noexcept{
        const OperatorTokenInfo* entry = FindOperatorToken(op);
        return entry && entry->isIncDec;
    }

    [[nodiscard]] static constexpr u8 BinaryOperatorPrecedence(const TokenType::Enum op)noexcept{
        const OperatorTokenInfo* entry = FindOperatorToken(op);
        return entry ? entry->precedence : 0u;
    }

    [[nodiscard]] static constexpr MStringView FindProhibitedUnaryOperatorError(const TokenType::Enum op)noexcept{
        for(const ProhibitedOpErrorInfo& entry : s_ProhibitedUnaryOps){
            if(op == entry.token)
                return entry.errorMessage;
        }
        return {};
    }

    [[nodiscard]] static constexpr MStringView FindProhibitedOperatorOverloadError(const TokenType::Enum op)noexcept{
        for(const ProhibitedOpErrorInfo& entry : s_ProhibitedOperatorOverloads){
            if(op == entry.token)
                return entry.errorMessage;
        }
        return {};
    }

    [[nodiscard]] static constexpr const SimdBinaryOpInfo* FindSimdBinaryOp(const TokenType::Enum binaryOp)noexcept{
        for(const SimdBinaryOpInfo& entry : s_SimdBinaryOps){
            if(entry.binaryToken == binaryOp)
                return &entry;
        }
        return nullptr;
    }

    [[nodiscard]] static constexpr const SimdBinaryOpInfo* FindSimdBinaryOpByAssign(const TokenType::Enum assignOp)noexcept{
        for(const SimdBinaryOpInfo& entry : s_SimdBinaryOps){
            if(entry.assignToken == assignOp)
                return &entry;
        }
        return nullptr;
    }

    [[nodiscard]] static constexpr b8 TryGetMemberOperatorArityRules(const MStringView opSym, usize& outMinParams, usize& outMaxParams, b8& outProhibitsUnary)noexcept{
        for(const BracketOperatorInfo& bracketOp : s_BracketOperators){
            if(opSym == bracketOp.symbol){
                outMinParams = bracketOp.minMemberParams;
                outMaxParams = bracketOp.maxMemberParams;
                outProhibitsUnary = false;
                return true;
            }
        }
        const OperatorTokenInfo* entry = FindOperatorBySymbol(opSym);
        if(entry && entry->isOverloadable){
            outMinParams = entry->minMemberParams;
            outMaxParams = entry->maxMemberParams;
            outProhibitsUnary = entry->prohibitsUnaryOverload;
            return true;
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 ValidateMemberOperatorArity(const MStringView opSym, const usize paramCount, MStringView& outErrorMsg)noexcept{
        usize minParams = 1u;
        usize maxParams = 1u;
        b8 prohibitsUnary = false;
        if(!TryGetMemberOperatorArityRules(opSym, minParams, maxParams, prohibitsUnary))
            return false;
        if(prohibitsUnary && paramCount == 0u){
            outErrorMsg = s_MemberOperatorArityError.prohibitsUnaryZeroMsg;
            return false;
        }
        if(paramCount < minParams || paramCount > maxParams){
            if(maxParams == 0u)
                outErrorMsg = s_MemberOperatorArityError.zeroMaxParamsMsg;
            else if(minParams == 0u)
                outErrorMsg = s_MemberOperatorArityError.optionalParamMsg;
            else
                outErrorMsg = s_MemberOperatorArityError.binaryOrIndexMsg;
            return false;
        }
        return true;
    }

    [[nodiscard]] static constexpr b8 TryGetBracketOperator(const TokenType::Enum openTok, TokenType::Enum& outCloseTok, MStringView& outSymbol, MStringView& outMissingCloseErr)noexcept{
        for(const BracketOperatorInfo& bracketOp : s_BracketOperators){
            if(bracketOp.openToken == openTok){
                outCloseTok = bracketOp.closeToken;
                outSymbol = bracketOp.symbol;
                outMissingCloseErr = bracketOp.missingCloseError;
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] static constexpr MStringView InternOverloadableOperatorSymbol(const MStringView sym)noexcept{
        for(const BracketOperatorInfo& bracketOp : s_BracketOperators){
            if(sym == bracketOp.symbol)
                return bracketOp.symbol;
        }
        const OperatorTokenInfo* entry = FindOperatorBySymbol(sym);
        return (entry && entry->isOverloadable) ? entry->symbol : MStringView{};
    }

    [[nodiscard]] static constexpr b8 IsCompoundOrSimpleAssignment(const TokenType::Enum op)noexcept{
        const OperatorTokenInfo* entry = FindOperatorToken(op);
        return entry && entry->isAssignment;
    }

    [[nodiscard]] static constexpr b8 IsBoolReturnOperatorToken(const TokenType::Enum op)noexcept{
        const OperatorTokenInfo* entry = FindOperatorToken(op);
        return entry && entry->returnsBool;
    }

    [[nodiscard]] static constexpr b8 IsBoolReturnOperatorSymbol(const MStringView sym)noexcept{
        const OperatorTokenInfo* entry = FindOperatorBySymbol(sym);
        return entry && entry->returnsBool;
    }

    [[nodiscard]] static constexpr b8 IsRelationalOrEqualityOperatorToken(const TokenType::Enum op)noexcept{
        const OperatorTokenInfo* entry = FindOperatorToken(op);
        return entry && entry->returnsBool && entry->precedence >= 6u;
    }

    [[nodiscard]] static constexpr b8 IsBitwiseFlagOperatorToken(const TokenType::Enum op)noexcept{
        const OperatorTokenInfo* entry = FindOperatorToken(op);
        return entry && entry->isBitwiseFlagOp;
    }

    [[nodiscard]] static constexpr b8 IsArithmeticOrShiftAssignOperatorToken(const TokenType::Enum op)noexcept{
        const OperatorTokenInfo* entry = FindOperatorToken(op);
        return entry && entry->isAssignment && !entry->isBitwiseFlagOp && entry->token != TokenType::Equal;
    }

    template<typename EmitFn>
    static void ForEachBitwiseFlagOperator(EmitFn&& emit){
        for(const OperatorTokenInfo& entry : s_OperatorTokens){
            if(entry.isBitwiseFlagOp && !entry.isAssignment)
                emit(entry.symbol);
        }
    }

    [[nodiscard]] static constexpr MStringView MapTokenTypeToOperatorSymbol(const TokenType::Enum op)noexcept{
        const OperatorTokenInfo* entry = FindOperatorToken(op);
        return entry ? entry->symbol : MStringView{};
    }

    [[nodiscard]] static constexpr TokenType::Enum MapOperatorSymbolToTokenType(const MStringView sym)noexcept{
        const OperatorTokenInfo* entry = FindOperatorBySymbol(sym);
        return entry ? entry->token : TokenType::EndOfFile;
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

