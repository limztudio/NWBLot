// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "parallel_graph.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 ParallelGraphValidator::validateBlock(const Span<Stmt* const> statements, MVector<ParseError>& errors){
    struct DeclaredTask{
        MStringView name;
        Stmt* stmt = nullptr;
    };
    MVector<DeclaredTask> declaredTasks(m_arena);
    b8 ok = true;

    const auto findDeclaredTask = [&](const MStringView targetName) -> Stmt*{
        for(const DeclaredTask& existing : declaredTasks){
            if(existing.name == targetName)
                return existing.stmt;
        }
        return nullptr;
    };

    const auto validateExprLambdas = [&](const auto& self, Expr* const expr) -> void{
        if(!expr)
            return;
        if(expr->kind == ExprKind::Lambda){
            if(!validateBlock(expr->lambdaBody, errors))
                ok = false;
        }
        self(self, expr->lhs);
        self(self, expr->rhs);
        for(Expr* const arg : expr->arguments)
            self(self, arg);
    };

    for(Stmt* const stmt : statements){
        if(!stmt)
            continue;

        if(stmt->initStmt)
            validateExprLambdas(validateExprLambdas, stmt->initStmt->expr);
        validateExprLambdas(validateExprLambdas, stmt->expr);
        validateExprLambdas(validateExprLambdas, stmt->condition);
        validateExprLambdas(validateExprLambdas, stmt->stepExpr);
        validateExprLambdas(validateExprLambdas, stmt->gpuCommandExpr);
        validateExprLambdas(validateExprLambdas, stmt->gpuForIndirectBuf);
        validateExprLambdas(validateExprLambdas, stmt->gpuForIndirectOffset);
        validateExprLambdas(validateExprLambdas, stmt->gpuForRangeExpr);
        for(Expr* const arg : stmt->arguments)
            validateExprLambdas(validateExprLambdas, arg);

        switch(stmt->kind){
        case StmtKind::ParallelBlock:
        case StmtKind::GpuFor:{
            stmt->parallelNeedsGpuFlush = false;
            if(stmt->kind == StmtKind::GpuFor)
                stmt->gpuForHasCpuConsumer = false;

            if(!stmt->name.empty() && findDeclaredTask(stmt->name) != nullptr){
                ReportAdhdDiagnostic(m_arena, errors, stmt->span, "duplicate task name in the same scope");
                ok = false;
            }

            for(usize dIdx = 0u; dIdx < stmt->parallelDependencies.size(); ++dIdx){
                const MStringView dep = stmt->parallelDependencies[dIdx];
                for(usize prevD = 0u; prevD < dIdx; ++prevD){
                    if(stmt->parallelDependencies[prevD] == dep){
                        ReportAdhdDiagnostic(m_arena, errors, stmt->span, "duplicate task dependency");
                        ok = false;
                        break;
                    }
                }
                if(!stmt->name.empty() && dep == stmt->name){
                    ReportAdhdDiagnostic(m_arena, errors, stmt->span, "task cannot depend on itself");
                    ok = false;
                    continue;
                }

                Stmt* const depStmt = findDeclaredTask(dep);
                if(!depStmt){
                    ReportAdhdDiagnostic(m_arena, errors, stmt->span, "task dependency must reference an earlier 'parallel' or 'gpu_for' task in the same scope");
                    ok = false;
                }
                else if(depStmt->kind == StmtKind::GpuFor){
                    if(stmt->kind == StmtKind::ParallelBlock){
                        depStmt->gpuForHasCpuConsumer = true;
                        stmt->parallelNeedsGpuFlush = true;
                    }
                }
                else if(depStmt->parallelNeedsGpuFlush)
                    stmt->parallelNeedsGpuFlush = true;
            }
            if(stmt->kind == StmtKind::GpuFor && stmt->parallelNeedsGpuFlush){
                for(const MStringView dep : stmt->parallelDependencies){
                    if(Stmt* producer = findDeclaredTask(dep); producer && producer->kind == StmtKind::GpuFor)
                        producer->gpuForHasCpuConsumer = true;
                }
            }

            if(!stmt->name.empty())
                declaredTasks.push_back(DeclaredTask{ stmt->name, stmt });
            if(!validateBlock(stmt->statements, errors))
                ok = false;
            break;
        }
        case StmtKind::Block:
        case StmtKind::ForRange:
        case StmtKind::ForIndex:
        case StmtKind::While:
        case StmtKind::DoWhile:
        case StmtKind::ParallelForRange:
        case StmtKind::ParallelForIndex:{
            if(!validateBlock(stmt->statements, errors))
                ok = false;
            break;
        }
        case StmtKind::If:{
            if(!validateBlock(stmt->statements, errors))
                ok = false;
            if(!validateBlock(stmt->elseStatements, errors))
                ok = false;
            break;
        }
        case StmtKind::Switch:{
            for(const SwitchCase& sc : stmt->switchCases){
                validateExprLambdas(validateExprLambdas, sc.matchExpr);
                if(!validateBlock(sc.statements, errors))
                    ok = false;
            }
            break;
        }
        case StmtKind::ExprStmt:{
            if(IsParallelWaitCallExpr(stmt->expr)){
                for(usize aIdx = 0u; aIdx < stmt->expr->arguments.size(); ++aIdx){
                    const Expr* arg = stmt->expr->arguments[aIdx];
                    if(!arg || arg->kind != ExprKind::Identifier){
                        ReportAdhdDiagnostic(m_arena, errors, stmt->span, "'wait' argument must be a 'parallel' task name");
                        ok = false;
                        continue;
                    }
                    for(usize prevA = 0u; prevA < aIdx; ++prevA){
                        const Expr* prevArg = stmt->expr->arguments[prevA];
                        if(prevArg && prevArg->kind == ExprKind::Identifier && prevArg->text == arg->text){
                            ReportAdhdDiagnostic(m_arena, errors, stmt->span, "duplicate task name in 'wait' statement");
                            ok = false;
                            break;
                        }
                    }
                    Stmt* const foundTask = findDeclaredTask(arg->text);
                    if(!foundTask){
                        ReportAdhdDiagnostic(m_arena, errors, stmt->span, "'wait' target must reference an earlier 'parallel' or 'gpu_for' task in the same scope");
                        ok = false;
                    }
                    else if(foundTask->kind == StmtKind::GpuFor){
                        foundTask->gpuForHasCpuConsumer = true;
                    }
                }
            }
            break;
        }
        default:
            break;
        }
    }

    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

