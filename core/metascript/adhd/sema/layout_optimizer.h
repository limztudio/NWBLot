// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class LayoutOptimizer final{
    friend class TemplateInstantiationCollector;


private:
    static void SortAndPackFields(b8 keepFieldOrder, b8 packSerialize, usize minimumAlignment, usize headerPointerCount, MVector<FieldDecl*>& orderedFields, usize& outTotalSize, usize& outTotalAlign)noexcept;


public:
    LayoutOptimizer(MetaArena& arena, const SymbolTable& symbols)noexcept
        : m_arena(arena)
        , m_symbols(symbols)
    {}


public:
    [[nodiscard]] b8 optimizeTranslationUnit(TranslationUnit& unit, MVector<ParseError>& errors);
    void resolveTypeSizeAndAlign(const TypeRef& type, u32 depth, usize& outSize, usize& outAlign)const noexcept;
    void resolveTypeSizeAndAlign(const TypeRef& type, usize& outSize, usize& outAlign)const noexcept{ resolveTypeSizeAndAlign(type, 0u, outSize, outAlign); }


private:
    void markFieldArenaUsage(const TypeRef& fieldType, FieldDecl& field, const ClassDecl& classDecl, b8& inOutNeedsClassArena)const noexcept;
    [[nodiscard]] b8 validateAndInitClassLayout(ClassDecl& classDecl, b8 hasPolymorphicBase, b8 packSerialize, b8 keepFieldOrder, MVector<ParseError>& errors);
    void recomputeClassLayout(ClassDecl& classDecl, b8 hasPolymorphicBase, b8 packSerialize, b8 keepFieldOrder);
    void finalizeClassFieldLayouts(const ClassDecl& decl, b8 hasVtablePointer, b8 hasMotherArenaPointer, MVector<FieldDecl*>& orderedFields, usize& outTotalSize, usize& outTotalAlign)const noexcept;
    void finalizeClassFieldLayouts(const ClassDecl& decl, b8 hasVtablePointer, b8 hasMotherArenaPointer, b8 packSerialize, b8 keepFieldOrder, MVector<FieldDecl*>& orderedFields, usize& outTotalSize, usize& outTotalAlign)const noexcept;


private:
    MetaArena& m_arena;
    const SymbolTable& m_symbols;
    const TranslationUnit* m_unit = nullptr;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

