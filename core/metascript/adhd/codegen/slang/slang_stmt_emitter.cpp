// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_stmt_emitter.h"
#include "slang_semantics.h"
#include "../codegen_common.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_slang_stmt_emitter{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 StmtEndsWithTerminalJump(const Stmt& stmt)noexcept{
    if(IsTerminalJumpStmtKind(stmt.kind))
        return true;
    if(stmt.kind == StmtKind::Block && !stmt.statements.empty()){
        for(usize i = stmt.statements.size(); i > 0u; --i){
            if(stmt.statements[i - 1u])
                return StmtEndsWithTerminalJump(*stmt.statements[i - 1u]);
        }
    }
    return false;
}

[[nodiscard]] b8 StatementsEndWithTerminalJump(const Span<const Stmt* const> stmts)noexcept{
    for(usize i = stmts.size(); i > 0u; --i){
        if(stmts[i - 1u])
            return StmtEndsWithTerminalJump(*stmts[i - 1u]);
    }
    return false;
}

void EmitBranchHint(MString& out, const BranchHintKind::Enum hint, const u32 indent){
    if(hint == BranchHintKind::None)
        return;
    EmitCodegenIndent(out, indent);
    out.append(hint == BranchHintKind::Branch ? "[branch]\r\n" : "[flatten]\r\n");
}

void EmitLoopHint(MString& out, const LoopHintKind::Enum hint, const MStringView countText, const u32 indent){
    if(hint == LoopHintKind::None)
        return;
    EmitCodegenIndent(out, indent);
    if(hint == LoopHintKind::Loop){
        out.append("[loop]\r\n");
        return;
    }
    if(!countText.empty()){
        out.append("[unroll(");
        out.append(countText.data(), countText.size());
        out.append(")]\r\n");
        return;
    }
    out.append("[unroll]\r\n");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void SlangStmtEmitter::emitStatementList(MString& out, const Span<const Stmt* const> statements, const u32 indent)const{
    for(const Stmt* stmt : statements){
        if(stmt)
            emitStmt(out, *stmt, indent);
    }
}

void SlangStmtEmitter::emitStmt(MString& out, const Stmt& stmt, const u32 indent)const{
    const SymbolTable& symbols = m_typeEmitter.symbols();

    switch(stmt.kind){
    case StmtKind::Block:{
        EmitCodegenIndent(out, indent);
        out.append("{\r\n");
        emitStatementList(out, stmt.statements, indent + 1u);
        EmitCodegenIndent(out, indent);
        out.append("}\r\n");
        break;
    }
    case StmtKind::VarDecl:{
        if(stmt.isGroupShared)
            break;
        const TypeRef* effectiveType = (stmt.varType && !stmt.varType->isAuto) ? stmt.varType : stmt.inferredAutoType;
        const MStringView baseType = effectiveType ? symbols.resolveBaseTypeName(effectiveType->name) : MStringView{};
        EmitCodegenIndent(out, indent);
        if(stmt.isConst)
            out.append("const ");
        if(effectiveType)
            m_typeEmitter.emitType(out, *effectiveType);
        out.push_back(' ');
        out.append(stmt.name.data(), stmt.name.size());
        if(stmt.isCtorInit){
            out.append(" = ");
            if(baseType == "Optional" && stmt.arguments.empty()){
                out.append("none");
            }
            else if(baseType == "Array" && stmt.arguments.empty()){
                out.append("{}");
            }
            else if(!SlangSemantics::MapBuiltinValueType(baseType).empty()){
                m_exprEmitter.emitBuiltinConstructExpr(out, baseType, stmt.arguments);
            }
            else{
                if(effectiveType)
                    m_typeEmitter.emitType(out, *effectiveType);
                out.push_back('(');
                for(usize i = 0u; i < stmt.arguments.size(); ++i){
                    if(i > 0u)
                        out.append(", ");
                    if(stmt.arguments[i])
                        m_exprEmitter.emitExpr(out, *stmt.arguments[i]);
                }
                out.push_back(')');
            }
        }
        else if(stmt.expr){
            out.append(" = ");
            m_exprEmitter.emitExpr(out, *stmt.expr);
        }
        else if(effectiveType){
            if(baseType == "Optional"){
                out.append(" = none");
            }
            else if(baseType == "Array"){
                out.append(" = {}");
            }
            else if(SymbolTable::IsShaderOpaqueHandleType(baseType)){
            }
            else if(const ClassDecl* cls = symbols.findClass(baseType)){
                if(SlangTypeEmitter::HasExplicitDefaultCtor(*cls) || SlangTypeEmitter::HasSynthesizedDefaultCtor(*cls)){
                    out.append(" = ");
                    m_typeEmitter.emitType(out, *effectiveType);
                    out.append("()");
                }
                else{
                    out.append(" = {}");
                }
            }
        }
        out.append(";\r\n");
        break;
    }
    case StmtKind::ExprStmt:{
        EmitCodegenIndent(out, indent);
        if(stmt.expr)
            m_exprEmitter.emitExpr(out, *stmt.expr);
        out.append(";\r\n");
        break;
    }
    case StmtKind::Return:{
        EmitCodegenIndent(out, indent);
        out.append("return");
        if(stmt.expr){
            out.push_back(' ');
            m_exprEmitter.emitExpr(out, *stmt.expr);
        }
        out.append(";\r\n");
        break;
    }
    case StmtKind::If:{
        __hidden_adhd_slang_stmt_emitter::EmitBranchHint(out, stmt.branchHint, indent);
        EmitCodegenIndent(out, indent);
        out.append("if(");
        if(stmt.condition)
            m_exprEmitter.emitExpr(out, *stmt.condition, true);
        out.append("){\r\n");
        emitStatementList(out, stmt.statements, indent + 1u);
        EmitCodegenIndent(out, indent);
        out.append("}\r\n");
        if(!stmt.elseStatements.empty()){
            EmitCodegenIndent(out, indent);
            out.append("else{\r\n");
            emitStatementList(out, stmt.elseStatements, indent + 1u);
            EmitCodegenIndent(out, indent);
            out.append("}\r\n");
        }
        break;
    }
    case StmtKind::Switch:{
        emitSwitchStmt(out, stmt, indent);
        break;
    }
    case StmtKind::ForRange:{
        const TypeRef* containerType = stmt.expr ? symbols.unwrapTypeAlias(stmt.expr->cachedTypeRef) : nullptr;
        const TypeRef* elemType = (containerType && !containerType->templateArgs.empty() && containerType->templateArgs[0].type)
            ? containerType->templateArgs[0].type
            : stmt.varType;
        const u32 idxId = m_forRangeCounter++;
        MString idxName(m_arena);
        idxName.append("__adhd_idx_");
        AppendUnsignedDecimal(idxName, idxId);

        __hidden_adhd_slang_stmt_emitter::EmitLoopHint(out, stmt.loopHint, stmt.loopUnrollCount, indent);
        EmitCodegenIndent(out, indent);
        out.append("for(uint ");
        out.append(idxName.data(), idxName.size());
        out.append(" = 0u; ");
        out.append(idxName.data(), idxName.size());
        out.append(" < ");
        if(containerType && containerType->templateArgs.size() >= 2u)
            m_typeEmitter.emitTypeArg(out, containerType->templateArgs[1]);
        else
            out.push_back('0');
        out.append("; ++");
        out.append(idxName.data(), idxName.size());
        out.append("){\r\n");

        EmitCodegenIndent(out, indent + 1u);
        if(stmt.rangeMode == ParamPassingMode::In)
            out.append("const ");
        if(elemType && !elemType->isAuto)
            m_typeEmitter.emitType(out, *elemType);
        out.push_back(' ');
        out.append(stmt.name.data(), stmt.name.size());
        out.append(" = (");
        if(stmt.expr)
            m_exprEmitter.emitExpr(out, *stmt.expr);
        out.append(")[");
        out.append(idxName.data(), idxName.size());
        out.append("];\r\n");

        emitStatementList(out, stmt.statements, indent + 1u);
        EmitCodegenIndent(out, indent);
        out.append("}\r\n");
        break;
    }
    case StmtKind::ForIndex:{
        __hidden_adhd_slang_stmt_emitter::EmitLoopHint(out, stmt.loopHint, stmt.loopUnrollCount, indent);
        EmitCodegenIndent(out, indent);
        out.append("for(");
        if(stmt.initStmt && stmt.initStmt->kind == StmtKind::VarDecl){
            const TypeRef* initType = (stmt.initStmt->varType && !stmt.initStmt->varType->isAuto) ? stmt.initStmt->varType : stmt.initStmt->inferredAutoType;
            if(initType)
                m_typeEmitter.emitType(out, *initType);
            out.push_back(' ');
            out.append(stmt.initStmt->name.data(), stmt.initStmt->name.size());
            out.append(" = ");
            if(stmt.initStmt->expr)
                m_exprEmitter.emitExpr(out, *stmt.initStmt->expr);
            else if(stmt.initStmt->isCtorInit && !stmt.initStmt->arguments.empty() && stmt.initStmt->arguments[0])
                m_exprEmitter.emitExpr(out, *stmt.initStmt->arguments[0]);
            else
                out.push_back('0');
        }
        else if(stmt.initStmt && stmt.initStmt->kind == StmtKind::ExprStmt && stmt.initStmt->expr){
            m_exprEmitter.emitExpr(out, *stmt.initStmt->expr);
        }
        out.append("; ");
        if(stmt.condition)
            m_exprEmitter.emitExpr(out, *stmt.condition, true);
        out.append("; ");
        if(stmt.stepExpr)
            m_exprEmitter.emitExpr(out, *stmt.stepExpr);
        out.append("){\r\n");
        emitStatementList(out, stmt.statements, indent + 1u);
        EmitCodegenIndent(out, indent);
        out.append("}\r\n");
        break;
    }
    case StmtKind::While:{
        __hidden_adhd_slang_stmt_emitter::EmitLoopHint(out, stmt.loopHint, stmt.loopUnrollCount, indent);
        EmitCodegenIndent(out, indent);
        out.append("while(");
        if(stmt.condition)
            m_exprEmitter.emitExpr(out, *stmt.condition, true);
        out.append("){\r\n");
        emitStatementList(out, stmt.statements, indent + 1u);
        EmitCodegenIndent(out, indent);
        out.append("}\r\n");
        break;
    }
    case StmtKind::DoWhile:{
        __hidden_adhd_slang_stmt_emitter::EmitLoopHint(out, stmt.loopHint, stmt.loopUnrollCount, indent);
        EmitCodegenIndent(out, indent);
        out.append("do{\r\n");
        emitStatementList(out, stmt.statements, indent + 1u);
        EmitCodegenIndent(out, indent);
        out.append("}while(");
        if(stmt.condition)
            m_exprEmitter.emitExpr(out, *stmt.condition, true);
        out.append(");\r\n");
        break;
    }
    case StmtKind::Break:{
        EmitCodegenIndent(out, indent);
        out.append("break;\r\n");
        break;
    }
    case StmtKind::Continue:{
        EmitCodegenIndent(out, indent);
        out.append("continue;\r\n");
        break;
    }
    case StmtKind::Discard:{
        EmitCodegenIndent(out, indent);
        out.append("discard;\r\n");
        break;
    }
    default:
        break;
    }
}

void SlangStmtEmitter::emitSwitchStmt(MString& out, const Stmt& stmt, const u32 indent)const{
    if(stmt.lowerSwitchToIfChain){
        b8 hasAnyBranch = false;
        for(const SwitchCase& sc : stmt.switchCases){
            if(!sc.isDefault){
                hasAnyBranch = true;
                break;
            }
        }
        if(hasAnyBranch)
            __hidden_adhd_slang_stmt_emitter::EmitBranchHint(out, stmt.branchHint, indent);
        b8 firstBranch = true;
        const SwitchCase* defaultCase = nullptr;
        for(const SwitchCase& sc : stmt.switchCases){
            if(sc.isDefault){
                defaultCase = &sc;
                continue;
            }
            EmitCodegenIndent(out, indent);
            out.append(firstBranch ? "if((" : "else if((");
            firstBranch = false;
            if(stmt.expr)
                m_exprEmitter.emitExpr(out, *stmt.expr);
            out.append(") == (");
            if(sc.matchExpr)
                m_exprEmitter.emitExpr(out, *sc.matchExpr);
            out.append(")){\r\n");
            for(usize i = 0u; i < sc.statements.size(); ++i){
                const Stmt* child = sc.statements[i];
                if(child && !(child->kind == StmtKind::Break && i + 1u == sc.statements.size()))
                    emitStmt(out, *child, indent + 1u);
            }
            EmitCodegenIndent(out, indent);
            out.append("}\r\n");
        }
        if(defaultCase){
            EmitCodegenIndent(out, indent);
            out.append(firstBranch ? "{\r\n" : "else{\r\n");
            for(usize i = 0u; i < defaultCase->statements.size(); ++i){
                const Stmt* child = defaultCase->statements[i];
                if(child && !(child->kind == StmtKind::Break && i + 1u == defaultCase->statements.size()))
                    emitStmt(out, *child, indent + 1u);
            }
            EmitCodegenIndent(out, indent);
            out.append("}\r\n");
        }
        return;
    }

    __hidden_adhd_slang_stmt_emitter::EmitBranchHint(out, stmt.branchHint, indent);
    EmitCodegenIndent(out, indent);
    out.append("switch(");
    if(stmt.expr)
        m_exprEmitter.emitExpr(out, *stmt.expr, true);
    out.append("){\r\n");
    for(const SwitchCase& sc : stmt.switchCases){
        EmitCodegenIndent(out, indent);
        if(sc.isDefault){
            out.append("default:{\r\n");
        }
        else{
            out.append("case ");
            if(sc.matchExpr)
                m_exprEmitter.emitExpr(out, *sc.matchExpr);
            out.append(":{\r\n");
        }
        emitStatementList(out, sc.statements, indent + 1u);
        if(!__hidden_adhd_slang_stmt_emitter::StatementsEndWithTerminalJump(sc.statements)){
            EmitCodegenIndent(out, indent + 1u);
            out.append("break;\r\n");
        }
        EmitCodegenIndent(out, indent);
        out.append("}\r\n");
    }
    EmitCodegenIndent(out, indent);
    out.append("}\r\n");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

