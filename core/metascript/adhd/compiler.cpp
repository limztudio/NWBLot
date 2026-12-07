// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "compiler.h"

#include "cache_utils.h"
#include "clang/cpp_extern_trait_resolver.h"
#include "clang/cpp_header_importer.h"
#include "slang/slang_extern_resolver.h"
#include "slang/slang_header_importer.h"
#include "codegen/codegen_common.h"
#include "codegen/cpp/cpp_backend.h"
#include "codegen/slang/slang_backend.h"
#include "parser/decl_parser.h"
#include "sema/type_checker.h"
#include "sema/type_utils.h"

#include <core/metascript/arena_names.h>
#include <core/metascript/preprocessor_semantics.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


thread_local AstNodePool* AstNodePool::s_ActivePool = nullptr;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 Compiler::Compile(const CompileOptions& options, MetaArena& arena, CompileResult& outResult){
    const MStringView preludeError = BuiltinPreludeLoadError();
    if(!preludeError.empty()){
        outResult.errors.push_back(ParseError{1u, 1u, MString(preludeError.data(), preludeError.size(), arena)});
        return false;
    }

    Alloc::ScratchArena scratchArena(MetascriptArenaScope::s_ParserScratch);

    Preprocessor preprocessor(arena, scratchArena, outResult.errors, options.includeResolver, false, options.allowShaderFragmentIncludes);
    for(const MString& defText : options.macroDefinitions){
        const MStringView defView(defText.data(), defText.size());
        if(defView.empty())
            continue;
        const usize eqPos = defView.find('=');
        if(eqPos != MStringView::npos)
            preprocessor.defineObjectMacro(defView.substr(0u, eqPos), defView.substr(eqPos + 1u));
        else
            preprocessor.defineObjectMacro(defView, PreprocessorSemantics::s_DefaultDefinedMacroBody);
    }
    if(!preprocessor.process(options.source, outResult.preprocessedSource))
        return false;

    const b8 skippedGeneratedInclude = preprocessor.skippedGeneratedInclude();
    outResult.unit.skippedGeneratedInclude = skippedGeneratedInclude;
    outResult.unit.mainFileSkippedGeneratedInclude = preprocessor.mainFileSkippedGeneratedInclude();

    const Span<const MString> incFiles = preprocessor.includedFiles();
    const Span<const MString> incResolvedKeys = preprocessor.includedFileResolvedKeys();
    for(usize i = 0u; i < incFiles.size(); ++i){
        const MString& inc = incFiles[i];
        const MStringView incView(inc.data(), inc.size());
        if(!PreprocessorSemantics::IsAllowedIncludePath(incView, false, options.allowShaderFragmentIncludes)){
            outResult.errors.push_back(ParseError{1u, 1u, MString("#include in adhd may only include '.adhd' files; bind C++ headers via typed 'extern' declarations and separate '.h'/'.cpp' files", arena)});
            return false;
        }
        if(HasAdhdExtension(incView)){
            outResult.unit.includedAdhdFiles.push_back(inc);
            if(i < incResolvedKeys.size())
                outResult.unit.includedAdhdResolvedKeys.push_back(incResolvedKeys[i]);
            else
                outResult.unit.includedAdhdResolvedKeys.push_back(MString(arena));
        }
    }
    outResult.unit.sourceVirtualFilePath = InternArenaString(arena, options.virtualFilePath);
    outResult.unit.sourceFiles.clear();
    outResult.unit.sourceFiles.emplace_back(options.virtualFilePath.data(), options.virtualFilePath.size(), arena);

    const Span<const MString> resolvedIncludes = preprocessor.resolvedIncludedFiles();
    const Span<const u8> resolvedSkippedFlags = preprocessor.resolvedFileSkippedGeneratedIncludes();
    for(usize i = 0u; i < resolvedIncludes.size(); ++i){
        const MString& resInc = resolvedIncludes[i];
        outResult.unit.resolvedIncludedFiles.push_back(resInc);
        outResult.unit.sourceFiles.push_back(resInc);
        if(i < resolvedSkippedFlags.size() && resolvedSkippedFlags[i] != 0u)
            outResult.unit.skippedGeneratedIncludeFiles.push_back(resInc);
        const MStringView resView(resInc.data(), resInc.size());
        if(HasAdhdExtension(resView)){
            MString canonical = options.includeResolver
                ? options.includeResolver->resolveCanonicalIncludePath(resView, arena)
                : MString(arena);
            outResult.unit.resolvedAdhdIncludes.push_back(TranslationUnit::ResolvedAdhdInclude{ resInc, Move(canonical) });
        }
    }

    const MStringView activeSource(outResult.preprocessedSource.data(), outResult.preprocessedSource.size());
    ParserCursor cursor(activeSource, arena, scratchArena, outResult.errors, &preprocessor);
    DeclParser declParser(cursor, activeSource, &preprocessor);
    declParser.setReservedShaderDefines(options.reservedShaderDefines);

    if(!declParser.parseTranslationUnit(outResult.unit))
        return false;

    {
        MVector<MString> traitDefines(arena);
        MStringMap<u8> seenTraitDefines(arena);
        const auto addDefine = [&](const MString& def){
            if(!def.empty())
                CacheDetail::AddExistingUnique(traitDefines, seenTraitDefines, def);
        };
        for(const MString& def : options.cppDefines)
            addDefine(def);
        for(const MString& def : options.macroDefinitions)
            addDefine(def);

        MVector<MString> resolvedCppHeaders(arena);
        CppExternTraitResolveOptions traitOpts;
        traitOpts.includeDirectories = options.cppIncludeDirectories;
        traitOpts.defines = Span<const MString>(traitDefines.data(), traitDefines.size());
        traitOpts.compilerArgs = options.cppCompilerArgs;
        traitOpts.enableAutoProjectIncludes = options.enableAutoProjectCppIncludes;
        traitOpts.useDiskCache = true;
        traitOpts.outProjectIncludedFiles = &resolvedCppHeaders;
        CppExternTraitResolver::ResolveTranslationUnitTraits(traitOpts, arena, outResult.unit);

        if(!resolvedCppHeaders.empty()){
            MStringMap<u8> seenResolvedFiles(arena);
            for(const MString& existing : outResult.unit.resolvedIncludedFiles)
                seenResolvedFiles.emplace(existing, 1u);
            for(const MString& cppHdr : resolvedCppHeaders){
                const MStringView hdrView(cppHdr.data(), cppHdr.size());
                if(hdrView.empty() || hdrView.ends_with(ContractSemantics::s_GeneratedHeaderSuffix))
                    continue;
                CacheDetail::AddExistingUnique(outResult.unit.resolvedIncludedFiles, seenResolvedFiles, cppHdr);
            }
        }
    }

    {
        MVector<ImportedCppHeader> allCppHeaders(arena);
        for(const ImportedCppHeader& hdr : outResult.unit.importedCppHeaders)
            allCppHeaders.push_back(hdr);
        for(const MString& cliHdr : options.cppHeaders){
            if(cliHdr.empty())
                continue;
            ImportedCppHeader entry;
            entry.headerPath = MStringView(cliHdr.data(), cliHdr.size());
            entry.span = SourceSpan{ 1u, 1u };
            b8 isQuoted = false;
            const MStringView strippedPath = StripHeaderDelimiters(entry.headerPath, nullptr, &isQuoted);
            if(strippedPath.empty())
                continue;
            entry.isSystemHeader = !isQuoted;
            allCppHeaders.push_back(entry);
        }

        if(!allCppHeaders.empty()){
            CppHeaderImportOptions importOptions;
            importOptions.headers = Span<const ImportedCppHeader>(allCppHeaders.data(), allCppHeaders.size());
            importOptions.includeDirectories = options.cppIncludeDirectories;
            importOptions.defines = options.cppDefines;
            importOptions.compilerArgs = options.cppCompilerArgs;
            importOptions.enableAutoProjectIncludes = options.enableAutoProjectCppIncludes;

            if(!CppHeaderImporter::ImportHeaders(importOptions, arena, outResult.unit, outResult.errors))
                return false;
        }
    }

    if(options.outEmittedCppExterns)
        *options.outEmittedCppExterns = CppHeaderImporter::FormatExternAdhd(outResult.unit, arena);

    {
        MVector<MString> slangSearchDirs(arena);
        SlangRuntime::BuildSearchDirectories(options.virtualFilePath, options.slangIncludeDirectories, arena, slangSearchDirs);

        MVector<MString> allSlangDefines(arena);
        MStringMap<u8> seenSlangDefines(arena);
        const auto addSlangDefine = [&](const MString& def){
            if(!def.empty())
                CacheDetail::AddExistingUnique(allSlangDefines, seenSlangDefines, def);
        };
        for(const MString& def : options.slangDefines)
            addSlangDefine(def);
        for(const MString& def : options.macroDefinitions)
            addSlangDefine(def);

        SlangExternResolveOptions slangResolveOpts;
        slangResolveOpts.searchDirectories = Span<const MString>(slangSearchDirs.data(), slangSearchDirs.size());
        slangResolveOpts.defines = Span<const MString>(allSlangDefines.data(), allSlangDefines.size());
        if(!SlangExternResolver::ResolveTranslationUnit(slangResolveOpts, arena, outResult.unit, outResult.errors))
            return false;

        MVector<ImportedSlangHeader> allSlangHeaders(arena);
        for(const ImportedSlangHeader& hdr : outResult.unit.importedSlangHeaders)
            allSlangHeaders.push_back(hdr);
        for(const MString& cliHdr : options.slangHeaders){
            if(cliHdr.empty())
                continue;
            ImportedSlangHeader entry;
            entry.headerPath = MStringView(cliHdr.data(), cliHdr.size());
            entry.span = SourceSpan{ 1u, 1u };
            b8 hasAngles = false;
            const MStringView strippedPath = StripHeaderDelimiters(entry.headerPath, &hasAngles, nullptr);
            if(strippedPath.empty())
                continue;
            entry.isSystemHeader = hasAngles;
            allSlangHeaders.push_back(entry);
        }

        if(!allSlangHeaders.empty()){
            SlangHeaderImportOptions slangImportOpts;
            slangImportOpts.headers = Span<const ImportedSlangHeader>(allSlangHeaders.data(), allSlangHeaders.size());
            slangImportOpts.searchDirectories = Span<const MString>(slangSearchDirs.data(), slangSearchDirs.size());
            slangImportOpts.defines = Span<const MString>(allSlangDefines.data(), allSlangDefines.size());

            if(!SlangHeaderImporter::ImportHeaders(slangImportOpts, arena, outResult.unit, outResult.errors))
                return false;
        }
    }

    if(options.outEmittedSlangExterns)
        *options.outEmittedSlangExterns = SlangHeaderImporter::FormatExternAdhd(outResult.unit, arena);

    const MString derivedNamespace = options.customNamespace.empty() ? DeriveNamespaceFromPath(options.virtualFilePath, arena) : MString(arena);
    const MStringView rawNamespacePath = options.customNamespace.empty() ? MStringView(derivedNamespace.data(), derivedNamespace.size()) : options.customNamespace;
    const MStringView namespacePath = InternArenaString(arena, rawNamespacePath);
    outResult.unit.shaderVirtualFilePath = InternArenaString(
        arena,
        options.shaderVirtualFilePath.empty() ? options.virtualFilePath : options.shaderVirtualFilePath
    );
    outResult.unit.cppNamespace = namespacePath;

    TypeChecker typeChecker(arena, outResult.symbols);
    typeChecker.setCookTimeDeferOptions(options.cookTimeDeferMode, options.deferGpuCodeOnMissingGeneratedInclude, options.isStandaloneShaderSource);
    if(!typeChecker.checkTranslationUnit(outResult.unit, outResult.errors))
        return false;

    if(options.emitCpp){
        const MString headerFilename = DeriveHeaderFilename(options.virtualFilePath, arena);
        if(!CppBackend::Emit(
            outResult.unit,
            outResult.symbols,
            namespacePath,
            MStringView(headerFilename.data(), headerFilename.size()),
            arena,
            outResult.generatedHeader,
            outResult.generatedSource,
            outResult.errors,
            options.namespacePreambles,
            options.subsystemConfig
        )){
            return false;
        }
    }

    if(outResult.unit.hasGpuCode && outResult.unit.cookTimeDeferMode == CookTimeDeferMode::None){
        if(!SlangBackend::Emit(outResult.unit, outResult.symbols, namespacePath, arena, outResult.generatedSlang, outResult.errors, &outResult.slangMetadata))
            return false;
    }

    return outResult.errors.empty();
}

MString Compiler::DeriveNamespaceFromPath(const MStringView virtualFilePath, MetaArena& arena){
    MString ns(arena);
    ns.append(ContractSemantics::s_DefaultRootNamespace.data(), ContractSemantics::s_DefaultRootNamespace.size());

    if(
        virtualFilePath.empty()
        || GlobalFilesystemPathDetail::IsSeparator(virtualFilePath[0])
        || GlobalFilesystemPathDetail::RootNameLength(virtualFilePath) != 0u
    )
        return ns;

    usize lastSlash = virtualFilePath.size();
    for(usize i = 0u; i < virtualFilePath.size(); ++i){
        if(GlobalFilesystemPathDetail::IsSeparator(virtualFilePath[i]))
            lastSlash = i;
    }

    if(lastSlash == virtualFilePath.size() || lastSlash == 0u)
        return ns;

    constexpr MStringView s_Sep = ContractSemantics::s_CppScopeSeparator;
    const MStringView dirPart = virtualFilePath.substr(0u, lastSlash);
    usize segStart = 0u;
    for(usize i = 0u; i <= dirPart.size(); ++i){
        if(i == dirPart.size() || GlobalFilesystemPathDetail::IsSeparator(dirPart[i])){
            if(i > segStart){
                const MStringView seg = dirPart.substr(segStart, i - segStart);
                if(seg != "." && seg != ".."){
                    const usize previousSize = ns.size();
                    ns.append(s_Sep.data(), s_Sep.size());
                    AppendPascalCaseIdentifierSegment(seg, ns);
                    if(ns.size() == previousSize + s_Sep.size())
                        ns.erase(previousSize);
                }
            }
            segStart = i + 1u;
        }
    }

    return ns;
}

MString Compiler::DeriveOutputFilename(const MStringView virtualFilePath, const MStringView suffix, MetaArena& arena){
    return DeriveGeneratedOutputName(virtualFilePath, suffix, arena);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

