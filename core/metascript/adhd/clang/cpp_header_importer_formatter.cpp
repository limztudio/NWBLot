// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "cpp_header_importer_internal.h"

#include "../ast/ast_extern_format.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace CppHeaderImportDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AppendTypeRefExternText(MString& out, const TypeRef& type, const b8 includeRefMode){
    AppendAdhdTypeRefText(out, type, includeRefMode);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


MString CppHeaderImporter::FormatExternAdhd(const TranslationUnit& unit, MetaArena& arena, const MStringView siblingHeader){
    MString out(arena);
    const usize estimatedSize = 4096u
        + unit.enums.size() * 256u
        + unit.typeAliases.size() * 96u
        + unit.globalConstants.size() * 96u
        + unit.classes.size() * 512u
        + unit.freeFunctions.size() * 128u;
    out.reserve(estimatedSize);
    out.append(CppHeaderImportDetail::CppImporterSemantics::s_EmitExternsBanner.data(), CppHeaderImportDetail::CppImporterSemantics::s_EmitExternsBanner.size());

    for(const EnumDecl* e : unit.enums){
        if(!e || !e->isExtern)
            continue;
        AppendAdhdCppExternAttributes(out, *e, siblingHeader);
        const MStringView enumKeyword = KeywordSemantics::EnumDeclKeyword(e->isFlag);
        out.append(KeywordSemantics::s_Extern.data(), KeywordSemantics::s_Extern.size());
        out.push_back(' ');
        out.append(enumKeyword.data(), enumKeyword.size());
        out.push_back(' ');
        out.append(e->name.data(), e->name.size());
        if(!e->sizeTypeName.empty()){
            out.append(" : ");
            out.append(e->sizeTypeName.data(), e->sizeTypeName.size());
        }
        out.append("{\r\n");
        for(usize i = 0u; i < e->entries.size(); ++i){
            out.append("    ");
            out.append(e->entries[i].name.data(), e->entries[i].name.size());
            if(const Expr* val = e->entries[i].valueExpr){
                out.append(" = ");
                if(val->kind == ExprKind::Unary && val->op == TokenType::Minus && val->rhs){
                    out.push_back('-');
                    out.append(val->rhs->text.data(), val->rhs->text.size());
                }
                else{
                    out.append(val->text.data(), val->text.size());
                }
            }
            if(i + 1u < e->entries.size())
                out.push_back(',');
            out.append("\r\n");
        }
        out.append("};\r\n\r\n");
    }

    for(const TypeAliasDecl* a : unit.typeAliases){
        if(!a || !a->isExtern || !a->aliasedType || a->name.empty() || !a->templateParams.empty())
            continue;
        AppendAdhdCppExternAttributes(out, *a, siblingHeader);
        out.append(KeywordSemantics::s_Extern.data(), KeywordSemantics::s_Extern.size());
        out.push_back(' ');
        out.append(KeywordSemantics::s_Type.data(), KeywordSemantics::s_Type.size());
        out.push_back(' ');
        out.append(a->name.data(), a->name.size());
        out.append(" = ");
        CppHeaderImportDetail::AppendTypeRefExternText(out, *a->aliasedType, false);
        out.append(";\r\n\r\n");
    }

    for(const Stmt* g : unit.globalConstants){
        if(!g || !g->isExtern || !g->varType || g->name.empty())
            continue;
        AppendAdhdCppExternAttributes(out, *g, siblingHeader);
        out.append(KeywordSemantics::s_Extern.data(), KeywordSemantics::s_Extern.size());
        out.push_back(' ');
        out.append(KeywordSemantics::s_Const.data(), KeywordSemantics::s_Const.size());
        out.push_back(' ');
        CppHeaderImportDetail::AppendTypeRefExternText(out, *g->varType, false);
        out.push_back(' ');
        out.append(g->name.data(), g->name.size());
        out.append(";\r\n\r\n");
    }

    for(const ClassDecl* c : unit.classes){
        if(!c || !c->isExtern)
            continue;
        AppendAdhdCppExternAttributes(out, *c, siblingHeader);
        out.append(KeywordSemantics::s_Extern.data(), KeywordSemantics::s_Extern.size());
        out.push_back(' ');
        out.append(KeywordSemantics::s_Class.data(), KeywordSemantics::s_Class.size());
        out.push_back(' ');
        out.append(c->name.data(), c->name.size());
        b8 emittedBase = false;
        const MStringView noCopyName = CppHeaderImportDetail::CppImporterSemantics::s_NoCopyBaseClass;
        const MStringView moveOnlyName = CppHeaderImportDetail::CppImporterSemantics::s_MoveOnlyBaseClass;
        if(!c->isCopyConstructible){
            const MStringView ownershipBaseName = (c->isMoveConstructible && c->isMoveAssignable) ? moveOnlyName : noCopyName;
            out.append(" : ");
            out.append(ownershipBaseName.data(), ownershipBaseName.size());
            emittedBase = true;
        }
        for(const TypeRef* iface : c->implementedInterfaces){
            if(!iface || iface->name.empty())
                continue;
            if(!c->isCopyConstructible && (iface->name == noCopyName || iface->name == moveOnlyName))
                continue;
            out.append(emittedBase ? ", " : " : ");
            CppHeaderImportDetail::AppendTypeRefExternText(out, *iface, false);
            emittedBase = true;
        }
        out.append("{\r\n");
        for(const FieldDecl* f : c->fields){
            if(!f || f->access != AccessSpecifier::Public || !f->type)
                continue;
            out.append("    ");
            if(f->isStatic){
                out.append(KeywordSemantics::s_Static.data(), KeywordSemantics::s_Static.size());
                out.push_back(' ');
            }
            CppHeaderImportDetail::AppendTypeRefExternText(out, *f->type, true);
            out.push_back(' ');
            out.append(f->name.data(), f->name.size());
            out.append(";\r\n");
        }
        for(const MethodDecl* m : c->methods){
            if(m && !(m->isOperator && !m->templateParams.empty()))
                AppendAdhdMethodExternDecl(out, *m, "    ", false, false);
        }
        out.append("};\r\n\r\n");
    }

    for(const MethodDecl* f : unit.freeFunctions){
        if(f && f->isExtern)
            AppendAdhdMethodExternDecl(out, *f, "", true, false, siblingHeader);
    }

    return out;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

