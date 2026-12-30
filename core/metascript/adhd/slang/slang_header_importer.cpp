// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_header_importer.h"
#include "slang_type_mapper.h"

#include "../ast/ast_extern_format.h"
#include "../ast/builtin_type_semantics.h"
#include "../ast/keyword_semantics.h"
#include "../cache_utils.h"
#include "../codegen/codegen_common.h"

#include <global/hash_utils.h>
#include <global/numeric_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_slang_header_importer{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] MStringView FormatIncludeLiteralForHeader(MetaArena& arena, const MStringView rawHeaderPath){
    b8 hadAngles = false;
    const MStringView inner = StripHeaderDelimiters(rawHeaderPath, &hadAngles);
    if(inner.empty())
        return {};
    return hadAngles ? InternAngleBracketHeader(arena, inner) : InternQuotedHeader(arena, inner);
}

[[nodiscard]] b8 IsInternalSlangName(const MStringView name)noexcept{
    return name.empty() || name.front() == '$' || name.starts_with("__");
}

void PopulateTemplateParams(
    slang::GenericReflection* gen,
    MetaArena& arena,
    MVector<TemplateParamDecl>& outParams
){
    if(!gen)
        return;
    const u32 typeCount = SlangApi::GetGenericTypeParameterCount(gen);
    for(u32 i = 0u; i < typeCount; ++i){
        slang::VariableReflection* tpVar = SlangApi::GetGenericTypeParameter(gen, i);
        const char* rawName = SlangApi::GetVariableName(tpVar);
        if(!rawName || rawName[0] == '\0')
            continue;
        TemplateParamDecl tp(arena);
        tp.name = InternArenaString(arena, MStringView(rawName));
        const u32 constraintCount = SlangApi::GetGenericTypeParameterConstraintCount(gen, tpVar);
        for(u32 ci = 0u; ci < constraintCount; ++ci){
            if(TypeRef* bound = MapSlangTypeToAdhd(false, SlangApi::GetGenericTypeParameterConstraintType(gen, tpVar, ci), arena))
                tp.interfaceBounds.push_back(bound);
        }
        outParams.push_back(Move(tp));
    }

    const u32 valCount = SlangApi::GetGenericValueParameterCount(gen);
    for(u32 i = 0u; i < valCount; ++i){
        slang::VariableReflection* vpVar = SlangApi::GetGenericValueParameter(gen, i);
        const char* rawName = SlangApi::GetVariableName(vpVar);
        TypeRef* valType = MapSlangTypeToAdhd(false, SlangApi::GetVariableType(vpVar), arena);
        if(!rawName || rawName[0] == '\0' || !valType)
            continue;
        TemplateParamDecl vp(arena);
        vp.name = InternArenaString(arena, MStringView(rawName));
        vp.constValueType = valType;
        outParams.push_back(Move(vp));
    }
}

[[nodiscard]] MethodDecl* BuildMethodFromFunctionReflection(
    slang::FunctionReflection* fn,
    slang::GenericReflection* enclosingGen,
    MetaArena& arena,
    const MStringView headerAttrLiteral,
    const MStringView scopePrefix,
    const ClassDecl* const ownerClass,
    const SourceSpan& span
){
    if(!fn)
        return nullptr;
    const char* rawName = SlangApi::GetFunctionName(fn);
    const MStringView leafName = rawName ? MStringView(rawName) : MStringView{};
    if(IsInternalSlangName(leafName) && leafName != "__init")
        return nullptr;

    TypeRef* retType = MapSlangTypeToAdhd(true, SlangApi::GetFunctionReturnType(fn), arena);
    if(!retType && leafName != "__init")
        return nullptr;

    MethodDecl* decl = AllocateAstNode<MethodDecl>(arena);
    decl->declaringClass = ownerClass;
    decl->access = ownerClass ? AccessSpecifier::Public : AccessSpecifier::None;
    decl->span = span;
    decl->isImported = true;
    decl->isExtern = true;
    decl->isSlangExtern = true;
    decl->isResolvedExtern = true;
    decl->isGpuOnly = true;
    decl->slangRequiredHeader = headerAttrLiteral;

    if(ownerClass && leafName == "__init"){
        decl->isConstructor = true;
        decl->name = ownerClass->name;
        decl->slangExportName = ownerClass->slangExportName;
    }
    else{
        decl->name = InternArenaString(arena, leafName);
        decl->slangExportName = ownerClass
            ? InternArenaString(arena, leafName)
            : JoinScopedCppName(arena, scopePrefix, leafName);
        decl->returnType = retType;
        decl->isStatic = SlangApi::FunctionHasModifier(fn, slang::Modifier::Static);
        if(ownerClass != nullptr && !decl->isStatic)
            decl->isConst = !SlangApi::FunctionHasModifier(fn, slang::Modifier::Mutating);
    }

    if(enclosingGen)
        PopulateTemplateParams(enclosingGen, arena, decl->templateParams);

    const u32 paramCount = SlangApi::GetFunctionParameterCount(fn);
    usize minArgs = 0u;
    b8 seenDefault = false;
    for(u32 i = 0u; i < paramCount; ++i){
        slang::VariableReflection* paramVar = SlangApi::GetFunctionParameter(fn, i);
        TypeRef* pType = MapSlangTypeToAdhd(true, SlangApi::GetVariableType(paramVar), arena);
        if(!pType)
            return nullptr;

        ParamDecl p;
        const char* pNameRaw = SlangApi::GetVariableName(paramVar);
        if(pNameRaw && pNameRaw[0] != '\0'){
            p.name = InternArenaString(arena, MStringView(pNameRaw));
        }
        else{
            Array<char, s_UsizeDecimalDigitCount> idxBuf = {};
            const AStringView idxStr = FormatDecimal(i, idxBuf);
            MString synth(arena);
            synth.append("arg");
            synth.append(idxStr.data(), idxStr.size());
            p.name = InternArenaString(arena, MStringView(synth.data(), synth.size()));
        }
        p.type = pType;

        if(SlangApi::VariableHasModifier(paramVar, slang::Modifier::Out))
            p.mode = ParamPassingMode::Out;
        else if(SlangApi::VariableHasModifier(paramVar, slang::Modifier::InOut))
            p.mode = ParamPassingMode::Mut;
        else
            p.mode = ParamPassingMode::Const;

        if(SlangApi::VariableHasDefaultValue(paramVar))
            seenDefault = true;
        else if(!seenDefault)
            ++minArgs;
        decl->params.push_back(p);
    }

    decl->hasDefaultArgs = seenDefault;
    decl->minArgCount = seenDefault ? minArgs : decl->params.size();
    return decl;
}

class SlangImportCollector final{
private:
    [[nodiscard]] static b8 MethodSignatureMatchesForMerge(const MethodDecl& a, const MethodDecl& b)noexcept{
        if(a.name != b.name || a.isConstructor != b.isConstructor || a.isStatic != b.isStatic || a.params.size() != b.params.size())
            return false;
        for(usize i = 0u; i < a.params.size(); ++i){
            if(a.params[i].mode != b.params[i].mode)
                return false;
            const TypeRef* ta = a.params[i].type;
            const TypeRef* tb = b.params[i].type;
            if((ta == nullptr) != (tb == nullptr))
                return false;
            if(ta && ta->name != tb->name)
                return false;
        }
        return true;
    }

    static void MergeSlangMethodBinding(MethodDecl& dst, const MethodDecl& src)noexcept{
        if(!dst.isExtern || dst.isSlangExtern)
            return;
        dst.isSlangExtern = true;
        dst.isGpuOnly = !dst.isCppExtern();
        dst.slangExportName = src.slangExportName;
        dst.slangRequiredHeader = src.slangRequiredHeader;
    }


public:
    SlangImportCollector(MetaArena& arena, TranslationUnit& unit)
        : m_arena(arena)
        , m_unit(unit)
        , m_classByName(arena)
        , m_enumByName(arena)
        , m_constantByName(arena)
        , m_freeFnByName(arena)
        , m_seenFunctions(arena)
    {
        for(ClassDecl* c : m_unit.classes){
            if(c && !c->name.empty())
                m_classByName.emplace(MString(c->name.data(), c->name.size(), arena), c);
        }
        for(EnumDecl* e : m_unit.enums){
            if(e && !e->name.empty())
                m_enumByName.emplace(MString(e->name.data(), e->name.size(), arena), e);
        }
        for(Stmt* g : m_unit.globalConstants){
            if(g && !g->name.empty())
                m_constantByName.emplace(MString(g->name.data(), g->name.size(), arena), g);
        }
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(fn && !fn->name.empty()){
                m_seenFunctions.emplace(buildFunctionKey(*fn), 1u);
                auto [it, inserted] = m_freeFnByName.emplace(MString(fn->name.data(), fn->name.size(), arena), MVector<MethodDecl*>(arena));
                it.value().push_back(fn);
            }
        }
    }


public:
    void collectModule(
        slang::DeclReflection* root,
        const MStringView headerAttrLiteral,
        const SourceSpan& span
    ){
        if(!root)
            return;
        collectDeclList(root, {}, headerAttrLiteral, span);
    }


private:
    MString buildFunctionKey(const MethodDecl& m)const{
        MString key(m_arena);
        if(!m.slangExportName.empty())
            key.append(m.slangExportName.data(), m.slangExportName.size());
        else
            key.append(m.name.data(), m.name.size());
        key.push_back('(');
        for(usize i = 0u; i < m.params.size(); ++i){
            if(i > 0u)
                key.push_back(',');
            if(m.params[i].type)
                key.append(m.params[i].type->name.data(), m.params[i].type->name.size());
        }
        key.push_back(')');
        return key;
    }

    void collectDeclList(
        slang::DeclReflection* parent,
        const MStringView scopePrefix,
        const MStringView headerAttrLiteral,
        const SourceSpan& span
    ){
        const u32 childCount = SlangApi::GetDeclarationChildCount(parent);
        for(u32 i = 0u; i < childCount; ++i){
            slang::DeclReflection* child = SlangApi::GetDeclarationChild(parent, i);
            if(child)
                collectDecl(child, scopePrefix, headerAttrLiteral, span);
        }
    }

    void collectDecl(
        slang::DeclReflection* decl,
        const MStringView scopePrefix,
        const MStringView headerAttrLiteral,
        const SourceSpan& span
    ){
        const slang::DeclReflection::Kind kind = SlangApi::GetDeclarationKind(decl);
        const char* rawName = SlangApi::GetDeclarationName(decl);
        const MStringView name = rawName ? MStringView(rawName) : MStringView{};

        switch(kind){
        case slang::DeclReflection::Kind::Module:
            collectDeclList(decl, scopePrefix, headerAttrLiteral, span);
            break;
        case slang::DeclReflection::Kind::Namespace:{
            if(IsInternalSlangName(name))
                break;
            const MStringView nextScope = JoinScopedCppName(m_arena, scopePrefix, name);
            collectDeclList(decl, nextScope, headerAttrLiteral, span);
            break;
        }
        case slang::DeclReflection::Kind::Enum:
            collectEnum(decl, scopePrefix, headerAttrLiteral, span);
            break;
        case slang::DeclReflection::Kind::Variable:
            collectGlobalConstant(decl, scopePrefix, headerAttrLiteral, span);
            break;
        case slang::DeclReflection::Kind::Struct:
            collectStruct(decl, nullptr, scopePrefix, headerAttrLiteral, span);
            break;
        case slang::DeclReflection::Kind::Func:
            collectFunction(decl, nullptr, scopePrefix, headerAttrLiteral, span);
            break;
        case slang::DeclReflection::Kind::Generic:{
            slang::GenericReflection* gen = SlangApi::AsGenericDeclaration(decl);
            if(!gen)
                break;
            slang::DeclReflection* inner = SlangApi::GetGenericInnerDeclaration(gen);
            if(!inner)
                break;
            const SlangDeclKind innerKind = SlangApi::GetGenericInnerKind(gen);
            if(innerKind == SLANG_DECL_KIND_FUNC)
                collectFunction(inner, gen, scopePrefix, headerAttrLiteral, span);
            else if(innerKind == SLANG_DECL_KIND_STRUCT)
                collectStruct(inner, gen, scopePrefix, headerAttrLiteral, span);
            break;
        }
        default:
            break;
        }
    }

    void collectEnum(
        slang::DeclReflection* enumDecl,
        const MStringView scopePrefix,
        const MStringView headerAttrLiteral,
        const SourceSpan& span
    ){
        const char* rawName = SlangApi::GetDeclarationName(enumDecl);
        const MStringView name = rawName ? MStringView(rawName) : MStringView{};
        if(IsInternalSlangName(name))
            return;
        const MStringView slangExportName = JoinScopedCppName(m_arena, scopePrefix, name);
        if(const auto it = m_enumByName.find(name); it != m_enumByName.end()){
            EnumDecl* existing = it->second;
            if(existing && existing->isExtern && !existing->isSlangExtern){
                existing->isSlangExtern = true;
                existing->isGpuOnly = false;
                existing->slangExportName = slangExportName;
                existing->slangRequiredHeader = headerAttrLiteral;
            }
            return;
        }

        EnumDecl* decl = AllocateAstNode<EnumDecl>(m_arena);
        decl->name = InternArenaString(m_arena, name);
        decl->slangExportName = slangExportName;
        decl->slangRequiredHeader = headerAttrLiteral;
        decl->span = span;
        decl->isImported = true;
        decl->isExtern = true;
        decl->isSlangExtern = true;
        decl->isGpuOnly = true;

        MStringView underlyingName = "u32";
        if(slang::TypeReflection* et = SlangApi::GetDeclarationType(enumDecl)){
            const MStringView mapped = MapSlangScalarToAdhdName(SlangApi::GetScalarType(et));
            if(!mapped.empty())
                underlyingName = mapped;
        }
        decl->sizeTypeName = InternArenaString(m_arena, underlyingName);
        if(const BuiltinScalarTypeInfo* scalarInfo = BuiltinTypeSemantics::FindBuiltinScalarType(decl->sizeTypeName)){
            decl->underlyingSize = scalarInfo->byteSize;
            decl->underlyingAlign = scalarInfo->byteAlign;
        }
        else{
            decl->underlyingSize = 4u;
            decl->underlyingAlign = 4u;
        }

        if(slang::TypeReflection* enumType = SlangApi::GetDeclarationType(enumDecl)){
            const u32 fieldCount = SlangApi::GetTypeFieldCount(enumType);
            for(u32 i = 0u; i < fieldCount; ++i){
                slang::VariableReflection* v = SlangApi::GetTypeField(enumType, i);
                if(!v)
                    continue;
                const char* cName = SlangApi::GetVariableName(v);
                if(!cName || cName[0] == '\0')
                    continue;
                EnumEntry entry;
                entry.name = InternArenaString(m_arena, MStringView(cName));
                entry.span = span;
                i64 intVal = 0;
                if(SlangApi::TryGetDefaultIntegerValue(v, intVal))
                    entry.valueExpr = AllocateSignedIntegerLiteral(m_arena, intVal);
                decl->entries.push_back(entry);
            }
        }
        if(decl->entries.empty()){
            const u32 childCount = SlangApi::GetDeclarationChildCount(enumDecl);
            for(u32 i = 0u; i < childCount; ++i){
                slang::DeclReflection* child = SlangApi::GetDeclarationChild(enumDecl, i);
                if(!child || SlangApi::GetDeclarationKind(child) != slang::DeclReflection::Kind::Variable)
                    continue;
                const char* cName = SlangApi::GetDeclarationName(child);
                if(!cName || cName[0] == '\0')
                    continue;
                EnumEntry entry;
                entry.name = InternArenaString(m_arena, MStringView(cName));
                entry.span = span;
                if(slang::VariableReflection* v = SlangApi::AsVariableDeclaration(child)){
                    i64 intVal = 0;
                    if(SlangApi::TryGetDefaultIntegerValue(v, intVal))
                        entry.valueExpr = AllocateSignedIntegerLiteral(m_arena, intVal);
                }
                decl->entries.push_back(entry);
            }
        }

        m_enumByName.emplace(MString(decl->name.data(), decl->name.size(), m_arena), decl);
        m_unit.enums.push_back(decl);
    }

    void collectGlobalConstant(
        slang::DeclReflection* varDecl,
        const MStringView scopePrefix,
        const MStringView headerAttrLiteral,
        const SourceSpan& span
    ){
        slang::VariableReflection* var = SlangApi::AsVariableDeclaration(varDecl);
        if(!var)
            return;
        const char* rawName = SlangApi::GetDeclarationName(varDecl);
        const MStringView name = rawName ? MStringView(rawName) : MStringView{};
        if(IsInternalSlangName(name))
            return;
        if(!SlangApi::DeclarationHasModifier(varDecl, slang::Modifier::Const) && !SlangApi::VariableHasModifier(var, slang::Modifier::Const))
            return;
        const MStringView slangExportName = JoinScopedCppName(m_arena, scopePrefix, name);
        if(const auto it = m_constantByName.find(name); it != m_constantByName.end()){
            Stmt* existing = it->second;
            if(existing && existing->isExtern && !existing->isSlangExtern){
                existing->isSlangExtern = true;
                existing->isGpuOnly = false;
                existing->slangExportName = slangExportName;
                existing->slangRequiredHeader = headerAttrLiteral;
            }
            return;
        }

        TypeRef* mappedType = MapSlangTypeToAdhd(false, SlangApi::GetVariableType(var), m_arena);
        if(!mappedType)
            return;

        Stmt* stmt = AllocateAstNode<Stmt>(m_arena);
        stmt->kind = StmtKind::VarDecl;
        stmt->name = InternArenaString(m_arena, name);
        stmt->varType = mappedType;
        stmt->slangExportName = slangExportName;
        stmt->slangRequiredHeader = headerAttrLiteral;
        stmt->span = span;
        stmt->isConst = true;
        stmt->isImported = true;
        stmt->isExtern = true;
        stmt->isSlangExtern = true;
        stmt->isGpuOnly = true;

        i64 intVal = 0;
        if(SlangApi::TryGetDefaultIntegerValue(var, intVal))
            stmt->expr = AllocateSignedIntegerLiteral(m_arena, intVal);

        m_constantByName.emplace(MString(stmt->name.data(), stmt->name.size(), m_arena), stmt);
        m_unit.globalConstants.push_back(stmt);
    }

    void collectStruct(
        slang::DeclReflection* structDecl,
        slang::GenericReflection* enclosingGen,
        const MStringView scopePrefix,
        const MStringView headerAttrLiteral,
        const SourceSpan& span
    ){
        const char* rawName = SlangApi::GetDeclarationName(structDecl);
        const MStringView name = rawName ? MStringView(rawName) : MStringView{};
        if(IsInternalSlangName(name))
            return;
        const MStringView slangExportName = JoinScopedCppName(m_arena, scopePrefix, name);
        if(const auto it = m_classByName.find(name); it != m_classByName.end()){
            ClassDecl* existing = it->second;
            if(existing && existing->isExtern && !existing->isSlangExtern){
                existing->isSlangExtern = true;
                existing->isGpuOnly = false;
                existing->slangExportName = slangExportName;
                existing->slangRequiredHeader = headerAttrLiteral;
                collectStructMethods(structDecl, existing, headerAttrLiteral, span);
            }
            return;
        }

        ClassDecl* cls = AllocateAstNode<ClassDecl>(m_arena);
        cls->name = InternArenaString(m_arena, name);
        cls->slangExportName = slangExportName;
        cls->slangRequiredHeader = headerAttrLiteral;
        cls->span = span;
        cls->isImported = true;
        cls->isExtern = true;
        cls->isSlangExtern = true;
        cls->isGpuOnly = true;

        if(enclosingGen)
            PopulateTemplateParams(enclosingGen, m_arena, cls->templateParams);

        if(slang::TypeReflection* structType = SlangApi::GetDeclarationType(structDecl)){
            const u32 fieldCount = SlangApi::GetTypeFieldCount(structType);
            for(u32 fi = 0u; fi < fieldCount; ++fi){
                slang::VariableReflection* fv = SlangApi::GetTypeField(structType, fi);
                const char* fNameRaw = SlangApi::GetVariableName(fv);
                if(!fNameRaw || fNameRaw[0] == '\0')
                    continue;
                TypeRef* fType = MapSlangTypeToAdhd(false, SlangApi::GetVariableType(fv), m_arena);
                if(!fType)
                    continue;
                FieldDecl* field = AllocateAstNode<FieldDecl>(m_arena);
                field->declaringClass = cls;
                field->access = AccessSpecifier::Public;
                field->type = fType;
                field->name = InternArenaString(m_arena, MStringView(fNameRaw));
                field->span = span;
                cls->fields.push_back(field);
                cls->orderedFields.push_back(field);
            }
        }

        collectStructMethods(structDecl, cls, headerAttrLiteral, span);

        m_classByName.emplace(MString(cls->name.data(), cls->name.size(), m_arena), cls);
        m_unit.classes.push_back(cls);
    }

    void collectStructMethods(
        slang::DeclReflection* structDecl,
        ClassDecl* cls,
        const MStringView headerAttrLiteral,
        const SourceSpan& span
    ){
        const u32 childCount = SlangApi::GetDeclarationChildCount(structDecl);
        for(u32 ci = 0u; ci < childCount; ++ci){
            slang::DeclReflection* child = SlangApi::GetDeclarationChild(structDecl, ci);
            if(!child)
                continue;
            const slang::DeclReflection::Kind ck = SlangApi::GetDeclarationKind(child);
            if(ck == slang::DeclReflection::Kind::Func){
                addStructFunction(child, nullptr, cls, headerAttrLiteral, span);
            }
            else if(ck == slang::DeclReflection::Kind::Generic){
                slang::GenericReflection* mGen = SlangApi::AsGenericDeclaration(child);
                if(mGen && SlangApi::GetGenericInnerKind(mGen) == SLANG_DECL_KIND_FUNC)
                    addStructFunction(SlangApi::GetGenericInnerDeclaration(mGen), mGen, cls, headerAttrLiteral, span);
            }
        }
    }

    void addStructFunction(
        slang::DeclReflection* fnDecl,
        slang::GenericReflection* mGen,
        ClassDecl* cls,
        const MStringView headerAttrLiteral,
        const SourceSpan& span
    ){
        slang::FunctionReflection* fn = SlangApi::AsFunctionDeclaration(fnDecl);
        if(!fn)
            return;
        auto addOrMerge = [&](slang::FunctionReflection* singleFn){
            MethodDecl* m = BuildMethodFromFunctionReflection(singleFn, mGen, m_arena, headerAttrLiteral, {}, cls, span);
            if(!m)
                return;
            for(MethodDecl* existing : cls->methods){
                if(existing && MethodSignatureMatchesForMerge(*existing, *m)){
                    MergeSlangMethodBinding(*existing, *m);
                    return;
                }
            }
            cls->methods.push_back(m);
        };
        if(SlangApi::IsFunctionOverloaded(fn)){
            const u32 ovCount = SlangApi::GetFunctionOverloadCount(fn);
            for(u32 oi = 0u; oi < ovCount; ++oi)
                addOrMerge(SlangApi::GetFunctionOverload(fn, oi));
            return;
        }
        addOrMerge(fn);
    }

    void collectFunction(
        slang::DeclReflection* fnDecl,
        slang::GenericReflection* gen,
        const MStringView scopePrefix,
        const MStringView headerAttrLiteral,
        const SourceSpan& span
    ){
        slang::FunctionReflection* fn = SlangApi::AsFunctionDeclaration(fnDecl);
        if(!fn)
            return;

        auto tryAdd = [&](slang::FunctionReflection* singleFn){
            MethodDecl* decl = BuildMethodFromFunctionReflection(singleFn, gen, m_arena, headerAttrLiteral, scopePrefix, nullptr, span);
            if(!decl)
                return;
            if(const auto fnIt = m_freeFnByName.find(decl->name); fnIt != m_freeFnByName.end()){
                for(MethodDecl* existing : fnIt->second){
                    if(existing && existing->isExtern && !existing->isSlangExtern && MethodSignatureMatchesForMerge(*existing, *decl)){
                        MergeSlangMethodBinding(*existing, *decl);
                        return;
                    }
                }
            }
            const MString key = buildFunctionKey(*decl);
            if(m_seenFunctions.find(MStringView(key.data(), key.size())) != m_seenFunctions.end())
                return;
            m_seenFunctions.emplace(key, 1u);
            auto [it, inserted] = m_freeFnByName.emplace(MString(decl->name.data(), decl->name.size(), m_arena), MVector<MethodDecl*>(m_arena));
            it.value().push_back(decl);
            m_unit.freeFunctions.push_back(decl);
        };

        if(SlangApi::IsFunctionOverloaded(fn)){
            const u32 ovCount = SlangApi::GetFunctionOverloadCount(fn);
            for(u32 oi = 0u; oi < ovCount; ++oi)
                tryAdd(SlangApi::GetFunctionOverload(fn, oi));
            return;
        }
        tryAdd(fn);
    }


private:
    MetaArena& m_arena;
    TranslationUnit& m_unit;
    MStringMap<ClassDecl*> m_classByName;
    MStringMap<EnumDecl*> m_enumByName;
    MStringMap<Stmt*> m_constantByName;
    MStringMap<MVector<MethodDecl*>> m_freeFnByName;
    MStringMap<u8> m_seenFunctions;
};

void AppendSlangExternAttributes(
    MString& out,
    const MStringView headerLiteral,
    const MStringView exportName,
    const MStringView indent
){
    AppendAdhdExternAttributes(
        out,
        KeywordSemantics::s_ExternAttrSlangHeader,
        KeywordSemantics::s_ExternAttrSlangName,
        headerLiteral,
        exportName,
        indent,
        false
    );
}

void AppendTypeRefAdhdText(MString& out, const TypeRef& type){
    AppendAdhdTypeRefText(out, type, false);
}

void AppendMethodAdhdDecl(MString& out, const MethodDecl& m, const MStringView indent, const b8 isFreeFunction){
    AppendAdhdMethodExternDecl(out, m, indent, isFreeFunction, true);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 SlangHeaderImporter::ImportHeaders(
    const SlangHeaderImportOptions& options,
    MetaArena& arena,
    TranslationUnit& outUnit,
    MVector<ParseError>& outErrors
){
    if(options.headers.empty())
        return true;

    MStringMap<u8> seenResolvedFiles(arena);
    for(const MString& existing : outUnit.resolvedIncludedFiles)
        seenResolvedFiles.emplace(existing, 1u);

    __hidden_slang_header_importer::SlangImportCollector* collector = nullptr;
    b8 ok = true;

    MStringMap<u8> seenSlangFiles(arena);
    for(const MString& existing : outUnit.resolvedSlangFiles)
        seenSlangFiles.emplace(existing, 1u);

    for(const ImportedSlangHeader& hdr : options.headers){
        SlangLoadedModule loaded(arena);
        MString errMsg(arena);
        if(!SlangRuntime::LoadModuleFromFile(hdr.headerPath, options.searchDirectories, options.defines, arena, loaded, errMsg)){
            outErrors.push_back(ParseError{ hdr.span.line, hdr.span.column, Move(errMsg) });
            ok = false;
            continue;
        }

        for(const MString& dep : loaded.dependencies){
            CacheDetail::AddExistingUnique(outUnit.resolvedIncludedFiles, seenResolvedFiles, dep);
            CacheDetail::AddExistingUnique(outUnit.resolvedSlangFiles, seenSlangFiles, dep);
        }

        if(!loaded.module)
            continue;

        if(!collector){
            void* mem = arena.allocate(alignof(__hidden_slang_header_importer::SlangImportCollector), sizeof(__hidden_slang_header_importer::SlangImportCollector));
            collector = ::new(mem) __hidden_slang_header_importer::SlangImportCollector(arena, outUnit);
        }

        const MStringView headerLiteral = __hidden_slang_header_importer::FormatIncludeLiteralForHeader(arena, hdr.headerPath);
        slang::DeclReflection* rootDecl = loaded.module->getModuleReflection();
        collector->collectModule(rootDecl, headerLiteral, hdr.span);
    }

    return ok;
}

MString SlangHeaderImporter::FormatExternAdhd(const TranslationUnit& unit, MetaArena& arena){
    MString out(arena);
    out.append(s_AdhdGeneratedFileBanner.data(), s_AdhdGeneratedFileBanner.size());
    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n\r\n");

    for(const EnumDecl* e : unit.enums){
        if(!e || !e->isSlangExtern || !e->isImported)
            continue;
        __hidden_slang_header_importer::AppendSlangExternAttributes(out, e->slangRequiredHeader, e->slangExportName, "");
        out.append("extern enum ");
        out.append(e->name.data(), e->name.size());
        if(!e->sizeTypeName.empty()){
            out.append(" : ");
            out.append(e->sizeTypeName.data(), e->sizeTypeName.size());
        }
        out.append("{\r\n");
        for(const EnumEntry& entry : e->entries){
            out.append("    ");
            out.append(entry.name.data(), entry.name.size());
            out.append(",\r\n");
        }
        out.append("}\r\n\r\n");
    }

    for(const Stmt* c : unit.globalConstants){
        if(!c || !c->isSlangExtern || !c->isImported || !c->varType)
            continue;
        __hidden_slang_header_importer::AppendSlangExternAttributes(out, c->slangRequiredHeader, c->slangExportName, "");
        out.append("extern const ");
        __hidden_slang_header_importer::AppendTypeRefAdhdText(out, *c->varType);
        out.push_back(' ');
        out.append(c->name.data(), c->name.size());
        out.append(";\r\n");
    }
    if(!unit.globalConstants.empty())
        out.append("\r\n");

    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isSlangExtern || !cls->isImported)
            continue;
        __hidden_slang_header_importer::AppendSlangExternAttributes(out, cls->slangRequiredHeader, cls->slangExportName, "");
        out.append("extern class ");
        out.append(cls->name.data(), cls->name.size());
        if(!cls->templateParams.empty()){
            out.push_back('<');
            for(usize i = 0u; i < cls->templateParams.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                out.append(cls->templateParams[i].name.data(), cls->templateParams[i].name.size());
            }
            out.push_back('>');
        }
        out.append("{\r\n");
        for(const FieldDecl* f : cls->fields){
            if(!f || !f->type)
                continue;
            out.append("    public ");
            __hidden_slang_header_importer::AppendTypeRefAdhdText(out, *f->type);
            out.push_back(' ');
            out.append(f->name.data(), f->name.size());
            out.append(";\r\n");
        }
        for(const MethodDecl* m : cls->methods){
            if(m)
                __hidden_slang_header_importer::AppendMethodAdhdDecl(out, *m, "    ", false);
        }
        out.append("}\r\n\r\n");
    }

    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && fn->isSlangExtern && fn->isImported)
            __hidden_slang_header_importer::AppendMethodAdhdDecl(out, *fn, "", true);
    }

    out.append("\r\n////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n");
    return out;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

