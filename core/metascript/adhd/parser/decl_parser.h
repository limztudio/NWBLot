// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "stmt_parser.h"

#include <core/metascript/preprocessor.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class DeclParser final{
private:
    struct ExternBindingAttrs{
        MStringView cppExportName;
        MStringView cppRequiredHeader;
        MStringView slangExportName;
        MStringView slangRequiredHeader;
        b8 isSlangExtern = false;
    };

    struct SiblingHeader{
        MStringView include;
        MString diskPath;

        explicit SiblingHeader(MetaArena& arena)noexcept
            : diskPath(arena)
        {}
    };

    struct ImportedTokenOrigin{
        b8 isImported = false;
        MStringView cppNamespace;
        MStringView topInclude;
        MStringView sourceFile;
    };


private:
    template<typename DeclT>
    static void ApplyExternBindingAttrs(DeclT& decl, const ExternBindingAttrs& extAttrs)noexcept{
        decl.cppExportName = extAttrs.cppExportName;
        decl.requiredHeader = extAttrs.cppRequiredHeader;
        decl.slangExportName = extAttrs.slangExportName;
        decl.slangRequiredHeader = extAttrs.slangRequiredHeader;
        decl.isSlangExtern = extAttrs.isSlangExtern;
    }


public:
    explicit DeclParser(ParserCursor& cursor, const MStringView activeSource = {}, const Preprocessor* preprocessor = nullptr)noexcept
        : m_cursor(cursor)
        , m_typeParser(cursor)
        , m_exprParser(cursor, m_typeParser)
        , m_stmtParser(cursor, m_typeParser, m_exprParser)
        , m_activeSource(activeSource)
        , m_preprocessor(preprocessor)
        , m_siblingHeaders(cursor.arena())
    {
        m_exprParser.setStmtParser(&m_stmtParser);
    }


public:
    void setReservedShaderDefines(const Span<const MStringView> reservedDefines)noexcept{
        m_reservedShaderDefines = reservedDefines;
        m_stmtParser.setReservedShaderDefines(reservedDefines);
    }

    [[nodiscard]] b8 parseTranslationUnit(TranslationUnit& outUnit, const IIncludeResolver* includeResolver = nullptr);


private:
    b8 inferSiblingHeader(MStringView sourceFile, SourceSpan span, TranslationUnit& unit, MStringView& header);
    void inferExternBindings(TranslationUnit& unit);
    [[nodiscard]] b8 computeCurrentTokenOffset(usize& outOffset)const noexcept;
    [[nodiscard]] ImportedTokenOrigin currentTokenImportOrigin()const noexcept;
    [[nodiscard]] const AttributeDecl* findAttributeDecl(MStringView name)const noexcept;
    [[nodiscard]] b8 validateAttributeDuplicates(Span<const ParsedAttribute> attributes);
    [[nodiscard]] b8 parseAttributeDecl(TranslationUnit& unit, Span<const ParsedAttribute> attributes, b8 isExtern, const ImportedTokenOrigin& origin);
    [[nodiscard]] b8 tryMatchCustomAttribute(const ParsedAttribute& attr, AttributeTargetMask::Flag targetBit, MVector<CustomAttribute>& outCustomAttrs, b8& outMatched);
    [[nodiscard]] b8 tryParseExternAttribute(const ParsedAttribute& attr, b8 isExtern, ExternBindingAttrs& outAttrs, b8& outMatched);
    [[nodiscard]] b8 parseShaderGlobalDecl(TranslationUnit& outUnit, SourceSpan span, Span<const ParsedAttribute> attributes, b8 isExtern, b8 isImported, MStringView importedNamespace, MStringView importedTopInclude, MStringView importedSourceFile);
    [[nodiscard]] b8 parseRegistration(TranslationUnit& unit, const MVector<ParsedAttribute>& attributes, b8 isExtern, const ImportedTokenOrigin& origin);
    [[nodiscard]] b8 parseTopLevelDeclaration(TranslationUnit& outUnit);
    [[nodiscard]] TypeAliasDecl* parseTypeAlias(SourceSpan span, Span<const ParsedAttribute> attributes, b8 isExtern = false);
    [[nodiscard]] EnumDecl* parseEnumDecl(SourceSpan span, Span<const ParsedAttribute> attributes, b8 isFlag, b8 isExtern = false);
    [[nodiscard]] InterfaceDecl* parseInterfaceDecl(SourceSpan span, Span<const ParsedAttribute> attributes, b8 isExtern = false);
    [[nodiscard]] ClassDecl* parseClassDecl(SourceSpan span, Span<const ParsedAttribute> attributes, b8 isExtern = false, b8 isImported = false);
    void parseClassMethodQualifiers(MethodDecl& method);
    [[nodiscard]] b8 parseClassMemberCallableBody(const ClassDecl& ownerClass, MStringView missingTerminatorMessage, MethodDecl& method);
    [[nodiscard]] b8 parseDestructorEmptyParams(MStringView missingLeftParenMessage);
    [[nodiscard]] b8 parseConstructorParamsAndRejectInitList(MethodDecl& method);
    [[nodiscard]] b8 parseMethodParamsAndValidateArity(MethodDecl& method, SourceSpan span);
    [[nodiscard]] b8 parseColonTypeList(MVector<TypeRef*>& outTypes, MStringView expectedTypeMsg, b8 rejectAccessSpecifiers);
    [[nodiscard]] b8 parseMethodOrOperatorName(MStringView& outName, b8& outIsOperator, MStringView expectedNameMsg);
    [[nodiscard]] b8 initializeDestructorDecl(
        MStringView ownerName,
        MStringView missingLeftParenMsg,
        MethodDecl& method,
        MVector<MStringView>* ownerTemplateParams = nullptr,
        MVector<TemplateParamDecl>* ownerTemplateParamDecls = nullptr
    );
    [[nodiscard]] b8 initializeConstructorDecl(
        MStringView ownerName,
        MethodDecl& method,
        MVector<MStringView>* ownerTemplateParams = nullptr,
        MVector<TemplateParamDecl>* ownerTemplateParamDecls = nullptr
    );
    [[nodiscard]] b8 parseClassMethodOrOperatorTail(
        ClassDecl& classDecl,
        TypeRef* returnType,
        AccessSpecifier::Enum access,
        b8 isStatic,
        b8 isExtern,
        MStringView name,
        b8 isOperator,
        MVector<TemplateParamDecl>&& templateParams,
        Span<const ParsedAttribute> attributes,
        SourceSpan span,
        MStringView missingTerminatorMessage
    );
    [[nodiscard]] b8 parseClassMember(ClassDecl& classDecl);
    [[nodiscard]] b8 looksLikeCallableParamList(b8 isExtern, b8 checkAfterParenForDefinition);
    [[nodiscard]] b8 looksTopLevelConstCallable(b8 isExtern);
    [[nodiscard]] b8 parseCallableOwnerOrTemplateHeader(b8 failOnInvalidTemplateParams, MVector<MStringView>& outOwnerTemplateParams, MVector<TemplateParamDecl>& outOwnerTemplateParamDecls, MVector<TemplateParamDecl>& outTemplateParams);
    [[nodiscard]] MethodDecl* parseFreeOrOutOfLineCallable(SourceSpan span, Span<const ParsedAttribute> attributes, b8 isExtern = false, b8 isImported = false);
    [[nodiscard]] b8 applyCallableAttributes(MethodDecl& decl, Span<const ParsedAttribute> attributes, b8 allowShaderAttributes = false, b8 allowPipelineStageAttributes = false, b8 isInterfaceMethod = false);
    [[nodiscard]] b8 parseOperatorName(MStringView& outOpName);


private:
    ParserCursor& m_cursor;
    TypeParser m_typeParser;
    ExprParser m_exprParser;
    StmtParser m_stmtParser;
    MStringView m_activeSource;
    const Preprocessor* m_preprocessor = nullptr;
    const IIncludeResolver* m_includeResolver = nullptr;
    HashMap<MStringView, SiblingHeader, MetaArena, MStringViewHash> m_siblingHeaders;
    Span<const MStringView> m_reservedShaderDefines;
    TranslationUnit* m_activeUnit = nullptr;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

