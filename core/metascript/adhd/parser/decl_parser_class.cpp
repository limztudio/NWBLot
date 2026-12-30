// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "decl_parser.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/keyword_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/adhd/shader_metadata.h>
#include <core/metascript/literal_decoder.h>

#include <global/numeric_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_decl_parser_class{


[[nodiscard]] b8 IsNonemptyStringArgument(const ParsedAttributeArg& arg)noexcept{
    return arg.kind == TokenType::StringLiteral && !arg.text.empty();
}

[[nodiscard]] Expected<u32> ParseUnsignedU32AttrArg(const ParsedAttributeArg& arg)noexcept{
    if(arg.kind != TokenType::IntegerLiteral)
        return MakeUnexpected(Failure{});
    const auto value = LiteralDecoder::TryParseUnsignedIntegerLiteral(arg.text);
    if(!value || *value > Limit<u32>::s_Max)
        return MakeUnexpected(Failure{});
    return static_cast<u32>(*value);
}

[[nodiscard]] Expected<i32> ParseSignedI32AttrArg(const ParsedAttributeArg& arg)noexcept{
    if(arg.kind != TokenType::IntegerLiteral || arg.text.empty())
        return MakeUnexpected(Failure{});
    MStringView text = arg.text;
    const b8 negative = text.front() == '-';
    if(negative)
        text.remove_prefix(1u);
    const auto magnitude = LiteralDecoder::TryParseUnsignedIntegerLiteral(text);
    if(!magnitude)
        return MakeUnexpected(magnitude.error());
    if(negative){
        constexpr u64 s_MaxNegativeMagnitude = static_cast<u64>(Limit<i32>::s_Max) + 1u;
        if(*magnitude > s_MaxNegativeMagnitude)
            return MakeUnexpected(Failure{});
        return *magnitude == s_MaxNegativeMagnitude ? Limit<i32>::s_Min : -static_cast<i32>(*magnitude);
    }
    if(*magnitude > static_cast<u64>(Limit<i32>::s_Max))
        return MakeUnexpected(Failure{});
    return static_cast<i32>(*magnitude);
}

[[nodiscard]] b8 ParseBoolOrExprAttrArg(const ParsedAttributeArg& arg, ExprParser& exprParser, b8& outValue, Expr*& outExpr){
    outExpr = nullptr;
    if(!arg.isExpression && arg.kind == TokenType::Identifier){
        if(const auto value = LiteralDecoder::TryParseBoolLiteral(arg.text)){
            outValue = *value;
            return true;
        }
    }
    Expr* parsed = exprParser.parseAttributeArgExpr(arg);
    if(parsed){
        outExpr = parsed;
        return true;
    }
    return false;
}

[[nodiscard]] b8 ParseU32OrExprAttrArg(ExprParser& exprParser, u32& outValue, Expr*& outExpr, const ParsedAttributeArg& arg, const u32 maxAllowed = Limit<u32>::s_Max){
    outExpr = nullptr;
    if(!arg.isExpression && arg.kind == TokenType::IntegerLiteral){
        const auto value = ParseUnsignedU32AttrArg(arg);
        if(!value || *value > maxAllowed)
            return false;
        outValue = *value;
        return true;
    }
    Expr* parsed = exprParser.parseAttributeArgExpr(arg);
    if(parsed){
        outExpr = parsed;
        return true;
    }
    return false;
}

[[nodiscard]] b8 ParseI32OrExprAttrArg(const ParsedAttributeArg& arg, ExprParser& exprParser, i32& outValue, Expr*& outExpr){
    outExpr = nullptr;
    if(!arg.isExpression && arg.kind == TokenType::IntegerLiteral){
        const auto value = ParseSignedI32AttrArg(arg);
        if(!value)
            return false;
        outValue = *value;
        return true;
    }
    Expr* parsed = exprParser.parseAttributeArgExpr(arg);
    if(parsed){
        outExpr = parsed;
        return true;
    }
    return false;
}

[[nodiscard]] b8 ParseF32OrExprAttrArg(const ParsedAttributeArg& arg, ExprParser& exprParser, f32& outValue, Expr*& outExpr){
    outExpr = nullptr;
    if(!arg.isExpression && (arg.kind == TokenType::IntegerLiteral || arg.kind == TokenType::FloatLiteral || arg.kind == TokenType::DoubleLiteral)){
        MStringView text = arg.text;
        if(!text.empty() && (text.back() == 'f' || text.back() == 'F'))
            text.remove_suffix(1u);

        MChar buffer[96];
        const auto digits = LiteralDecoder::RemoveDigitSeparators(text, buffer);
        if(!digits)
            return false;
        const auto value = ParseFiniteTerminatedFloat<f32>(buffer, digits->size());
        if(!value)
            return false;
        outValue = *value;
        return true;
    }
    Expr* parsed = exprParser.parseAttributeArgExpr(arg);
    if(parsed){
        outExpr = parsed;
        return true;
    }
    return false;
}

[[nodiscard]] b8 ParsePipelineStateClassAttribute(const ParsedAttribute& attr, ClassDecl& decl, b8& seenAlphaToCoverage, b8& expectedAlphaToCoverage, ParserCursor& cursor, ExprParser& exprParser){
    GpuPipelineStateDesc& ps = decl.pipelineState;

    if(attr.name == KeywordSemantics::s_Topology){
        if(ps.hasTopology){
            cursor.error(attr.line, attr.column, "duplicate '[topology(...)]' attribute on gpu_pipeline");
            return false;
        }
        if(attr.arguments.empty() || attr.arguments.size() > 2u){
            cursor.error(attr.line, attr.column, "'[topology(...)]' expects primitive type string and optional 'patch_control_points = N'");
            return false;
        }
        b8 seenPrim = false;
        b8 seenPatch = false;
        for(const ParsedAttributeArg& arg : attr.arguments){
            if(arg.name.empty()){
                if(seenPrim){
                    cursor.error(attr.line, attr.column, "duplicate primitive type in '[topology(...)]'");
                    return false;
                }
                if(!IsNonemptyStringArgument(arg) || !BuiltinTypeSemantics::IsValidRhiPrimitiveType(arg.text)){
                    cursor.error(attr.line, attr.column, "invalid RHI primitive type in '[topology(...)]'");
                    return false;
                }
                ps.primitiveType = arg.text;
                seenPrim = true;
            }
            else if(arg.name == "patch_control_points"){
                if(seenPatch){
                    cursor.error(attr.line, attr.column, "duplicate 'patch_control_points' in '[topology(...)]'");
                    return false;
                }
                u32 pts = 0u;
                if(!ParseU32OrExprAttrArg(exprParser, pts, ps.patchControlPointsExpr, arg)){
                    cursor.error(attr.line, attr.column, "'patch_control_points' must be an unsigned integer or constant expression");
                    return false;
                }
                ps.patchControlPoints = pts;
                seenPatch = true;
            }
            else{
                cursor.error(attr.line, attr.column, "unknown argument in '[topology(...)]'");
                return false;
            }
        }
        if(!seenPrim){
            cursor.error(attr.line, attr.column, "'[topology(...)]' requires primitive type string");
            return false;
        }
        ps.hasTopology = true;
        return true;
    }

    if(attr.name == KeywordSemantics::s_Raster){
        if(ps.hasRaster){
            cursor.error(attr.line, attr.column, "duplicate '[raster(...)]' attribute on gpu_pipeline");
            return false;
        }
        if(attr.arguments.empty()){
            cursor.error(attr.line, attr.column, "'[raster(...)]' requires at least one named argument");
            return false;
        }
        u32 seenMask = 0u;
        for(const ParsedAttributeArg& arg : attr.arguments){
            if(arg.name.empty()){
                cursor.error(attr.line, attr.column, "'[raster(...)]' requires named arguments (e.g. 'cull = \"Back\"')");
                return false;
            }
            u32 bit = 0u;
            if(arg.name == "fill"){
                bit = 1u << 0u;
                if(!IsNonemptyStringArgument(arg) || !BuiltinTypeSemantics::IsValidRhiRasterFillMode(arg.text)){
                    cursor.error(attr.line, attr.column, "'raster(fill = ...)' expects \"Solid\" or \"Wireframe\"");
                    return false;
                }
                ps.fillMode = arg.text;
            }
            else if(arg.name == "cull"){
                bit = 1u << 1u;
                if(!IsNonemptyStringArgument(arg) || !BuiltinTypeSemantics::IsValidRhiRasterCullMode(arg.text)){
                    cursor.error(attr.line, attr.column, "'raster(cull = ...)' expects \"Back\", \"Front\", or \"None\"");
                    return false;
                }
                ps.cullMode = arg.text;
            }
            else if(arg.name == "front_ccw"){
                bit = 1u << 2u;
                if(!ParseBoolOrExprAttrArg(arg, exprParser, ps.frontCounterClockwise, ps.frontCounterClockwiseExpr)){
                    cursor.error(attr.line, attr.column, "'raster(front_ccw = ...)' expects 'true', 'false', or a constant expression");
                    return false;
                }
            }
            else if(arg.name == "depth_clip"){
                bit = 1u << 3u;
                if(!ParseBoolOrExprAttrArg(arg, exprParser, ps.depthClipEnable, ps.depthClipEnableExpr)){
                    cursor.error(attr.line, attr.column, "'raster(depth_clip = ...)' expects 'true', 'false', or a constant expression");
                    return false;
                }
            }
            else if(arg.name == "depth_bias"){
                bit = 1u << 4u;
                if(!ParseI32OrExprAttrArg(arg, exprParser, ps.depthBias, ps.depthBiasExpr)){
                    cursor.error(attr.line, attr.column, "'raster(depth_bias = ...)' expects a signed 32-bit integer or constant expression");
                    return false;
                }
            }
            else if(arg.name == "depth_bias_clamp"){
                bit = 1u << 5u;
                if(!ParseF32OrExprAttrArg(arg, exprParser, ps.depthBiasClamp, ps.depthBiasClampExpr)){
                    cursor.error(attr.line, attr.column, "'raster(depth_bias_clamp = ...)' expects a finite floating-point number or constant expression");
                    return false;
                }
            }
            else if(arg.name == "slope_scaled_depth_bias"){
                bit = 1u << 6u;
                if(!ParseF32OrExprAttrArg(arg, exprParser, ps.slopeScaledDepthBias, ps.slopeScaledDepthBiasExpr)){
                    cursor.error(attr.line, attr.column, "'raster(slope_scaled_depth_bias = ...)' expects a finite floating-point number or constant expression");
                    return false;
                }
            }
            else{
                cursor.error(attr.line, attr.column, "unknown named argument in '[raster(...)]'");
                return false;
            }
            if((seenMask & bit) != 0u){
                cursor.error(attr.line, attr.column, "duplicate argument in '[raster(...)]'");
                return false;
            }
            seenMask |= bit;
        }
        ps.hasRaster = true;
        return true;
    }

    if(attr.name == KeywordSemantics::s_DepthStencil){
        if(ps.hasDepthStencil){
            cursor.error(attr.line, attr.column, "duplicate '[depth_stencil(...)]' attribute on gpu_pipeline");
            return false;
        }
        if(attr.arguments.empty()){
            cursor.error(attr.line, attr.column, "'[depth_stencil(...)]' requires at least one named argument");
            return false;
        }
        u32 seenMask = 0u;
        const auto validateStencilOperation = [&](const ParsedAttributeArg& arg) -> b8{
            if(!IsNonemptyStringArgument(arg) || !BuiltinTypeSemantics::IsValidRhiStencilOp(arg.text)){
                cursor.error(attr.line, attr.column, "invalid RHI StencilOp in '[depth_stencil(...)]'");
                return false;
            }
            return true;
        };
        const auto validateComparison = [&](const ParsedAttributeArg& arg) -> b8{
            if(!IsNonemptyStringArgument(arg) || !BuiltinTypeSemantics::IsValidRhiComparisonFunc(arg.text)){
                cursor.error(attr.line, attr.column, "invalid RHI ComparisonFunc in '[depth_stencil(...)]'");
                return false;
            }
            return true;
        };
        for(const ParsedAttributeArg& arg : attr.arguments){
            if(arg.name.empty()){
                cursor.error(attr.line, attr.column, "'[depth_stencil(...)]' requires named arguments (e.g. 'test = true')");
                return false;
            }
            u32 bit = 0u;
            if(arg.name == "test"){
                bit = 1u << 0u;
                if(!ParseBoolOrExprAttrArg(arg, exprParser, ps.depthTestEnable, ps.depthTestEnableExpr)){
                    cursor.error(attr.line, attr.column, "'depth_stencil(test = ...)' expects 'true', 'false', or a constant expression");
                    return false;
                }
            }
            else if(arg.name == "write"){
                bit = 1u << 1u;
                if(!ParseBoolOrExprAttrArg(arg, exprParser, ps.depthWriteEnable, ps.depthWriteEnableExpr)){
                    cursor.error(attr.line, attr.column, "'depth_stencil(write = ...)' expects 'true', 'false', or a constant expression");
                    return false;
                }
            }
            else if(arg.name == "func"){
                bit = 1u << 2u;
                if(!validateComparison(arg))
                    return false;
                ps.depthFunc = arg.text;
            }
            else if(arg.name == "stencil"){
                bit = 1u << 3u;
                if(!ParseBoolOrExprAttrArg(arg, exprParser, ps.stencilEnable, ps.stencilEnableExpr)){
                    cursor.error(attr.line, attr.column, "'depth_stencil(stencil = ...)' expects 'true', 'false', or a constant expression");
                    return false;
                }
            }
            else if(arg.name == "stencil_read_mask"){
                bit = 1u << 4u;
                u32 v = 0u;
                if(!ParseU32OrExprAttrArg(exprParser, v, ps.stencilReadMaskExpr, arg, 0xFFu)){
                    cursor.error(attr.line, attr.column, "'stencil_read_mask' expects an integer 0..255 or constant expression");
                    return false;
                }
                ps.stencilReadMask = static_cast<u8>(v);
            }
            else if(arg.name == "stencil_write_mask"){
                bit = 1u << 5u;
                u32 v = 0u;
                if(!ParseU32OrExprAttrArg(exprParser, v, ps.stencilWriteMaskExpr, arg, 0xFFu)){
                    cursor.error(attr.line, attr.column, "'stencil_write_mask' expects an integer 0..255 or constant expression");
                    return false;
                }
                ps.stencilWriteMask = static_cast<u8>(v);
            }
            else if(arg.name == "stencil_ref"){
                bit = 1u << 6u;
                u32 v = 0u;
                if(!ParseU32OrExprAttrArg(exprParser, v, ps.stencilRefValueExpr, arg, 0xFFu)){
                    cursor.error(attr.line, attr.column, "'stencil_ref' expects an integer 0..255 or constant expression");
                    return false;
                }
                ps.stencilRefValue = static_cast<u8>(v);
            }
            else if(arg.name == "dynamic_stencil_ref"){
                bit = 1u << 7u;
                if(!ParseBoolOrExprAttrArg(arg, exprParser, ps.dynamicStencilRef, ps.dynamicStencilRefExpr)){
                    cursor.error(attr.line, attr.column, "'depth_stencil(dynamic_stencil_ref = ...)' expects 'true', 'false', or a constant expression");
                    return false;
                }
            }
            else if(arg.name == "front_fail"){
                bit = 1u << 8u;
                if(!validateStencilOperation(arg))
                    return false;
                ps.frontFaceStencil.failOp = arg.text;
            }
            else if(arg.name == "front_depth_fail"){
                bit = 1u << 9u;
                if(!validateStencilOperation(arg))
                    return false;
                ps.frontFaceStencil.depthFailOp = arg.text;
            }
            else if(arg.name == "front_pass"){
                bit = 1u << 10u;
                if(!validateStencilOperation(arg))
                    return false;
                ps.frontFaceStencil.passOp = arg.text;
            }
            else if(arg.name == "front_func"){
                bit = 1u << 11u;
                if(!validateComparison(arg))
                    return false;
                ps.frontFaceStencil.stencilFunc = arg.text;
            }
            else if(arg.name == "back_fail"){
                bit = 1u << 12u;
                if(!validateStencilOperation(arg))
                    return false;
                ps.backFaceStencil.failOp = arg.text;
            }
            else if(arg.name == "back_depth_fail"){
                bit = 1u << 13u;
                if(!validateStencilOperation(arg))
                    return false;
                ps.backFaceStencil.depthFailOp = arg.text;
            }
            else if(arg.name == "back_pass"){
                bit = 1u << 14u;
                if(!validateStencilOperation(arg))
                    return false;
                ps.backFaceStencil.passOp = arg.text;
            }
            else if(arg.name == "back_func"){
                bit = 1u << 15u;
                if(!validateComparison(arg))
                    return false;
                ps.backFaceStencil.stencilFunc = arg.text;
            }
            else{
                cursor.error(attr.line, attr.column, "unknown named argument in '[depth_stencil(...)]'");
                return false;
            }
            if((seenMask & bit) != 0u){
                cursor.error(attr.line, attr.column, "duplicate argument in '[depth_stencil(...)]'");
                return false;
            }
            seenMask |= bit;
        }
        ps.hasDepthStencil = true;
        return true;
    }

    if(attr.name == KeywordSemantics::s_Blend){
        if(attr.arguments.empty()){
            cursor.error(attr.line, attr.column, "'[blend(...)]' requires at least one named argument");
            return false;
        }
        GpuPipelineBlendTargetState bt;
        u32 seenMask = 0u;
        for(const ParsedAttributeArg& arg : attr.arguments){
            if(arg.name.empty()){
                cursor.error(attr.line, attr.column, "'[blend(...)]' requires named arguments (e.g. 'target = 0, enable = true')");
                return false;
            }
            u32 bit = 0u;
            if(arg.name == "target"){
                bit = 1u << 0u;
                if(!ParseU32OrExprAttrArg(exprParser, bt.targetIndex, bt.targetIndexExpr, arg, s_MaxGpuRenderTargets - 1u)){
                    cursor.error(attr.line, attr.column, "'blend(target = ...)' expects integer 0..7 or constant expression");
                    return false;
                }
            }
            else if(arg.name == "enable"){
                bit = 1u << 1u;
                if(!ParseBoolOrExprAttrArg(arg, exprParser, bt.blendEnable, bt.blendEnableExpr)){
                    cursor.error(attr.line, attr.column, "'blend(enable = ...)' expects 'true', 'false', or a constant expression");
                    return false;
                }
            }
            else if(arg.name == "src"){
                bit = 1u << 2u;
                if(!IsNonemptyStringArgument(arg) || !BuiltinTypeSemantics::IsValidRhiBlendFactor(arg.text)){
                    cursor.error(attr.line, attr.column, "invalid RHI BlendFactor in '[blend(src = ...)]'");
                    return false;
                }
                bt.srcBlend = arg.text;
            }
            else if(arg.name == "dst"){
                bit = 1u << 3u;
                if(!IsNonemptyStringArgument(arg) || !BuiltinTypeSemantics::IsValidRhiBlendFactor(arg.text)){
                    cursor.error(attr.line, attr.column, "invalid RHI BlendFactor in '[blend(dst = ...)]'");
                    return false;
                }
                bt.destBlend = arg.text;
            }
            else if(arg.name == "op"){
                bit = 1u << 4u;
                if(!IsNonemptyStringArgument(arg) || !BuiltinTypeSemantics::IsValidRhiBlendOp(arg.text)){
                    cursor.error(attr.line, attr.column, "invalid RHI BlendOp in '[blend(op = ...)]'");
                    return false;
                }
                bt.blendOp = arg.text;
            }
            else if(arg.name == "src_alpha"){
                bit = 1u << 5u;
                if(!IsNonemptyStringArgument(arg) || !BuiltinTypeSemantics::IsValidRhiBlendFactor(arg.text)){
                    cursor.error(attr.line, attr.column, "invalid RHI BlendFactor in '[blend(src_alpha = ...)]'");
                    return false;
                }
                bt.srcBlendAlpha = arg.text;
            }
            else if(arg.name == "dst_alpha"){
                bit = 1u << 6u;
                if(!IsNonemptyStringArgument(arg) || !BuiltinTypeSemantics::IsValidRhiBlendFactor(arg.text)){
                    cursor.error(attr.line, attr.column, "invalid RHI BlendFactor in '[blend(dst_alpha = ...)]'");
                    return false;
                }
                bt.destBlendAlpha = arg.text;
            }
            else if(arg.name == "op_alpha"){
                bit = 1u << 7u;
                if(!IsNonemptyStringArgument(arg) || !BuiltinTypeSemantics::IsValidRhiBlendOp(arg.text)){
                    cursor.error(attr.line, attr.column, "invalid RHI BlendOp in '[blend(op_alpha = ...)]'");
                    return false;
                }
                bt.blendOpAlpha = arg.text;
            }
            else if(arg.name == "mask"){
                bit = 1u << 8u;
                const auto mask = IsNonemptyStringArgument(arg) ? BuiltinTypeSemantics::TryParseRhiColorMask(arg.text) : MakeUnexpected(Failure{});
                if(!mask){
                    cursor.error(attr.line, attr.column, "invalid RHI ColorMask in '[blend(mask = ...)]'");
                    return false;
                }
                bt.colorMask = *mask;
            }
            else if(arg.name == "alpha_to_coverage"){
                bit = 1u << 9u;
                if(!ParseBoolOrExprAttrArg(arg, exprParser, bt.alphaToCoverageEnable, bt.alphaToCoverageEnableExpr)){
                    cursor.error(attr.line, attr.column, "'blend(alpha_to_coverage = ...)' expects 'true', 'false', or a constant expression");
                    return false;
                }
                bt.hasAlphaToCoverageEnable = true;
            }
            else{
                cursor.error(attr.line, attr.column, "unknown named argument in '[blend(...)]'");
                return false;
            }
            if((seenMask & bit) != 0u){
                cursor.error(attr.line, attr.column, "duplicate argument in '[blend(...)]'");
                return false;
            }
            seenMask |= bit;
        }
        if(!bt.targetIndexExpr){
            for(const GpuPipelineBlendTargetState& prev : ps.blendTargets){
                if(!prev.targetIndexExpr && prev.targetIndex == bt.targetIndex){
                    cursor.error(attr.line, attr.column, "duplicate '[blend(target = ...)]' render target index on the same pipeline");
                    return false;
                }
            }
        }
        if(bt.hasAlphaToCoverageEnable){
            if(bt.alphaToCoverageEnableExpr){
                ps.alphaToCoverageEnableExpr = bt.alphaToCoverageEnableExpr;
            }
            else{
                if(seenAlphaToCoverage && expectedAlphaToCoverage != bt.alphaToCoverageEnable){
                    cursor.error(attr.line, attr.column, "conflicting 'alpha_to_coverage' values across '[blend(...)]' attributes");
                    return false;
                }
                seenAlphaToCoverage = true;
                expectedAlphaToCoverage = bt.alphaToCoverageEnable;
                ps.alphaToCoverageEnable = bt.alphaToCoverageEnable;
            }
        }
        ps.blendTargets.push_back(bt);
        ps.hasBlend = true;
        return true;
    }

    if(attr.name == KeywordSemantics::s_RtFormats){
        if(ps.hasRtFormats){
            cursor.error(attr.line, attr.column, "duplicate '[rt_formats(...)]' attribute on gpu_pipeline");
            return false;
        }
        if(attr.arguments.empty() || attr.arguments.size() > s_MaxGpuRenderTargets || AttributeParser::HasNamedArguments(attr)){
            cursor.error(attr.line, attr.column, "'[rt_formats(...)]' expects 1 to 8 color format string literals");
            return false;
        }
        for(const ParsedAttributeArg& arg : attr.arguments){
            if(!IsNonemptyStringArgument(arg) || !BuiltinTypeSemantics::IsValidRhiColorFormat(arg.text)){
                cursor.error(attr.line, attr.column, "invalid RHI color Format in '[rt_formats(...)]'");
                return false;
            }
            ps.rtFormats.push_back(arg.text);
        }
        ps.hasRtFormats = true;
        ps.hasDeclaredFramebufferInfo = true;
        return true;
    }

    if(attr.name == KeywordSemantics::s_DepthFormat){
        if(ps.hasDepthFormat){
            cursor.error(attr.line, attr.column, "duplicate '[depth_format(...)]' attribute on gpu_pipeline");
            return false;
        }
        if(attr.arguments.size() != 1u || AttributeParser::HasNamedArguments(attr) || !IsNonemptyStringArgument(attr.arguments[0]) || !BuiltinTypeSemantics::IsValidRhiDepthFormat(attr.arguments[0].text)){
            cursor.error(attr.line, attr.column, "'[depth_format(\"...\")]' expects one valid RHI depth Format string (\"UNKNOWN\", \"D16\", \"D24S8\", \"D32\", \"D32S8\")");
            return false;
        }
        ps.depthFormat = attr.arguments[0].text;
        ps.hasDepthFormat = true;
        ps.hasDeclaredFramebufferInfo = true;
        return true;
    }

    if(attr.name == KeywordSemantics::s_SampleCount){
        if(ps.hasSampleCount){
            cursor.error(attr.line, attr.column, "duplicate '[sample_count(...)]' attribute on gpu_pipeline");
            return false;
        }
        u32 sc = 0u;
        if(attr.arguments.size() != 1u || AttributeParser::HasNamedArguments(attr) || !ParseU32OrExprAttrArg(exprParser, sc, ps.sampleCountExpr, attr.arguments[0])){
            cursor.error(attr.line, attr.column, "'[sample_count(N)]' expects one of 1, 2, 4, 8, or 16, or a constant expression");
            return false;
        }
        if(!ps.sampleCountExpr && (sc != 1u && sc != 2u && sc != 4u && sc != 8u && sc != 16u)){
            cursor.error(attr.line, attr.column, "'[sample_count(N)]' expects one of 1, 2, 4, 8, or 16");
            return false;
        }
        ps.sampleCount = sc;
        ps.hasSampleCount = true;
        ps.hasDeclaredFramebufferInfo = true;
        return true;
    }

    if(attr.name == KeywordSemantics::s_RayTracing){
        if(ps.hasRayTracing){
            cursor.error(attr.line, attr.column, "duplicate '[ray_tracing(...)]' attribute on gpu_pipeline");
            return false;
        }
        if(attr.arguments.empty()){
            cursor.error(attr.line, attr.column, "'[ray_tracing(...)]' requires at least one named argument");
            return false;
        }
        u32 seenMask = 0u;
        for(const ParsedAttributeArg& arg : attr.arguments){
            if(arg.name.empty()){
                cursor.error(attr.line, attr.column, "'[ray_tracing(...)]' requires named arguments (e.g. 'max_recursion_depth = 2')");
                return false;
            }
            u32 bit = 0u;
            if(arg.name == "max_payload_size"){
                cursor.error(attr.line, attr.column, "'ray_tracing(max_payload_size = ...)' is prohibited in adhd; max payload size is decided automatically from ray-tracing shader payload types");
                return false;
            }
            else if(arg.name == "max_attribute_size"){
                cursor.error(attr.line, attr.column, "'ray_tracing(max_attribute_size = ...)' is prohibited in adhd; max attribute size is decided automatically from ray-tracing intersection attribute types");
                return false;
            }
            else if(arg.name == "max_recursion_depth"){
                bit = 1u << 2u;
                if(!ParseU32OrExprAttrArg(exprParser, ps.maxRecursionDepth, ps.maxRecursionDepthExpr, arg)){
                    cursor.error(attr.line, attr.column, "'ray_tracing(max_recursion_depth = ...)' expects unsigned integer or constant expression");
                    return false;
                }
            }
            else if(arg.name == "allow_opacity_micromaps"){
                bit = 1u << 3u;
                if(!ParseBoolOrExprAttrArg(arg, exprParser, ps.allowOpacityMicromaps, ps.allowOpacityMicromapsExpr)){
                    cursor.error(attr.line, attr.column, "'ray_tracing(allow_opacity_micromaps = ...)' expects 'true', 'false', or a constant expression");
                    return false;
                }
            }
            else if(arg.name == "allow_cluster_as"){
                bit = 1u << 4u;
                if(!ParseBoolOrExprAttrArg(arg, exprParser, ps.allowClusterAccelerationStructures, ps.allowClusterAccelerationStructuresExpr)){
                    cursor.error(attr.line, attr.column, "'ray_tracing(allow_cluster_as = ...)' expects 'true', 'false', or a constant expression");
                    return false;
                }
            }
            else if(arg.name == "allow_spheres"){
                bit = 1u << 5u;
                if(!ParseBoolOrExprAttrArg(arg, exprParser, ps.allowSpheres, ps.allowSpheresExpr)){
                    cursor.error(attr.line, attr.column, "'ray_tracing(allow_spheres = ...)' expects 'true', 'false', or a constant expression");
                    return false;
                }
            }
            else if(arg.name == "allow_lss"){
                bit = 1u << 6u;
                if(!ParseBoolOrExprAttrArg(arg, exprParser, ps.allowLinearSweptSpheres, ps.allowLinearSweptSpheresExpr)){
                    cursor.error(attr.line, attr.column, "'ray_tracing(allow_lss = ...)' expects 'true', 'false', or a constant expression");
                    return false;
                }
            }
            else{
                cursor.error(attr.line, attr.column, "unknown named argument in '[ray_tracing(...)]'");
                return false;
            }
            if((seenMask & bit) != 0u){
                cursor.error(attr.line, attr.column, "duplicate argument in '[ray_tracing(...)]'");
                return false;
            }
            seenMask |= bit;
        }
        ps.hasRayTracing = true;
        return true;
    }

    if(attr.name == KeywordSemantics::s_RayHitGroup){
        if(attr.arguments.empty()){
            cursor.error(attr.line, attr.column, "'[ray_hit_group(...)]' requires at least one named argument");
            return false;
        }
        GpuPipelineRayHitGroupState hg;
        hg.span = SourceSpan{ attr.line, attr.column, decl.span.fileIndex };
        u32 seenMask = 0u;
        for(const ParsedAttributeArg& arg : attr.arguments){
            if(arg.name.empty()){
                cursor.error(attr.line, attr.column, "'[ray_hit_group(...)]' requires named arguments (e.g. 'name = \"hitGroup\"')");
                return false;
            }
            u32 bit = 0u;
            if(arg.name == "name"){
                bit = 1u << 0u;
                if(!IsNonemptyStringArgument(arg)){
                    cursor.error(attr.line, attr.column, "'ray_hit_group(name = ...)' expects a non-empty string literal");
                    return false;
                }
                hg.exportName = arg.text;
            }
            else if(arg.name == "closest_hit"){
                bit = 1u << 1u;
                if(IsNonemptyStringArgument(arg)){
                    hg.closestHitMethod = arg.text;
                    hg.hasClosestHit = true;
                }
                else if(!ParseBoolOrExprAttrArg(arg, exprParser, hg.hasClosestHit, hg.closestHitExpr)){
                    cursor.error(attr.line, attr.column, "'ray_hit_group(closest_hit = ...)' expects 'true', 'false', a method name string, or a constant expression");
                    return false;
                }
            }
            else if(arg.name == "any_hit"){
                bit = 1u << 2u;
                if(IsNonemptyStringArgument(arg)){
                    hg.anyHitMethod = arg.text;
                    hg.hasAnyHit = true;
                }
                else if(!ParseBoolOrExprAttrArg(arg, exprParser, hg.hasAnyHit, hg.anyHitExpr)){
                    cursor.error(attr.line, attr.column, "'ray_hit_group(any_hit = ...)' expects 'true', 'false', a method name string, or a constant expression");
                    return false;
                }
            }
            else if(arg.name == "intersection"){
                bit = 1u << 3u;
                if(IsNonemptyStringArgument(arg)){
                    hg.intersectionMethod = arg.text;
                    hg.hasIntersection = true;
                }
                else if(!ParseBoolOrExprAttrArg(arg, exprParser, hg.hasIntersection, hg.intersectionExpr)){
                    cursor.error(attr.line, attr.column, "'ray_hit_group(intersection = ...)' expects 'true', 'false', a method name string, or a constant expression");
                    return false;
                }
            }
            else if(arg.name == "procedural"){
                cursor.error(attr.line, attr.column, "'ray_hit_group(procedural = ...)' is prohibited in adhd; procedural hit-group flag is decided automatically from 'intersection = true'");
                return false;
            }
            else{
                cursor.error(attr.line, attr.column, "unknown named argument in '[ray_hit_group(...)]'");
                return false;
            }
            if((seenMask & bit) != 0u){
                cursor.error(attr.line, attr.column, "duplicate argument in '[ray_hit_group(...)]'");
                return false;
            }
            seenMask |= bit;
        }
        ps.rayHitGroups.push_back(hg);
        return true;
    }

    if(attr.name == KeywordSemantics::s_UseStage){
        if(attr.arguments.empty() || attr.arguments.size() > 2u){
            cursor.error(attr.line, attr.column, "'[use_stage(TargetPipeline[, \"stage\"])]' expects 1 or 2 arguments");
            return false;
        }
        const ParsedAttributeArg& targetArg = attr.arguments[0];
        if(!targetArg.name.empty() || targetArg.kind != TokenType::Identifier || targetArg.text.empty()){
            cursor.error(attr.line, attr.column, "'[use_stage(TargetPipeline[, \"stage\"])]' expects a pipeline type name as its first argument");
            return false;
        }
        MStringView stageName;
        if(attr.arguments.size() == 2u){
            const ParsedAttributeArg& stageArg = attr.arguments[1];
            if(!stageArg.name.empty() || !IsNonemptyStringArgument(stageArg)){
                cursor.error(attr.line, attr.column, "'[use_stage(TargetPipeline, \"stage\")]' expects a shader stage string literal as its second argument");
                return false;
            }
            stageName = stageArg.text;
            if(!SymbolTable::IsValidShaderStageName(stageName) || stageName == "compute"){
                cursor.error(attr.line, attr.column, "'[use_stage(...)]' specifies an unsupported or non-borrowable shader stage (cannot borrow 'compute')");
                return false;
            }
        }
        ClassDecl::GpuPipelineStageBorrow borrow;
        borrow.targetPipelineName = targetArg.text;
        borrow.explicitStageName = stageName;
        borrow.span = SourceSpan{ attr.line, attr.column, decl.span.fileIndex };
        decl.borrowedStages.push_back(borrow);
        return true;
    }

    return false;
}


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


ClassDecl* DeclParser::parseClassDecl(const SourceSpan span, const Span<const ParsedAttribute> attributes, const b8 isExtern, const b8 isImported){
    if(!validateAttributeDuplicates(attributes))
        return nullptr;
    if(!m_cursor.check(TokenType::Identifier)){
        m_cursor.errorExpected("expected class name");
        return nullptr;
    }

    ClassDecl* decl = AllocateAstNode<ClassDecl>(m_cursor.arena());
    decl->name = m_cursor.current().text;
    decl->span = span;
    decl->isImported = isImported || isExtern;
    decl->isExtern = isExtern;
    m_cursor.advance();

    b8 seenExplicitArena = false;
    SourceSpan explicitArenaSpan{};
    b8 seenExplicitReflect = false;
    SourceSpan explicitReflectSpan{};
    const ParsedAttribute* pipelineAttr = nullptr;
    b8 seenPipelineStateAttr = false;
    SourceSpan firstPipelineStateAttrSpan{};
    b8 seenBlendAlphaToCoverage = false;
    b8 expectedBlendAlphaToCoverage = false;
    ExternBindingAttrs extAttrs;
    ShaderCookAttrs classCookAttrs(m_cursor.arena());
    for(const ParsedAttribute& attr : attributes){
        b8 matchedAttr = false;
        if(!tryParseExternAttribute(attr, isExtern, extAttrs, matchedAttr))
            return nullptr;
        if(!matchedAttr && !isExtern && ShaderMetadataExtractor::IsShaderCookAttributeName(attr.name)){
            const auto cookAttribute = ShaderMetadataExtractor::ParseCookAttribute(attr, m_reservedShaderDefines, m_cursor.arena(), classCookAttrs);
            if(!cookAttribute){
                m_cursor.error(attr.line, attr.column, cookAttribute.error());
                return nullptr;
            }
            matchedAttr = *cookAttribute;
        }
        struct ClassFlagAttrDesc{
            MStringView attrName;
            b8 ClassDecl::* field;
            b8 isExplicitArena;
            b8 isExplicitReflect;
        };
        static constexpr Array<ClassFlagAttrDesc, 4> s_ClassFlagAttrs = {{
            { .attrName = "serialize",  .field = &ClassDecl::isSerialize,  .isExplicitArena = false, .isExplicitReflect = false },
            { .attrName = "extensible", .field = &ClassDecl::isExtensible, .isExplicitArena = false, .isExplicitReflect = false },
            { .attrName = "reflect",    .field = &ClassDecl::isReflect,    .isExplicitArena = false, .isExplicitReflect = true  },
            { .attrName = "arena",      .field = &ClassDecl::isArenaOwner, .isExplicitArena = true,  .isExplicitReflect = false },
        }};
        if(!matchedAttr && !isExtern && attr.arguments.empty()){
            for(const ClassFlagAttrDesc& entry : s_ClassFlagAttrs){
                if(attr.name == entry.attrName){
                    if(!entry.isExplicitReflect)
                        decl->*(entry.field) = true;
                    if(entry.isExplicitArena){
                        seenExplicitArena = true;
                        explicitArenaSpan = { attr.line, attr.column };
                    }
                    if(entry.isExplicitReflect){
                        seenExplicitReflect = true;
                        explicitReflectSpan = { attr.line, attr.column };
                    }
                    matchedAttr = true;
                    break;
                }
            }
        }
        struct ClassStringAttrDesc{
            MStringView attrName;
            MStringView ClassDecl::* field;
            b8 impliesArena;
            b8 impliesReflect;
            MStringView argErrorMessage;
        };
        static constexpr Array<ClassStringAttrDesc, 3> s_ClassStringAttrs = {{
            { .attrName = "asset",     .field = &ClassDecl::assetTypeName,     .impliesArena = true, .impliesReflect = true,  .argErrorMessage = "'[asset(\"...\")]' requires a single string literal argument"     },
            { .attrName = "system",    .field = &ClassDecl::systemTypeName,    .impliesArena = true, .impliesReflect = false, .argErrorMessage = "'[system(\"...\")]' requires a single string literal argument"    },
            { .attrName = "component", .field = &ClassDecl::componentTypeName, .impliesArena = true, .impliesReflect = true,  .argErrorMessage = "'[component(\"...\")]' requires a single string literal argument" },
        }};
        if(!matchedAttr && !isExtern && attr.name == "logic"){
            if(decl->isLogic || attr.arguments.size() != 1u || AttributeParser::HasNamedArguments(attr) || !__hidden_adhd_decl_parser_class::IsNonemptyStringArgument(attr.arguments[0])){
                m_cursor.error(attr.line, attr.column, "'[logic(\"nickname\")]' requires a single non-empty string literal nickname and may appear once on an authored class");
                return nullptr;
            }
            decl->logicTypeName = attr.arguments[0].text;
            decl->isLogic = true;
            decl->isArenaOwner = true;
            decl->isReflect = true;
            matchedAttr = true;
        }
        if(!matchedAttr && !isExtern && attr.name == "subsystem"){
            if(decl->isSubsystem || attr.arguments.size() != 1u || AttributeParser::HasNamedArguments(attr) || !__hidden_adhd_decl_parser_class::IsNonemptyStringArgument(attr.arguments[0])){
                m_cursor.error(attr.line, attr.column, "'[subsystem(\"nickname\")]' requires a single non-empty string literal nickname and may appear once on an authored class");
                return nullptr;
            }
            decl->subsystemTypeName = attr.arguments[0].text;
            decl->isSubsystem = true;
            decl->isArenaOwner = true;
            decl->isReflect = true;
            matchedAttr = true;
        }
        if(!matchedAttr && !isExtern && attr.name == "subsystem_depends"){
            if(attr.arguments.empty() || AttributeParser::HasNamedArguments(attr)){
                m_cursor.error(attr.line, attr.column, "'[subsystem_depends(\"...\")]' requires one or more parent subsystem nickname string literals");
                return nullptr;
            }
            for(const ParsedAttributeArg& arg : attr.arguments){
                if(!__hidden_adhd_decl_parser_class::IsNonemptyStringArgument(arg)){
                    m_cursor.error(attr.line, attr.column, "'[subsystem_depends(\"...\")]' arguments must be non-empty string literals");
                    return nullptr;
                }
                const MStringView parentName = arg.text;
                if(ContainsStringView(decl->subsystemParentTypeNames, parentName)){
                    m_cursor.error(attr.line, attr.column, "duplicate parent subsystem nickname in '[subsystem_depends(...)]'");
                    return nullptr;
                }
                decl->subsystemParentTypeNames.push_back(parentName);
            }
            matchedAttr = true;
        }
        if(!matchedAttr){
            for(const ClassStringAttrDesc& entry : s_ClassStringAttrs){
                if(attr.name == entry.attrName){
                    if(attr.name == "component"){
                        if(attr.arguments.empty() || attr.arguments.size() > 2u || attr.arguments[0].kind != TokenType::StringLiteral){
                            m_cursor.error(attr.line, attr.column, "'[component(\"...\")]' requires a string literal argument and optional 'multiple' flag");
                            return nullptr;
                        }
                        if(attr.arguments.size() == 2u){
                            if(attr.arguments[1].kind != TokenType::Identifier || attr.arguments[1].text != "multiple"){
                                m_cursor.error(attr.line, attr.column, "unsupported second argument to '[component(...)]'; expected 'multiple'");
                                return nullptr;
                            }
                            decl->componentAllowsMultiple = true;
                        }
                    }
                    else if(attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::StringLiteral){
                        m_cursor.error(attr.line, attr.column, entry.argErrorMessage);
                        return nullptr;
                    }
                    decl->*(entry.field) = attr.arguments[0].text;
                    if(entry.impliesArena)
                        decl->isArenaOwner = true;
                    if(entry.impliesReflect)
                        decl->isReflect = true;
                    matchedAttr = true;
                    break;
                }
            }
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_Friend){
            if(isExtern || !decl->friendClasses.empty() || attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[friend(...)]' requires one list of peer class names on an authored class");
                return nullptr;
            }
            for(const ParsedAttributeArg& peer : attr.arguments){
                if(peer.kind != TokenType::Identifier || peer.text == decl->name || ContainsStringView(decl->friendClasses, peer.text)){
                    m_cursor.error(attr.line, attr.column, "'[friend(...)]' requires distinct peer class names");
                    return nullptr;
                }
                decl->friendClasses.push_back(peer.text);
            }
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_RecordAlign){
            const b8 validArgument = !isExtern && !decl->recordAlignment && attr.arguments.size() == 1u && attr.arguments[0].kind == TokenType::IntegerLiteral;
            const u64 alignment = validArgument ? LiteralDecoder::TryParseUnsignedIntegerLiteral(attr.arguments[0].text).value_or(0u) : 0u;
            if(!alignment || (alignment & (alignment - 1u)) || alignment > Limit<usize>::s_Max){
                m_cursor.error(attr.line, attr.column, "align requires one power-of-two alignment on an ordinary class");
                return nullptr;
            }
            decl->recordAlignment = static_cast<usize>(alignment);
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_GpuPipeline){
            if(isExtern || pipelineAttr || !attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[gpu_pipeline]' takes no arguments and may appear once on an authored class");
                return nullptr;
            }
            pipelineAttr = &attr;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_CpuThreshold){
            if(isExtern){
                m_cursor.error(attr.line, attr.column, "'[cpu_threshold(...)]' on classes is only permitted on an authored '[gpu_pipeline]'");
                return nullptr;
            }
            const auto threshold = ShaderMetadataExtractor::ParseCpuThresholdAttribute(attr, decl->hasGpuCpuThreshold, m_exprParser);
            if(!threshold){
                m_cursor.error(attr.line, attr.column, threshold.error());
                return nullptr;
            }
            decl->gpuCpuThresholdExpr = &threshold->expression;
            decl->gpuCpuThresholdParallel = threshold->parallel;
            decl->hasGpuCpuThreshold = true;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_NoParamSpill){
            m_cursor.error(attr.line, attr.column, KeywordSemantics::s_RetiredNoParamSpillError);
            return nullptr;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_MaterialConstant){
            if(isExtern || decl->isMaterialConstant || !attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[material_constant]' takes no arguments and may appear once on an authored class");
                return nullptr;
            }
            decl->isMaterialConstant = true;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_MaterialMutable){
            if(isExtern || decl->isMaterialMutable || !attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[material_mutable]' takes no arguments and may appear once on an authored class");
                return nullptr;
            }
            decl->isMaterialMutable = true;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_MaterialInterface){
            m_cursor.error(attr.line, attr.column, "'[material_interface]' is retired; material interfaces are inferred from public material block fields");
            return nullptr;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_MaterialContext){
            if(isExtern || decl->isMaterialContext || !attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[material_context]' takes no arguments and may appear once on an authored class");
                return nullptr;
            }
            decl->isMaterialContext = true;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_MaterialInstance){
            if(isExtern || decl->isMaterialInstance || !attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[material_instance]' takes no arguments and may appear once on an authored class");
                return nullptr;
            }
            decl->isMaterialInstance = true;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == "slang_struct"){
            m_cursor.error(attr.line, attr.column, "'[slang_struct]' attribute is prohibited in adhd; plain-data C++ 'extern class' types are automatically materialized as Slang structs when used on GPU");
            return nullptr;
        }
        if(!matchedAttr && (
            attr.name == KeywordSemantics::s_Topology
            || attr.name == KeywordSemantics::s_Raster
            || attr.name == KeywordSemantics::s_DepthStencil
            || attr.name == KeywordSemantics::s_Blend
            || attr.name == KeywordSemantics::s_RtFormats
            || attr.name == KeywordSemantics::s_DepthFormat
            || attr.name == KeywordSemantics::s_SampleCount
            || attr.name == KeywordSemantics::s_RayTracing
            || attr.name == KeywordSemantics::s_RayHitGroup
            || attr.name == KeywordSemantics::s_UseStage
        )){
            if(!__hidden_adhd_decl_parser_class::ParsePipelineStateClassAttribute(attr, *decl, seenBlendAlphaToCoverage, expectedBlendAlphaToCoverage, m_cursor, m_exprParser))
                return nullptr;
            if(!seenPipelineStateAttr){
                seenPipelineStateAttr = true;
                firstPipelineStateAttrSpan = { attr.line, attr.column, span.fileIndex };
            }
            matchedAttr = true;
        }
        if(!matchedAttr && !isExtern && !tryMatchCustomAttribute(attr, AttributeTargetMask::Class, decl->customAttributes, matchedAttr))
            return nullptr;
        if(!matchedAttr){
            m_cursor.error(attr.line, attr.column, "unsupported attribute on class; expected 'align(alignment)', 'friend(...)', 'serialize', 'reflect', 'arena', 'extensible', 'logic(\"...\")', 'subsystem(\"...\")', 'subsystem_depends(\"...\")', 'gpu_pipeline', pipeline state attributes, 'material_*', 'asset(\"...\")', 'system(\"...\")', or 'component(\"...\")'");
            return nullptr;
        }
    }
    ApplyExternBindingAttrs(*decl, extAttrs);
    if(!isExtern){
        if(!decl->subsystemParentTypeNames.empty() && !decl->isSubsystem){
            m_cursor.error(span.line, span.column, "'[subsystem_depends(\"...\")]' may only be used on a '[subsystem]' class");
            return nullptr;
        }
        if(seenExplicitArena && (decl->isLogic || decl->isSubsystem || !decl->assetTypeName.empty() || !decl->systemTypeName.empty() || !decl->componentTypeName.empty())){
            m_cursor.error(explicitArenaSpan.line, explicitArenaSpan.column, "'arena' attribute is prohibited on 'logic', 'subsystem', 'asset', 'system', and 'component' classes; arena ownership is decided automatically by the adhd compiler");
            return nullptr;
        }
        if(seenExplicitReflect && (decl->isSerialize || decl->isLogic || decl->isSubsystem || !decl->assetTypeName.empty() || !decl->componentTypeName.empty())){
            m_cursor.error(explicitReflectSpan.line, explicitReflectSpan.column, "'reflect' attribute is prohibited on 'serialize', 'logic', 'subsystem', 'asset', and 'component' classes; reflection is decided automatically by the adhd compiler");
            return nullptr;
        }
    }

    if(m_cursor.check(TokenType::Less)){
        if(!m_typeParser.parseTemplateParamList(decl->templateParams))
            return nullptr;
    }

    if(!parseColonTypeList(decl->implementedInterfaces, "expected implemented interface name after ':'", true))
        return nullptr;

    if(!isExtern || !m_cursor.match(TokenType::Semicolon)){
        if(!m_cursor.expect(TokenType::LeftBrace, "expected '{' to start class body"))
            return nullptr;
        while(!m_cursor.check(TokenType::RightBrace) && !m_cursor.check(TokenType::EndOfFile)){
            if(!parseClassMember(*decl))
                return nullptr;
        }
        if(!m_cursor.expect(TokenType::RightBrace, "expected '}' to close class declaration"))
            return nullptr;
        while(m_cursor.match(TokenType::Semicolon)){}
    }

    if(seenExplicitReflect){
        if(decl->isReflect){
            m_cursor.error(explicitReflectSpan.line, explicitReflectSpan.column, "'[reflect]' is redundant on a class with a reflected member");
            return nullptr;
        }
        decl->isReflect = true;
    }

    if(!isExtern && (seenPipelineStateAttr || classCookAttrs.hasAnyCookAttr || decl->hasGpuCpuThreshold)){
        if(!decl->borrowedStages.empty())
            decl->isGpuPipeline = true;
        for(const MethodDecl* method : decl->methods){
            if(method->access == AccessSpecifier::Public && SymbolTable::IsValidShaderStageName(method->name)){
                decl->isGpuPipeline = true;
                break;
            }
        }
    }
    if(pipelineAttr){
        if(decl->isGpuPipeline){
            m_cursor.error(pipelineAttr->line, pipelineAttr->column, "'[gpu_pipeline]' is prohibited when shader attributes already identify a pipeline");
            return nullptr;
        }
        decl->isGpuPipeline = true;
    }
    if(seenPipelineStateAttr && (isExtern || !decl->isGpuPipeline)){
        m_cursor.error(firstPipelineStateAttrSpan.line, firstPipelineStateAttrSpan.column, "pipeline state attributes are only allowed on '[gpu_pipeline]' classes");
        return nullptr;
    }
    if(decl->hasGpuCpuThreshold && !decl->isGpuPipeline){
        m_cursor.error(span.line, span.column, "'[cpu_threshold(...)]' on classes is only permitted on '[gpu_pipeline]'");
        return nullptr;
    }
    if(classCookAttrs.hasAnyCookAttr){
        const auto cookValidation = ShaderMetadataExtractor::ValidateCookAttributes(classCookAttrs, decl->isGpuPipeline);
        if(!cookValidation){
            m_cursor.error(classCookAttrs.cookAttrLine, classCookAttrs.cookAttrColumn, cookValidation.error());
            return nullptr;
        }
        decl->shaderDefines = Move(classCookAttrs.defines);
    }

    if(
        decl->isGpuPipeline
        && (decl->isLogic || decl->isSubsystem || decl->isSerialize || decl->isReflect || decl->isArenaOwner || decl->isExtensible || decl->isMaterialBlock() || decl->isMaterialContext || decl->isMaterialInstance || decl->recordAlignment || !decl->assetTypeName.empty() || !decl->systemTypeName.empty() || !decl->componentTypeName.empty() || !decl->implementedInterfaces.empty())
    ){
        m_cursor.error(span.line, span.column, "'[gpu_pipeline]' cannot be combined with other class roles, alignment, or base interfaces");
        return nullptr;
    }
    if(decl->isMaterialConstant && decl->isMaterialMutable){
        m_cursor.error(span.line, span.column, "'[material_constant]' and '[material_mutable]' are mutually exclusive");
        return nullptr;
    }
    if(
        decl->isMaterialBlock()
        && (decl->isLogic || decl->isSubsystem || decl->isSerialize || decl->isReflect || decl->isArenaOwner || decl->isExtensible || decl->isGpuPipeline || decl->isMaterialContext || decl->isMaterialInstance || decl->recordAlignment || !decl->assetTypeName.empty() || !decl->systemTypeName.empty() || !decl->componentTypeName.empty() || !decl->templateParams.empty() || !decl->implementedInterfaces.empty())
    ){
        m_cursor.error(span.line, span.column, "material attributes cannot be combined with other class roles, templates, alignment, or base interfaces");
        return nullptr;
    }
    if(decl->isMaterialContext && decl->isMaterialInstance){
        m_cursor.error(span.line, span.column, "'[material_context]' and '[material_instance]' are mutually exclusive");
        return nullptr;
    }
    if(
        (decl->isMaterialContext || decl->isMaterialInstance)
        && (decl->isLogic || decl->isSubsystem || decl->isSerialize || decl->isReflect || decl->isArenaOwner || decl->isExtensible || decl->isGpuPipeline || !decl->assetTypeName.empty() || !decl->systemTypeName.empty() || !decl->componentTypeName.empty() || !decl->templateParams.empty() || !decl->implementedInterfaces.empty())
    ){
        m_cursor.error(span.line, span.column, "'[material_context]' and '[material_instance]' cannot be combined with other class roles, templates, or base interfaces");
        return nullptr;
    }

    if(
        decl->isLogic
        && (decl->isSubsystem || decl->isSerialize || decl->isExtensible || decl->isGpuPipeline || decl->isMaterialBlock() || decl->isMaterialContext || decl->isMaterialInstance || decl->recordAlignment || !decl->assetTypeName.empty() || !decl->systemTypeName.empty() || !decl->componentTypeName.empty() || !decl->templateParams.empty())
    ){
        m_cursor.error(span.line, span.column, "'[logic]' cannot be combined with other class roles, '[serialize]', '[extensible]', alignment, or templates");
        return nullptr;
    }

    if(
        decl->isSubsystem
        && (decl->isLogic || decl->isSerialize || decl->isExtensible || decl->isGpuPipeline || decl->isMaterialBlock() || decl->isMaterialContext || decl->isMaterialInstance || decl->recordAlignment || !decl->assetTypeName.empty() || !decl->systemTypeName.empty() || !decl->componentTypeName.empty() || !decl->templateParams.empty())
    ){
        m_cursor.error(span.line, span.column, "'[subsystem]' cannot be combined with other class roles, '[serialize]', '[extensible]', alignment, or templates");
        return nullptr;
    }

    if(decl->recordAlignment && (decl->isLogic || decl->isSubsystem || decl->isArenaOwner || !decl->implementedInterfaces.empty() || !decl->assetTypeName.empty() || !decl->componentTypeName.empty() || !decl->systemTypeName.empty())){
        m_cursor.error(span.line, span.column, "align is only supported on plain value records");
        return nullptr;
    }

    return decl;
}

void DeclParser::parseClassMethodQualifiers(MethodDecl& method){
    while(m_cursor.check(TokenType::Identifier)){
        b8 matched = false;
        for(const MethodQualifierInfo& entry : KeywordSemantics::MethodQualifiers()){
            if(!m_cursor.matchIdentifier(entry.keyword))
                continue;
            b8& flag = (entry.kind == MethodQualifierKind::Const) ? method.isConst : method.isOverride;
            if(flag)
                m_cursor.error(entry.duplicateErrorMessage);
            flag = true;
            matched = true;
            break;
        }
        if(!matched)
            break;
    }
}

b8 DeclParser::parseClassMemberCallableBody(const ClassDecl& ownerClass, const MStringView missingTerminatorMessage, MethodDecl& method){
    (void)ownerClass;
    if(m_cursor.check(TokenType::LeftBrace)){
        if(method.isExtern){
            m_cursor.error(method.span.line, method.span.column, "'extern' methods cannot define a body");
            return false;
        }
        method.hasBody = true;
        return m_stmtParser.parseBlockStatements(method.body);
    }
    return m_cursor.expect(TokenType::Semicolon, missingTerminatorMessage);
}

b8 DeclParser::parseDestructorEmptyParams(const MStringView missingLeftParenMessage){
    if(!m_cursor.expect(TokenType::LeftParen, missingLeftParenMessage))
        return false;
    return m_cursor.expect(TokenType::RightParen, "destructor cannot take parameters");
}

b8 DeclParser::parseConstructorParamsAndRejectInitList(MethodDecl& method){
    if(!m_typeParser.parseParamList(method.params, &method.minArgCount, &method.hasDefaultArgs, &method.isVariadic, method.isExtern, method.isExtern))
        return false;
    if(m_cursor.check(TokenType::Colon)){
        m_cursor.error("C++ constructor initializer lists (': member(...)') are prohibited in adhd; initialize 'this.member' inside the constructor body");
        return false;
    }
    return true;
}

b8 DeclParser::parseMethodParamsAndValidateArity(MethodDecl& method, const SourceSpan span){
    if(!m_typeParser.parseParamList(method.params, &method.minArgCount, &method.hasDefaultArgs, &method.isVariadic, method.isExtern, method.isExtern))
        return false;
    if(method.isOperator){
        const auto arity = OperatorSemantics::ValidateMemberOperatorArity(method.name, method.params.size());
        if(!arity){
            m_cursor.error(span.line, span.column, arity.error());
            return false;
        }
    }
    return true;
}

b8 DeclParser::parseClassMethodOrOperatorTail(
    ClassDecl& classDecl,
    TypeRef* returnType,
    const AccessSpecifier::Enum access,
    const b8 isStatic,
    const b8 isExtern,
    const MStringView name,
    const b8 isOperator,
    MVector<TemplateParamDecl>&& templateParams,
    const Span<const ParsedAttribute> attributes,
    const SourceSpan span,
    const MStringView missingTerminatorMessage
){
    MethodDecl* method = AllocateAstNode<MethodDecl>(m_cursor.arena());
    method->access = access;
    method->ownerClassName = classDecl.name;
    method->templateParams = Move(templateParams);
    method->returnType = returnType;
    method->returnsReference = (returnType && returnType->refMode != ParamPassingMode::None);
    method->name = name;
    method->isOperator = isOperator;
    method->isStatic = isStatic;
    method->isImported = classDecl.isImported || isExtern;
    method->isExtern = isExtern;
    method->allowsCppUnwind = isExtern;
    method->span = span;

    b8 allowPipelineStageAttrs = false;
    if(!isExtern && !isStatic && !isOperator && access == AccessSpecifier::Public){
        allowPipelineStageAttrs = SymbolTable::IsValidShaderStageName(name);
        for(const ParsedAttribute& attr : attributes){
            if(attr.name == KeywordSemantics::s_RayStage)
                allowPipelineStageAttrs = true;
        }
    }
    if(!applyCallableAttributes(*method, attributes, false, allowPipelineStageAttrs))
        return false;
    method->isSlangExtern = method->isSlangExtern || classDecl.isSlangExtern;
    method->isCppExternMember = classDecl.isCppExtern();
    if(method->requiredHeader.empty())
        method->requiredHeader = classDecl.requiredHeader;
    if(method->slangRequiredHeader.empty())
        method->slangRequiredHeader = classDecl.slangRequiredHeader;
    if(method->isReflect){
        if(access == AccessSpecifier::Public){
            m_cursor.error(span.line, span.column, "'reflect' attribute is prohibited on 'public' methods; public methods in reflected classes are reflected automatically");
            return false;
        }
        classDecl.isReflect = true;
    }
    if(!parseMethodParamsAndValidateArity(*method, span))
        return false;
    if(allowPipelineStageAttrs){
        if(HasShaderMethodAttrs(*method) || !method->shaderDefines.empty() || method->hasWaveSize)
            classDecl.isGpuPipeline = true;
        for(const ParamDecl& p : method->params){
            if(HasShaderParamAttrs(p))
                classDecl.isGpuPipeline = true;
            if((p.shaderInterpolationMask & ShaderInterpolationFlags::PerPrimitive) != 0u){
                m_cursor.error(p.span.line, p.span.column, "'[perprimitive]' attribute is prohibited inside '[gpu_pipeline]'; per-primitive fragment input is decided automatically from 'mesh' stage 'OutputPrimitives<T, N>'");
                return false;
            }
        }
    }

    parseClassMethodQualifiers(*method);
    if(!parseClassMemberCallableBody(classDecl, missingTerminatorMessage, *method))
        return false;

    classDecl.methods.push_back(method);
    return true;
}

b8 DeclParser::parseClassMember(ClassDecl& classDecl){
    MVector<ParsedAttribute> attributes(m_cursor.arena());
    if(!AttributeParser::ParseOptionalList(m_cursor, attributes, true))
        return false;
    if(!validateAttributeDuplicates(attributes))
        return false;

    const SourceSpan span{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};

    AccessSpecifier::Enum access = AccessSpecifier::None;
    if(m_cursor.check(TokenType::Identifier)){
        access = KeywordSemantics::ParseAccessSpecifierKeyword(m_cursor.current().text);
        if(access != AccessSpecifier::None)
            m_cursor.advance();
    }

    if(access != AccessSpecifier::None && m_cursor.check(TokenType::Colon)){
        m_cursor.error("C++-style 'public:' section labels are prohibited in adhd; write the access specifier on each member");
        return false;
    }

    const b8 isMemberStatic = classDecl.isExtern && m_cursor.matchIdentifier(KeywordSemantics::s_Static);
    const b8 isMemberExtern = classDecl.isExtern;
    if(classDecl.isExtern && m_cursor.checkIdentifier(KeywordSemantics::s_Extern)){
        m_cursor.error("redundant 'extern' keyword is prohibited on members inside an 'extern class'");
        return false;
    }

    if(m_cursor.check(TokenType::Identifier)){
        const MStringView prohibitedErr = KeywordSemantics::FindProhibitedMemberKeywordError(m_cursor.current().text, false);
        if(!prohibitedErr.empty()){
            m_cursor.error(prohibitedErr);
            return false;
        }
    }
    if(m_cursor.check(TokenType::Identifier) && KeywordSemantics::IsNestedTypeKeyword(m_cursor.current().text, true)){
        m_cursor.error("nested type declarations inside a class are prohibited in adhd");
        return false;
    }
    if(!classDecl.isExtern && access == AccessSpecifier::None && m_cursor.checkIdentifier(KeywordSemantics::s_Const)){
        m_cursor.error("put the access specifier ('public', 'private', 'protected') before 'const' on class members");
        return false;
    }
    if(access == AccessSpecifier::None){
        if(classDecl.isExtern)
            access = AccessSpecifier::Public;
        else{
            m_cursor.error("every class member in adhd must explicitly specify 'public', 'private', or 'protected'");
            return false;
        }
    }

    const b8 isMemberConst = m_cursor.matchIdentifier(KeywordSemantics::s_Const);

    if(!isMemberStatic && m_cursor.match(TokenType::Tilde)){
        if(isMemberConst){
            m_cursor.error("'const' cannot qualify a constructor or destructor");
            return false;
        }
        if(!m_cursor.checkIdentifier(classDecl.name)){
            m_cursor.errorExpected("expected class name after '~' for destructor");
            return false;
        }
        m_cursor.advance();

        MethodDecl* dtor = AllocateAstNode<MethodDecl>(m_cursor.arena());
        dtor->access = access;
        dtor->isImported = classDecl.isImported || isMemberExtern;
        dtor->isExtern = isMemberExtern;
        dtor->allowsCppUnwind = isMemberExtern;
        dtor->span = span;

        if(!applyCallableAttributes(*dtor, attributes))
            return false;
        dtor->isSlangExtern = dtor->isSlangExtern || classDecl.isSlangExtern;
        dtor->isCppExternMember = classDecl.isCppExtern();
        if(dtor->requiredHeader.empty())
            dtor->requiredHeader = classDecl.requiredHeader;
        if(dtor->slangRequiredHeader.empty())
            dtor->slangRequiredHeader = classDecl.slangRequiredHeader;
        if(!initializeDestructorDecl(classDecl.name, "expected '(' for destructor", *dtor))
            return false;
        if(!parseClassMemberCallableBody(classDecl, "expected '{' or ';' after destructor declaration", *dtor))
            return false;

        classDecl.methods.push_back(dtor);
        return true;
    }

    if(!isMemberStatic && m_cursor.checkIdentifier(classDecl.name)){
        const ParserCursor::Checkpoint cp = m_cursor.save();
        m_cursor.advance();
        if(m_cursor.check(TokenType::LeftParen)){
            if(isMemberConst){
                m_cursor.error("'const' cannot qualify a constructor or destructor");
                return false;
            }
            MethodDecl* ctor = AllocateAstNode<MethodDecl>(m_cursor.arena());
            ctor->access = access;
            ctor->isImported = classDecl.isImported || isMemberExtern;
            ctor->isExtern = isMemberExtern;
            ctor->allowsCppUnwind = isMemberExtern;
            ctor->span = span;

            if(!applyCallableAttributes(*ctor, attributes))
                return false;
            ctor->isSlangExtern = ctor->isSlangExtern || classDecl.isSlangExtern;
            ctor->isCppExternMember = classDecl.isCppExtern();
            if(ctor->requiredHeader.empty())
                ctor->requiredHeader = classDecl.requiredHeader;
            if(ctor->slangRequiredHeader.empty())
                ctor->slangRequiredHeader = classDecl.slangRequiredHeader;
            if(!initializeConstructorDecl(classDecl.name, *ctor))
                return false;
            if(!parseClassMemberCallableBody(classDecl, "expected '{' or ';' after constructor declaration", *ctor))
                return false;

            classDecl.methods.push_back(ctor);
            return true;
        }
        m_cursor.restore(cp);
    }

    if(m_cursor.checkIdentifier(KeywordSemantics::s_Operator)){
        m_cursor.error("implicit type-conversion operators are prohibited in adhd; use 'cast<T>(x)' or an explicit named method");
        return false;
    }

    TypeRef* memberType = m_typeParser.parseType(true, isMemberExtern);
    if(!memberType)
        return false;

    if(isMemberConst && memberType->refMode != ParamPassingMode::None){
        m_cursor.error("duplicate or conflicting reference qualifier ('const'/'mut') on class member");
        return false;
    }

    if(m_cursor.matchIdentifier(KeywordSemantics::s_Operator)){
        if(isMemberConst)
            memberType->refMode = ParamPassingMode::Const;
        MStringView opName;
        if(!parseOperatorName(opName))
            return false;

        MVector<TemplateParamDecl> emptyTemplateParams(m_cursor.arena());
        return parseClassMethodOrOperatorTail(classDecl, memberType, access, isMemberStatic, isMemberExtern, opName, true, Move(emptyTemplateParams), attributes, span, "expected '{' or ';' after operator declaration");
    }

    if(!m_cursor.check(TokenType::Identifier)){
        m_cursor.errorExpected("expected member name");
        return false;
    }

    const MStringView memberName = m_cursor.current().text;
    m_cursor.advance();

    if(m_cursor.check(TokenType::Colon)){
        m_cursor.error("C-style bitfields are prohibited in adhd; use 'flag<SizeType> Name'");
        return false;
    }
    if(m_cursor.check(TokenType::LeftBracket)){
        m_cursor.error(s_ProhibitedCStyleArrayError);
        return false;
    }

    MVector<TemplateParamDecl> methodTemplateParams(m_cursor.arena());
    if(m_cursor.check(TokenType::Less)){
        if(!m_typeParser.parseTemplateParamList(methodTemplateParams))
            return false;
        if(!m_cursor.check(TokenType::LeftParen)){
            m_cursor.error("data members cannot be templated");
            return false;
        }
    }

    if(m_cursor.check(TokenType::LeftParen) && looksLikeCallableParamList(isMemberExtern, false)){
        if(isMemberConst)
            memberType->refMode = ParamPassingMode::Const;
        return parseClassMethodOrOperatorTail(classDecl, memberType, access, isMemberStatic, isMemberExtern, memberName, false, Move(methodTemplateParams), attributes, span, "expected '{' or ';' after method declaration");
    }

    if(isMemberConst && isMemberStatic){
        m_cursor.error("'const' cannot qualify a 'static' extern member");
        return false;
    }

    FieldDecl* field = AllocateAstNode<FieldDecl>(m_cursor.arena());
    field->access = access;
    field->type = memberType;
    field->name = memberName;
    field->span = span;
    field->originalIndex = classDecl.fields.size();
    field->isStatic = isMemberStatic;
    field->isConst = isMemberConst;

    for(const ParsedAttribute& attr : attributes){
        b8 matchedAttr = false;
        struct FieldAttrDesc{
            MStringView attrName;
            b8 FieldDecl::* field;
            b8 impliesClassReflect;
        };
        static constexpr Array<FieldAttrDesc, 2> s_FieldAttrs = {{
            { .attrName = "transient", .field = &FieldDecl::isTransient, .impliesClassReflect = false },
            { .attrName = "reflect",   .field = &FieldDecl::isReflect,   .impliesClassReflect = true  },
        }};
        if(attr.arguments.empty()){
            for(const FieldAttrDesc& entry : s_FieldAttrs){
                if(attr.name == entry.attrName){
                    field->*(entry.field) = true;
                    if(entry.impliesClassReflect)
                        classDecl.isReflect = true;
                    matchedAttr = true;
                    break;
                }
            }
        }
        if(!matchedAttr && !isMemberStatic && attr.arguments.empty() && attr.name == KeywordSemantics::s_GloballyCoherent){
            field->isGloballyCoherent = true;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == "readonly"){
            m_cursor.error(attr.line, attr.column, "'[readonly]' attribute is prohibited in adhd; use 'const' on the field declaration instead");
            return false;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_VertexFormat){
            if(
                isMemberStatic
                || attr.arguments.size() != 1u
                || AttributeParser::HasNamedArguments(attr)
                || !__hidden_adhd_decl_parser_class::IsNonemptyStringArgument(attr.arguments[0])
                || !BuiltinTypeSemantics::TryGetRhiVertexFormatByteSize(attr.arguments[0].text)
            ){
                m_cursor.error(attr.line, attr.column, "'[vertex_format(\"...\")]' expects one valid vertex RHI Format string on a non-static field");
                return false;
            }
            field->vertexFormat = attr.arguments[0].text;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_VertexStream){
            const b8 validArgument = !isMemberStatic && attr.arguments.size() == 1u && !AttributeParser::HasNamedArguments(attr);
            const u32 streamIndex = validArgument ? __hidden_adhd_decl_parser_class::ParseUnsignedU32AttrArg(attr.arguments[0]).value_or(s_MaxGpuVertexStreams) : s_MaxGpuVertexStreams;
            if(streamIndex >= s_MaxGpuVertexStreams){
                m_cursor.error(attr.line, attr.column, "'[vertex_stream(N)]' expects an integer stream index 0..15 on a non-static field");
                return false;
            }
            field->vertexBufferIndex = streamIndex;
            field->hasVertexBufferIndex = true;
            matchedAttr = true;
        }
        if(!matchedAttr && attr.name == KeywordSemantics::s_VertexInstanced){
            if(isMemberStatic || !attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[vertex_instanced]' takes no arguments and is only allowed on non-static fields");
                return false;
            }
            field->isVertexInstanced = true;
            matchedAttr = true;
        }
        if(!matchedAttr){
            const auto parsed = ParseShaderIoAttribute(attr, !isMemberStatic, field->shaderSemantic, field->shaderInterpolationMask);
            if(!parsed){
                m_cursor.error(attr.line, attr.column, parsed.error());
                return false;
            }
            matchedAttr = *parsed;
        }
        if(!matchedAttr && !classDecl.isExtern && !tryMatchCustomAttribute(attr, AttributeTargetMask::Field, field->customAttributes, matchedAttr))
            return false;
        if(!matchedAttr){
            m_cursor.error(attr.line, attr.column, "unsupported attribute on field; expected 'transient', 'reflect', 'semantic(\"...\")', 'vertex_format(\"...\")', 'vertex_stream(N)', 'vertex_instanced', 'globallycoherent', or interpolation qualifier");
            return false;
        }
    }
    if((!field->shaderSemantic.empty() || field->isGloballyCoherent || field->shaderInterpolationMask != 0u || !field->vertexFormat.empty() || field->hasVertexBufferIndex || field->isVertexInstanced) && (field->isReflect || field->isTransient)){
        m_cursor.error(span.line, span.column, "shader field attributes ('semantic', 'vertex_*', 'globallycoherent', interpolation qualifiers) cannot be combined with 'reflect' or 'transient'");
        return false;
    }
    if(field->isConst && field->isGloballyCoherent){
        m_cursor.error(span.line, span.column, "'const' and '[globallycoherent]' cannot be combined on the same field");
        return false;
    }
    if(field->isReflect && field->access == AccessSpecifier::Public){
        m_cursor.error(span.line, span.column, "'reflect' attribute is prohibited on 'public' fields; public fields in reflected classes are reflected automatically");
        return false;
    }
    if(field->isReflect && field->isTransient){
        m_cursor.error(span.line, span.column, "'reflect' and 'transient' attributes cannot be combined on the same field");
        return false;
    }

    if(field->isTransient && field->access != AccessSpecifier::Public && !classDecl.isSerialize){
        m_cursor.error(span.line, span.column, "'[transient]' is redundant on a non-public field outside a serialized class");
        return false;
    }

    if(m_cursor.match(TokenType::Equal)){
        field->defaultExpr = m_exprParser.parseExpression();
        if(!field->defaultExpr)
            return false;
    }
    else if(m_cursor.check(TokenType::LeftParen)){
        field->hasCtorInit = true;
        if(!m_exprParser.parseArgumentList(field->ctorArgs))
            return false;
    }

    if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after field declaration"))
        return false;

    classDecl.fields.push_back(field);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

