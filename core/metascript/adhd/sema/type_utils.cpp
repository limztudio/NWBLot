// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "type_utils.h"
#include "builtin_type_tables.h"
#include "builtin_function_tables.h"

#include "../cache_utils.h"
#include "../clang/cpp_extern_trait_resolver.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/adhd/parser/decl_parser.h>
#include <core/metascript/arena_names.h>
#include <core/metascript/literal_decoder.h>

#include <global/filesystem.h>
#include <global/hash_utils.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_type_utils{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using namespace BuiltinTableDetail;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename EntryT, usize N>
[[nodiscard]] constexpr const EntryT* FindBuiltinByAdhdName(const Array<EntryT, N>& table, const MStringView name)noexcept{
    for(const EntryT& info : table){
        if(info.adhdName == name)
            return &info;
    }
    return nullptr;
}

template<typename EntryT, usize N>
[[nodiscard]] constexpr const EntryT* FindBuiltinByRule(const Array<EntryT, N>& table, const BuiltinFunctionArgRule::Enum rule)noexcept{
    for(const EntryT& info : table){
        if(info.rule == rule)
            return &info;
    }
    return nullptr;
}

[[nodiscard]] MStringView ResolveBuiltinScopePrefix(const MStringView scopeTypeName)noexcept{
    if(const BuiltinObjectTypeInfo* objInfo = FindBuiltinObjectType(scopeTypeName))
        return objInfo->cppExportName;
    if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(scopeTypeName))
        return !genericInfo->slangExportName.empty() ? genericInfo->slangExportName : genericInfo->cppExportName;
    if(const BuiltinEnumInfo* enumInfo = FindBuiltinEnum(scopeTypeName))
        return enumInfo->cppScopeName;
    return {};
}

struct StringViewPair{
    MStringView first;
    MStringView second;

    [[nodiscard]] b8 operator==(const StringViewPair& rhs)const noexcept{
        return first == rhs.first && second == rhs.second;
    }
};

struct StringViewPairHash{
    [[nodiscard]] usize operator()(const StringViewPair& key)const noexcept{
        const u64 h0 = ComputeFnv64Bytes(key.first.data(), key.first.size());
        const u64 h1 = ComputeFnv64Bytes(key.second.data(), key.second.size());
        return static_cast<usize>(MixMurmur64Finalizer(h0 ^ MixMurmur64Finalizer(h1)));
    }
};

template<typename MapT, typename ValueT>
void IndexScopedSymbolKey(MapT& map, const MStringView cppExportName, const ValueT value, const b8 allowArenaTemplateScope){
    constexpr MStringView s_ScopeSep = ContractSemantics::s_CppScopeSeparator;
    constexpr MStringView s_ArenaSuffix = ContractSemantics::s_CppArenaTemplateScopeSep;
    if(const usize sepPos = cppExportName.rfind(s_ScopeSep); sepPos != MStringView::npos){
        const MStringView prefix = cppExportName.substr(0u, sepPos);
        const MStringView member = cppExportName.substr(sepPos + s_ScopeSep.size());
        if(!prefix.empty() && !member.empty())
            map.emplace(StringViewPair{ prefix, member }, value);
    }
    if(allowArenaTemplateScope){
        if(const usize arenaSepPos = cppExportName.rfind(s_ArenaSuffix); arenaSepPos != MStringView::npos){
            const MStringView prefix = cppExportName.substr(0u, arenaSepPos);
            const MStringView member = cppExportName.substr(arenaSepPos + s_ArenaSuffix.size());
            if(!prefix.empty() && !member.empty())
                map.emplace(StringViewPair{ prefix, member }, value);
        }
    }
}

[[nodiscard]] const BuiltinImplicitConversionInfo* FindImplicitConversion(const MStringView fromTypeName, const MStringView toTypeName)noexcept{
    for(const BuiltinImplicitConversionInfo& info : s_BuiltinImplicitConversions){
        if(info.fromTypeName == fromTypeName && info.toTypeName == toTypeName)
            return &info;
    }
    return nullptr;
}

[[nodiscard]] const BuiltinNonCopyableBaseInterfaceInfo* FindNonCopyableBaseInterface(const MStringView name)noexcept{
    for(const BuiltinNonCopyableBaseInterfaceInfo& entry : s_NonCopyableBaseInterfaces){
        if(entry.ifaceName == name)
            return &entry;
    }
    return nullptr;
}

class StaticBuiltinTableIndex final{
public:
    template<typename MapT, typename KeyT>
    [[nodiscard]] static auto FindPtr(const MapT& map, const KeyT& key)noexcept{
        const auto it = map.find(key);
        return (it != map.end()) ? it->second : decltype(it->second){ nullptr };
    }


public:
    StaticBuiltinTableIndex()
        : m_arena(MetascriptArenaScope::s_ParserScratch)
        , m_objectTypeByName(m_arena)
        , m_enumByName(m_arena)
        , m_enumEntryByKey(m_arena)
        , m_genericTypeByName(m_arena)
        , m_unalignedVectorByName(m_arena)
        , m_simdVectorByName(m_arena)
        , m_simdMatrixByName(m_arena)
        , m_memberMethodByName(m_arena)
        , m_receiverMethodByKey(m_arena)
        , m_fieldByKey(m_arena)
        , m_functionByName(m_arena)
        , m_scopedFunctionByKey(m_arena)
        , m_specialFunctionByName(m_arena)
        , m_simdLaneZeroRuleByName(m_arena)
        , m_specialMethodByName(m_arena)
        , m_shaderOnlyTypeSlangByName(m_arena)
        , m_shaderFunctionSlangByName(m_arena)
        , m_shaderConstantByName(m_arena)
        , m_simdRegisterFieldReceivers(m_arena)
    {
        for(const BuiltinObjectTypeInfo& info : s_BuiltinObjectTypes){
            m_objectTypeByName.emplace(info.adhdName, &info);
            if(info.isShaderOnly)
                m_shaderOnlyTypeSlangByName.emplace(info.adhdName, !info.slangExportName.empty() ? info.slangExportName : info.cppExportName);
        }
        for(const BuiltinEnumInfo& info : s_BuiltinShaderEnums){
            m_enumByName.emplace(info.adhdName, &info);
            if(info.isShaderOnly)
                m_shaderOnlyTypeSlangByName.emplace(info.adhdName, info.cppTypeName);
        }
        for(const BuiltinEnumEntryInfo& entry : s_BuiltinShaderEnumEntries)
            m_enumEntryByKey.insert(StringViewPair{ entry.adhdEnumName, entry.entryName });
        for(const BuiltinGenericTypeInfo& info : s_BuiltinGenericTypes){
            m_genericTypeByName.emplace(info.adhdName, &info);
            if(info.isShaderOnly)
                m_shaderOnlyTypeSlangByName.emplace(info.adhdName, !info.slangExportName.empty() ? info.slangExportName : info.cppExportName);
        }
        for(const BuiltinUnalignedVectorInfo& info : s_BuiltinUnalignedVectorTypes)
            m_unalignedVectorByName.emplace(info.adhdName, &info);
        for(const BuiltinSimdVectorInfo& info : s_BuiltinSimdVectorTypes){
            m_simdVectorByName.emplace(info.adhdName, &info);
            if(info.isShaderOnly)
                m_shaderOnlyTypeSlangByName.emplace(info.adhdName, info.cppExportName);
        }
        for(const BuiltinSimdMatrixInfo& info : s_BuiltinSimdMatrixTypes)
            m_simdMatrixByName.emplace(info.adhdName, &info);
        for(const BuiltinMemberMethodInfo& info : s_BuiltinMemberMethods)
            m_memberMethodByName.emplace(info.methodName, &info);
        for(const BuiltinReceiverMethodInfo& info : s_BuiltinReceiverMethods)
            m_receiverMethodByKey.emplace(StringViewPair{ info.receiverTypeName, info.methodName }, &info);
        for(const BuiltinFieldInfo& info : s_BuiltinFields){
            m_fieldByKey.emplace(StringViewPair{ info.receiverTypeName, info.fieldName }, &info);
            const auto vIt = m_simdVectorByName.find(info.fieldTypeName);
            const auto mIt = m_simdMatrixByName.find(info.fieldTypeName);
            const b8 isSimdReg = (vIt != m_simdVectorByName.end() && vIt->second->cppExportName == vIt->second->regCppType)
                || (mIt != m_simdMatrixByName.end() && mIt->second->cppExportName == mIt->second->regCppType);
            if(isSimdReg)
                m_simdRegisterFieldReceivers.insert(info.receiverTypeName);
        }
        for(const BuiltinFunctionInfo& info : s_BuiltinFunctions){
            m_functionByName.emplace(info.adhdName, &info);
            IndexScopedSymbolKey(m_scopedFunctionByKey, info.cppExportName, &info, true);
            if(info.isShaderOnly)
                m_shaderFunctionSlangByName.emplace(info.adhdName, info.cppExportName);
        }
        for(const BuiltinSpecialFunctionInfo& info : s_SpecialFunctions)
            m_specialFunctionByName.emplace(info.adhdName, info.kind);
        for(const BuiltinSimdLaneZeroRuleInfo& info : s_SimdLaneZeroRules)
            m_simdLaneZeroRuleByName.emplace(info.adhdName, info.ruleKind);
        for(const BuiltinSpecialMethodInfo& info : s_SpecialMethods)
            m_specialMethodByName.emplace(info.methodName, info.kind);
        for(const BuiltinGlobalConstantInfo& info : s_ShaderGlobalConstants)
            m_shaderConstantByName.emplace(info.adhdName, &info);
    }


public:
    [[nodiscard]] const BuiltinObjectTypeInfo* findObjectType(const MStringView name)const noexcept{ return FindPtr(m_objectTypeByName, name); }
    [[nodiscard]] const BuiltinEnumInfo* findEnum(const MStringView name)const noexcept{ return FindPtr(m_enumByName, name); }
    [[nodiscard]] b8 hasEnumEntry(const MStringView enumName, const MStringView entryName)const noexcept{ return m_enumEntryByKey.find(StringViewPair{ enumName, entryName }) != m_enumEntryByKey.end(); }
    [[nodiscard]] const BuiltinGenericTypeInfo* findGenericType(const MStringView name)const noexcept{ return FindPtr(m_genericTypeByName, name); }
    [[nodiscard]] const BuiltinUnalignedVectorInfo* findUnalignedVectorType(const MStringView name)const noexcept{ return FindPtr(m_unalignedVectorByName, name); }
    [[nodiscard]] const BuiltinSimdVectorInfo* findSimdVectorType(const MStringView name)const noexcept{ return FindPtr(m_simdVectorByName, name); }
    [[nodiscard]] const BuiltinSimdMatrixInfo* findSimdMatrixType(const MStringView name)const noexcept{ return FindPtr(m_simdMatrixByName, name); }
    [[nodiscard]] const BuiltinMemberMethodInfo* findMemberMethod(const MStringView name)const noexcept{ return FindPtr(m_memberMethodByName, name); }
    [[nodiscard]] const BuiltinReceiverMethodInfo* findReceiverMethod(const MStringView receiverTypeName, const MStringView methodName)const noexcept{ return FindPtr(m_receiverMethodByKey, StringViewPair{ receiverTypeName, methodName }); }
    [[nodiscard]] const BuiltinFieldInfo* findField(const MStringView receiverTypeName, const MStringView fieldName)const noexcept{ return FindPtr(m_fieldByKey, StringViewPair{ receiverTypeName, fieldName }); }
    [[nodiscard]] const BuiltinFunctionInfo* findFunction(const MStringView name)const noexcept{ return FindPtr(m_functionByName, name); }
    [[nodiscard]] const BuiltinFunctionInfo* findScopedFunction(const MStringView prefix, const MStringView memberName)const noexcept{ return FindPtr(m_scopedFunctionByKey, StringViewPair{ prefix, memberName }); }
    [[nodiscard]] b8 hasSimdRegisterField(const MStringView typeName)const noexcept{ return m_simdRegisterFieldReceivers.find(typeName) != m_simdRegisterFieldReceivers.end(); }
    [[nodiscard]] SpecialFunctionKind::Enum findSpecialFunctionKind(const MStringView name)const noexcept{
        const auto it = m_specialFunctionByName.find(name);
        return (it != m_specialFunctionByName.end()) ? it->second : SpecialFunctionKind::None;
    }
    [[nodiscard]] SimdLaneZeroRuleKind::Enum findSimdLaneZeroRule(const MStringView name)const noexcept{
        const auto it = m_simdLaneZeroRuleByName.find(name);
        return (it != m_simdLaneZeroRuleByName.end()) ? it->second : SimdLaneZeroRuleKind::None;
    }
    [[nodiscard]] SpecialMethodKind::Enum findSpecialMethodKind(const MStringView name)const noexcept{
        const auto it = m_specialMethodByName.find(name);
        return (it != m_specialMethodByName.end()) ? it->second : SpecialMethodKind::None;
    }
    [[nodiscard]] MStringView findShaderOnlyTypeSlangName(const MStringView name)const noexcept{
        const auto it = m_shaderOnlyTypeSlangByName.find(name);
        return (it != m_shaderOnlyTypeSlangByName.end()) ? it->second : MStringView{};
    }
    [[nodiscard]] b8 isShaderVarExpr(const MStringView name)const noexcept{
        const BuiltinFunctionInfo* info = findFunction(name);
        return info && info->isShaderOnly && info->isShaderVarExpr;
    }
    [[nodiscard]] MStringView findShaderFunctionSlangName(const MStringView name)const noexcept{
        const auto it = m_shaderFunctionSlangByName.find(name);
        return (it != m_shaderFunctionSlangByName.end()) ? it->second : MStringView{};
    }
    [[nodiscard]] const BuiltinGlobalConstantInfo* findShaderConstant(const MStringView name)const noexcept{
        return FindPtr(m_shaderConstantByName, name);
    }


private:
    MetaArena m_arena;
    HashMap<MStringView, const BuiltinObjectTypeInfo*, MetaArena, MStringViewHash> m_objectTypeByName;
    HashMap<MStringView, const BuiltinEnumInfo*, MetaArena, MStringViewHash> m_enumByName;
    HashSet<StringViewPair, MetaArena, StringViewPairHash> m_enumEntryByKey;
    HashMap<MStringView, const BuiltinGenericTypeInfo*, MetaArena, MStringViewHash> m_genericTypeByName;
    HashMap<MStringView, const BuiltinUnalignedVectorInfo*, MetaArena, MStringViewHash> m_unalignedVectorByName;
    HashMap<MStringView, const BuiltinSimdVectorInfo*, MetaArena, MStringViewHash> m_simdVectorByName;
    HashMap<MStringView, const BuiltinSimdMatrixInfo*, MetaArena, MStringViewHash> m_simdMatrixByName;
    HashMap<MStringView, const BuiltinMemberMethodInfo*, MetaArena, MStringViewHash> m_memberMethodByName;
    HashMap<StringViewPair, const BuiltinReceiverMethodInfo*, MetaArena, StringViewPairHash> m_receiverMethodByKey;
    HashMap<StringViewPair, const BuiltinFieldInfo*, MetaArena, StringViewPairHash> m_fieldByKey;
    HashMap<MStringView, const BuiltinFunctionInfo*, MetaArena, MStringViewHash> m_functionByName;
    HashMap<StringViewPair, const BuiltinFunctionInfo*, MetaArena, StringViewPairHash> m_scopedFunctionByKey;
    HashMap<MStringView, SpecialFunctionKind::Enum, MetaArena, MStringViewHash> m_specialFunctionByName;
    HashMap<MStringView, SimdLaneZeroRuleKind::Enum, MetaArena, MStringViewHash> m_simdLaneZeroRuleByName;
    HashMap<MStringView, SpecialMethodKind::Enum, MetaArena, MStringViewHash> m_specialMethodByName;
    HashMap<MStringView, MStringView, MetaArena, MStringViewHash> m_shaderOnlyTypeSlangByName;
    HashMap<MStringView, MStringView, MetaArena, MStringViewHash> m_shaderFunctionSlangByName;
    HashMap<MStringView, const BuiltinGlobalConstantInfo*, MetaArena, MStringViewHash> m_shaderConstantByName;
    HashSet<MStringView, MetaArena, MStringViewHash> m_simdRegisterFieldReceivers;
};

[[nodiscard]] inline const StaticBuiltinTableIndex& GetStaticBuiltinTableIndex()noexcept{
    static const StaticBuiltinTableIndex s_Index;
    return s_Index;
}

class CoreExternRegistry final{
private:
    struct WatchedPreludeFile{
        MString relativePath;
        MString siblingHeader;
        u64 fileSize = 0u;
        u64 mtimeLow = 0u;
        u64 mtimeHigh = 0u;
        b8 fromProjectRoot = false;


    public:
        explicit WatchedPreludeFile(MetaArena& arena)noexcept
            : relativePath(arena)
            , siblingHeader(arena)
        {}
    };

    struct SerializedStringRef{
        u32 offset = 0u;
        u32 length = 0u;
    };

    struct BuiltinSlangStructField{
        MStringView name{};
        TypeRef* type = nullptr;
        b8 isConst = false;
    };

    struct BuiltinSlangStructRecord{
        MStringView name{};
        MStringView cppExportName{};
        MStringView cppNamespace{};
        MStringView requiredHeader{};
        usize totalSize = 0u;
        usize totalAlign = 0u;
        b8 hasExplicitLayout = false;
        b8 isSmallValue = false;
        b8 isCopyConstructible = false;
        b8 isCopyAssignable = false;
        b8 isMoveConstructible = true;
        b8 isMoveAssignable = true;
        b8 isSelfDefaulted = false;
        b8 isNothrowDefaultConstructible = false;
        b8 isBinarySerializable = false;
        b8 emitsBraceFieldInit = false;
        b8 isEqualitySwitch = false;
        MVector<BuiltinSlangStructField> fields;

        explicit BuiltinSlangStructRecord(MetaArena& arena)noexcept
            : fields(arena)
        {}
    };

    class PreludeBinaryWriter final{
    public:
        explicit PreludeBinaryWriter(MetaArena& arena)
            : m_arena(arena)
            , m_buffer(arena)
            , m_stringBlob(arena)
            , m_stringOffsets(0, MStringViewHash(), EqualTo<MStringView>(), arena)
            , m_ownedKeys(arena)
        {}


    public:
        template<typename T>
        void writeValue(const T& val){ m_buffer.writeValue(val); }
        void writeBool(const b8 val){ m_buffer.writeBool(val); }
        void writeRawString(const MStringView sv){ m_buffer.writeRawString(sv); }

        void writeString(const MStringView sv){
            if(sv.empty()){
                const SerializedStringRef emptyRef{ 0u, 0u };
                writeValue(emptyRef);
                return;
            }
            const auto it = m_stringOffsets.find(sv);
            if(it != m_stringOffsets.end()){
                writeValue(it->second);
                return;
            }
            const u32 offset = static_cast<u32>(m_stringBlob.size());
            const u32 length = static_cast<u32>(sv.size());
            m_stringBlob.append(sv.data(), sv.size());
            m_ownedKeys.push_back(MakeGlobalUnique<MString>(m_arena, sv.data(), sv.size(), m_arena));
            const MString& keyStr = *m_ownedKeys.back();
            const SerializedStringRef ref{ offset, length };
            m_stringOffsets.emplace(MStringView(keyStr.data(), keyStr.size()), ref);
            writeValue(ref);
        }

        [[nodiscard]] const Vector<u8, MetaArena>& payloadBytes()const noexcept{ return m_buffer.bytes(); }
        [[nodiscard]] const MString& stringBlob()const noexcept{ return m_stringBlob; }


    private:
        MetaArena& m_arena;
        CacheDetail::BinaryBufferWriter m_buffer;
        MString m_stringBlob;
        HashMap<MStringView, SerializedStringRef, MetaArena, MStringViewHash> m_stringOffsets;
        MVector<GlobalUniquePtr<MString>> m_ownedKeys;
    };

    class PreludeBinaryReader final{
    public:
        PreludeBinaryReader(const u8* data, const usize size)noexcept
            : m_buffer(data, size)
        {}


    public:
        [[nodiscard]] b8 hasRemaining(const usize byteCount)const noexcept{ return m_buffer.hasRemaining(byteCount); }

        template<typename T>
        [[nodiscard]] b8 readValue(T& outVal)noexcept{ return m_buffer.readValue(outVal); }

        [[nodiscard]] b8 readBool(b8& outVal)noexcept{ return m_buffer.readBool(outVal); }
        [[nodiscard]] b8 readRawStringView(MStringView& outView)noexcept{ return m_buffer.readRawStringView(outView); }

        [[nodiscard]] b8 readStringRef(const MString& blob, MStringView& outView)noexcept{
            SerializedStringRef ref{};
            if(!readValue(ref))
                return false;
            if(ref.length == 0u){
                outView = {};
                return true;
            }
            if(static_cast<usize>(ref.offset) > blob.size() || static_cast<usize>(ref.length) > (blob.size() - static_cast<usize>(ref.offset)))
                return false;
            outView = MStringView(blob.data() + ref.offset, ref.length);
            return true;
        }

        [[nodiscard]] b8 readBytes(void* dst, const usize byteCount)noexcept{ return m_buffer.readBytes(dst, byteCount); }
        [[nodiscard]] b8 atEnd()const noexcept{ return m_buffer.atEnd(); }


    private:
        CacheDetail::BinaryBufferReader m_buffer;
    };


private:
    struct WatchedPreludeList{
        MVector<WatchedPreludeFile> files;
        MetaArena& arena;


    public:
        explicit WatchedPreludeList(MetaArena& inArena)noexcept
            : files(inArena)
            , arena(inArena)
        {}
    };

    class PreludeIncludeResolver final : public IIncludeResolver{
    public:
        PreludeIncludeResolver(CoreExternRegistry& owner, WatchedPreludeList* watchedFiles)noexcept
            : m_owner(owner)
            , m_watchedFiles(watchedFiles)
        {}


    public:
        virtual b8 resolveInclude(const MStringView includePath, const b8, MetaArena& arena, MString& outResolvedKey, MString& outContent)override{
            if(includePath.empty())
                return false;
            outResolvedKey.assign(includePath.data(), includePath.size());
            return m_owner.tryReadProjectFile(includePath, arena, outContent, m_watchedFiles);
        }

        [[nodiscard]] virtual MString resolveSiblingCppHeader(const MStringView sourceFile, MetaArena& arena, MString&)const override{
            if(m_watchedFiles){
                for(const WatchedPreludeFile& file : m_watchedFiles->files){
                    if(file.relativePath == sourceFile)
                        return MString(file.siblingHeader.data(), file.siblingHeader.size(), arena);
                }
            }
            return MString(arena);
        }


    private:
        CoreExternRegistry& m_owner;
        WatchedPreludeList* m_watchedFiles = nullptr;
    };


private:
    static inline constexpr u32 s_BinaryCacheMagic = 0x4E574250u;
    static inline constexpr u32 s_BinaryCacheVersion = 26u;


private:
    [[nodiscard]] static u64 ComputeBinaryCacheSchemaSignature()noexcept{
        u64 sig = s_Fnv64OffsetBasis;
        const auto mix = [&](const u64 val)noexcept{
            Fnv64AppendValue(sig, val);
        };
        mix(s_BinaryCacheMagic);
        mix(s_BinaryCacheVersion);
        mix(CppExternTraitResolver::SchemaVersion());
        mix(sizeof(BuiltinObjectTypeInfo));
        mix(sizeof(BuiltinEnumInfo));
        mix(sizeof(BuiltinEnumEntryInfo));
        mix(sizeof(BuiltinFieldInfo));
        mix(sizeof(BuiltinReceiverMethodInfo));
        mix(sizeof(BuiltinReceiverSignatureInfo));
        mix(sizeof(BuiltinFunctionArgRuleInfo));
        mix(sizeof(BuiltinVisitorRuleInfo));
        mix(sizeof(BuiltinFunctionInfo));
        mix(sizeof(BuiltinGlobalConstantInfo));
        mix(sizeof(RegistrationBinding));
        mix(sizeof(ClassDecl));
        mix(sizeof(MethodDecl));
        mix(sizeof(ParamDecl));
        mix(sizeof(TypeRef));
        mix(sizeof(TemplateParamDecl));
        mix(sizeof(usize));
        mix(static_cast<u64>(BuiltinFunctionArgRule::StaticCount));
        sig = UpdateFnv64TextExact(sig, ContractSemantics::s_GlobalExternPreludePath);
        sig = UpdateFnv64TextExact(sig, ContractSemantics::s_CoreExternPreludePath);
#if defined(NWB_PROJECT_SOURCE_DIR)
        sig = UpdateFnv64TextExact(sig, MStringView(NWB_PROJECT_SOURCE_DIR));
#endif
        return sig;
    }

    [[nodiscard]] static ::Path<MetaArena> ResolvePreludeCachePath(MetaArena& arena){
        u64 rootHash = s_Fnv64OffsetBasis;
#if defined(NWB_PROJECT_SOURCE_DIR)
        rootHash = UpdateFnv64TextExact(rootHash, MStringView(NWB_PROJECT_SOURCE_DIR));
#endif
        const MString fileName = StringFormat(arena, "nwb_adhd_prelude_{:016x}_v{}.bin", rootHash, s_BinaryCacheVersion);
        return CacheDetail::ResolveTempCachePath(arena, MStringView(fileName.data(), fileName.size()));
    }

    [[nodiscard]] static b8 BuildProjectCandidatePath(const MStringView relativePath, const b8 fromProjectRoot, MetaArena& arena, ::Path<MetaArena>& outDiskPath){
        if(fromProjectRoot){
#if defined(NWB_PROJECT_SOURCE_DIR)
            const MStringView root = NWB_PROJECT_SOURCE_DIR;
            if(!root.empty()){
                MString fullPath(root.data(), root.size(), arena);
                if(fullPath.back() != '/' && fullPath.back() != '\\')
                    fullPath.push_back('/');
                fullPath.append(relativePath.data(), relativePath.size());
                const TString<MetaArena> nativePath = ConvertString(arena, MStringView(fullPath.data(), fullPath.size()));
                outDiskPath = ::Path<MetaArena>(arena, TStringView(nativePath.data(), nativePath.size()));
                return true;
            }
#endif
            return false;
        }
        const TString<MetaArena> nativePath = ConvertString(arena, relativePath);
        outDiskPath = ::Path<MetaArena>(arena, TStringView(nativePath.data(), nativePath.size()));
        return true;
    }

    [[nodiscard]] static MString FindPreludeSiblingHeader(const MStringView source, const b8 fromRoot, MetaArena& arena){
        if(!HasAdhdExtension(source))
            return MString(arena);
        MString header(source.data(), StripAdhdExtension(source).size(), arena);
        header.append(".h");
        ::Path<MetaArena> diskPath(arena);
        if(!BuildProjectCandidatePath(MStringView(header.data(), header.size()), fromRoot, arena, diskPath))
            return MString(arena);
        const auto regular = IsRegularFile(diskPath);
        if(!regular || !*regular)
            return MString(arena);
        return header;
    }


private:
    template<typename InfoT>
    [[nodiscard]] static const InfoT* FindInMap(const MVector<InfoT>& items, const HashMap<MStringView, usize, MetaArena, MStringViewHash>& indexMap, const MStringView key)noexcept{
        const auto it = indexMap.find(key);
        return (it != indexMap.end()) ? &items[it->second] : nullptr;
    }

    template<typename InfoT>
    [[nodiscard]] static const InfoT* FindPairInMap(const MVector<InfoT>& items, const HashMap<StringViewPair, usize, MetaArena, StringViewPairHash>& indexMap, const MStringView a, const MStringView b)noexcept{
        const auto it = indexMap.find(StringViewPair{ a, b });
        return (it != indexMap.end()) ? &items[it->second] : nullptr;
    }


public:
    CoreExternRegistry()
        : m_arena(MetascriptArenaScope::s_ParserScratch)
        , m_sourceText(m_arena)
        , m_loadError(m_arena)
        , m_ownedStrings(m_arena)
        , m_ownedTypeRefs(m_arena)
        , m_ownedExprs(m_arena)
        , m_ownedTemplateParamLists(m_arena)
        , m_objectTypes(m_arena)
        , m_enums(m_arena)
        , m_enumEntries(m_arena)
        , m_fields(m_arena)
        , m_receiverMethods(m_arena)
        , m_receiverSignatures(m_arena)
        , m_argRules(m_arena)
        , m_visitorRules(m_arena)
        , m_functions(m_arena)
        , m_globalConstants(m_arena)
        , m_registrations(m_arena)
        , m_objectTypeByName(m_arena)
        , m_enumByName(m_arena)
        , m_enumEntryByKey(m_arena)
        , m_fieldByKey(m_arena)
        , m_receiverMethodByKey(m_arena)
        , m_receiverSigByKey(m_arena)
        , m_functionByName(m_arena)
        , m_scopedFunctionByKey(m_arena)
        , m_globalConstantByName(m_arena)
        , m_scopedConstantByKey(m_arena)
        , m_registrationByName(m_arena)
        , m_simdFieldTypes(m_arena)
        , m_exactRuleByKey(m_arena)
        , m_visitorRuleByKey(m_arena)
        , m_polymorphicDecls(m_arena)
        , m_polymorphicMethods(m_arena)
        , m_polymorphicDeclByName(m_arena)
        , m_slangStructs(m_arena)
    {
        load();
    }


public:
    [[nodiscard]] MStringView loadError()const noexcept{ return m_loadError; }

    [[nodiscard]] const BuiltinObjectTypeInfo* findObjectType(const MStringView name)const noexcept{
        return FindInMap(m_objectTypes, m_objectTypeByName, name);
    }

    [[nodiscard]] const BuiltinEnumInfo* findEnum(const MStringView name)const noexcept{
        return FindInMap(m_enums, m_enumByName, name);
    }

    [[nodiscard]] b8 hasEnumEntry(const MStringView enumName, const MStringView entryName)const noexcept{
        return m_enumEntryByKey.find(StringViewPair{ enumName, entryName }) != m_enumEntryByKey.end();
    }

    [[nodiscard]] const BuiltinFieldInfo* findField(const MStringView receiverTypeName, const MStringView fieldName)const noexcept{
        return FindPairInMap(m_fields, m_fieldByKey, receiverTypeName, fieldName);
    }

    [[nodiscard]] const BuiltinReceiverMethodInfo* findReceiverMethod(const MStringView receiverTypeName, const MStringView methodName)const noexcept{
        return FindPairInMap(m_receiverMethods, m_receiverMethodByKey, receiverTypeName, methodName);
    }

    [[nodiscard]] const BuiltinReceiverSignatureInfo* findReceiverSignature(const MStringView receiverTypeName, const MStringView methodName)const noexcept{
        return FindPairInMap(m_receiverSignatures, m_receiverSigByKey, receiverTypeName, methodName);
    }

    [[nodiscard]] const BuiltinReceiverSignatureInfo* findReceiverSignature(
        const MStringView receiverTypeName,
        const MStringView methodName,
        const usize argCount
    )const noexcept{
        const auto it = m_receiverSigByKey.find(StringViewPair{ receiverTypeName, methodName });
        if(it == m_receiverSigByKey.end())
            return nullptr;
        const BuiltinReceiverSignatureInfo* const first = &m_receiverSignatures[it->second];
        if(first->arity == argCount)
            return first;
        const BuiltinReceiverSignatureInfo* withDefaults = first->acceptsArgCount(argCount) ? first : nullptr;
        for(usize i = it->second + 1u; i < m_receiverSignatures.size(); ++i){
            const BuiltinReceiverSignatureInfo& candidate = m_receiverSignatures[i];
            if(candidate.receiverTypeName != receiverTypeName || candidate.methodName != methodName)
                continue;
            if(candidate.arity == argCount)
                return &candidate;
            if(!withDefaults && candidate.acceptsArgCount(argCount))
                withDefaults = &candidate;
        }
        return withDefaults ? withDefaults : first;
    }

    [[nodiscard]] const BuiltinFunctionArgRuleInfo* findArgRule(const BuiltinFunctionArgRule::Enum rule)const noexcept{
        if(static_cast<usize>(rule) < static_cast<usize>(BuiltinFunctionArgRule::StaticCount))
            return nullptr;
        const usize idx = static_cast<usize>(rule) - static_cast<usize>(BuiltinFunctionArgRule::StaticCount);
        return (idx < m_argRules.size()) ? &m_argRules[idx] : nullptr;
    }

    [[nodiscard]] const BuiltinVisitorRuleInfo* findVisitorRule(const BuiltinFunctionArgRule::Enum rule)const noexcept{
        for(const BuiltinVisitorRuleInfo& info : m_visitorRules){
            if(info.rule == rule)
                return &info;
        }
        return nullptr;
    }

    [[nodiscard]] const BuiltinFunctionInfo* findFunction(const MStringView name)const noexcept{
        return FindInMap(m_functions, m_functionByName, name);
    }

    [[nodiscard]] const BuiltinFunctionInfo* findScopedFunction(const MStringView scopeTypeName, const MStringView memberName)const noexcept{
        if(memberName.empty())
            return nullptr;
        const MStringView prefix = ResolveBuiltinScopePrefix(scopeTypeName);
        if(prefix.empty())
            return nullptr;
        return FindPairInMap(m_functions, m_scopedFunctionByKey, prefix, memberName);
    }

    [[nodiscard]] const BuiltinGlobalConstantInfo* findGlobalConstant(const MStringView name)const noexcept{
        return FindInMap(m_globalConstants, m_globalConstantByName, name);
    }

    [[nodiscard]] const BuiltinGlobalConstantInfo* findScopedConstant(const MStringView scopeTypeName, const MStringView memberName)const noexcept{
        if(memberName.empty())
            return nullptr;
        const MStringView prefix = ResolveBuiltinScopePrefix(scopeTypeName);
        if(prefix.empty())
            return nullptr;
        return FindPairInMap(m_globalConstants, m_scopedConstantByKey, prefix, memberName);
    }

    [[nodiscard]] const RegistrationBinding* findRegistration(const MStringView name)const noexcept{
        return FindInMap(m_registrations, m_registrationByName, name);
    }

    [[nodiscard]] b8 hasSimdRegisterField(const MStringView typeName)const noexcept{
        return m_simdFieldTypes.find(typeName) != m_simdFieldTypes.end();
    }

    [[nodiscard]] const ClassDecl* findPolymorphicInterface(const MStringView name)const noexcept{
        const auto it = m_polymorphicDeclByName.find(name);
        if(it == m_polymorphicDeclByName.end())
            return nullptr;
        return m_polymorphicDecls[it->second].get();
    }

    void materializeSlangStructs(MetaArena& arena, TranslationUnit& unit)const{
        if(m_slangStructs.empty())
            return;
        b8 hasGpuConstructs = !unit.shaderGlobals.empty() || !unit.gpuTemplateInstantiations.empty();
        if(!hasGpuConstructs){
            auto exprHasGpuFor = [&](const auto& selfExpr, const auto& selfStmt, const Expr* const e, const u32 depth) -> b8{
                if(!e || depth > 64u)
                    return false;
                if(e->kind == ExprKind::Lambda){
                    for(const Stmt* ls : e->lambdaBody){
                        if(selfStmt(selfExpr, selfStmt, ls, depth + 1u))
                            return true;
                    }
                }
                if(selfExpr(selfExpr, selfStmt, e->lhs, depth + 1u) || selfExpr(selfExpr, selfStmt, e->rhs, depth + 1u))
                    return true;
                for(const Expr* arg : e->arguments){
                    if(selfExpr(selfExpr, selfStmt, arg, depth + 1u))
                        return true;
                }
                for(const TypeArg& ta : e->callTemplateArgs){
                    if(selfExpr(selfExpr, selfStmt, ta.constantExpr, depth + 1u))
                        return true;
                }
                return false;
            };
            auto stmtHasGpuFor = [&](const auto& selfExpr, const auto& selfStmt, const Stmt* const s, const u32 depth) -> b8{
                if(!s || depth > 64u)
                    return false;
                if(s->kind == StmtKind::GpuFor)
                    return true;
                if(selfExpr(selfExpr, selfStmt, s->expr, depth + 1u)
                    || selfExpr(selfExpr, selfStmt, s->condition, depth + 1u)
                    || selfExpr(selfExpr, selfStmt, s->stepExpr, depth + 1u)
                    || selfStmt(selfExpr, selfStmt, s->initStmt, depth + 1u))
                    return true;
                for(const Expr* arg : s->arguments){
                    if(selfExpr(selfExpr, selfStmt, arg, depth + 1u))
                        return true;
                }
                for(const Stmt* cs : s->statements){
                    if(selfStmt(selfExpr, selfStmt, cs, depth + 1u))
                        return true;
                }
                for(const Stmt* es : s->elseStatements){
                    if(selfStmt(selfExpr, selfStmt, es, depth + 1u))
                        return true;
                }
                for(const SwitchCase& sc : s->switchCases){
                    if(selfExpr(selfExpr, selfStmt, sc.matchExpr, depth + 1u))
                        return true;
                    for(const Stmt* cs : sc.statements){
                        if(selfStmt(selfExpr, selfStmt, cs, depth + 1u))
                            return true;
                    }
                }
                return false;
            };
            const auto methodHasGpuFor = [&](const MethodDecl* const m) -> b8{
                if(!m)
                    return false;
                for(const Stmt* s : m->body){
                    if(stmtHasGpuFor(exprHasGpuFor, stmtHasGpuFor, s, 0u))
                        return true;
                }
                return false;
            };
            for(const ClassDecl* cls : unit.classes){
                if(!cls)
                    continue;
                if(cls->isGpuPipeline){
                    hasGpuConstructs = true;
                    break;
                }
                for(const MethodDecl* m : cls->methods){
                    if(methodHasGpuFor(m)){
                        hasGpuConstructs = true;
                        break;
                    }
                }
                if(hasGpuConstructs)
                    break;
            }
            if(!hasGpuConstructs){
                for(const MethodDecl* fn : unit.freeFunctions){
                    if(fn && (fn->isGpuKernel || !fn->shaderStage.empty() || methodHasGpuFor(fn))){
                        hasGpuConstructs = true;
                        break;
                    }
                }
            }
            if(!hasGpuConstructs){
                for(const MethodDecl* om : unit.outOfLineMethods){
                    if(methodHasGpuFor(om)){
                        hasGpuConstructs = true;
                        break;
                    }
                }
            }
        }
        if(!hasGpuConstructs)
            return;
        HashSet<MStringView, MetaArena, MStringViewHash> declaredNames(arena);
        for(const ClassDecl* const existing : unit.classes){
            if(existing && !existing->name.empty())
                declaredNames.emplace(existing->name);
        }
        for(const EnumDecl* const existing : unit.enums){
            if(existing && !existing->name.empty())
                declaredNames.emplace(existing->name);
        }
        for(const InterfaceDecl* const existing : unit.interfaces){
            if(existing && !existing->name.empty())
                declaredNames.emplace(existing->name);
        }
        for(const TypeAliasDecl* const existing : unit.typeAliases){
            if(existing && !existing->name.empty())
                declaredNames.emplace(existing->name);
        }

        HashMap<MStringView, usize, MetaArena, MStringViewHash> slangIndexByName(arena);
        MVector<u8> wanted(m_slangStructs.size(), 0u, arena);
        b8 anyWanted = false;
        for(usize i = 0u; i < m_slangStructs.size(); ++i){
            const BuiltinSlangStructRecord& rec = m_slangStructs[i];
            if(rec.name.empty() || declaredNames.find(rec.name) != declaredNames.end())
                continue;
            slangIndexByName.emplace(rec.name, i);
        }
        if(slangIndexByName.empty())
            return;

        const auto markName = [&](const MStringView rawName) -> void{
            if(rawName.empty())
                return;
            const MStringView leaf = StripScopePrefix(rawName);
            if(const auto it = slangIndexByName.find(leaf); it != slangIndexByName.end()){
                if(wanted[it->second] == 0u){
                    wanted[it->second] = 1u;
                    anyWanted = true;
                }
            }
        };

        auto walkExpr = [&](const auto& selfExpr, const auto& selfStmt, const auto& selfType, const Expr* const e, const u32 depth) -> void{
            if(!e || depth > 64u)
                return;
            selfType(selfExpr, selfStmt, selfType, e->targetType, depth + 1u);
            for(const TypeArg& ta : e->callTemplateArgs){
                selfType(selfExpr, selfStmt, selfType, ta.type, depth + 1u);
                selfExpr(selfExpr, selfStmt, selfType, ta.constantExpr, depth + 1u);
            }
            for(const TypeArg& ta : e->deducedTemplateArgs){
                selfType(selfExpr, selfStmt, selfType, ta.type, depth + 1u);
                selfExpr(selfExpr, selfStmt, selfType, ta.constantExpr, depth + 1u);
            }
            for(const Expr* arg : e->arguments)
                selfExpr(selfExpr, selfStmt, selfType, arg, depth + 1u);
            selfExpr(selfExpr, selfStmt, selfType, e->lhs, depth + 1u);
            selfExpr(selfExpr, selfStmt, selfType, e->rhs, depth + 1u);
            for(const ParamDecl& lp : e->lambdaParams)
                selfType(selfExpr, selfStmt, selfType, lp.type, depth + 1u);
            selfType(selfExpr, selfStmt, selfType, e->lambdaReturnType, depth + 1u);
            for(const Stmt* ls : e->lambdaBody)
                selfStmt(selfExpr, selfStmt, selfType, ls, depth + 1u);
            if(e->kind == ExprKind::Identifier)
                markName(e->text);
            else if(e->kind == ExprKind::ScopeAccess){
                for(const MStringView seg : e->scopeChain)
                    markName(seg);
                markName(e->text);
            }
        };
        auto walkTypeRef = [&](const auto& selfExpr, const auto& selfStmt, const auto& selfType, const TypeRef* const tr, const u32 depth) -> void{
            if(!tr || depth > 32u)
                return;
            markName(tr->name);
            for(const TypeArg& ta : tr->templateArgs){
                selfType(selfExpr, selfStmt, selfType, ta.type, depth + 1u);
                selfExpr(selfExpr, selfStmt, selfType, ta.constantExpr, depth + 1u);
            }
            selfType(selfExpr, selfStmt, selfType, tr->funcReturnType, depth + 1u);
            for(const FuncParamType& fp : tr->funcParams)
                selfType(selfExpr, selfStmt, selfType, fp.type, depth + 1u);
        };
        auto walkStmt = [&](const auto& selfExpr, const auto& selfStmt, const auto& selfType, const Stmt* const s, const u32 depth) -> void{
            if(!s || depth > 64u)
                return;
            selfType(selfExpr, selfStmt, selfType, s->varType, depth + 1u);
            selfExpr(selfExpr, selfStmt, selfType, s->expr, depth + 1u);
            selfExpr(selfExpr, selfStmt, selfType, s->condition, depth + 1u);
            selfExpr(selfExpr, selfStmt, selfType, s->stepExpr, depth + 1u);
            selfStmt(selfExpr, selfStmt, selfType, s->initStmt, depth + 1u);
            for(const Expr* arg : s->arguments)
                selfExpr(selfExpr, selfStmt, selfType, arg, depth + 1u);
            for(const Stmt* cs : s->statements)
                selfStmt(selfExpr, selfStmt, selfType, cs, depth + 1u);
            for(const Stmt* es : s->elseStatements)
                selfStmt(selfExpr, selfStmt, selfType, es, depth + 1u);
            for(const SwitchCase& sc : s->switchCases){
                selfExpr(selfExpr, selfStmt, selfType, sc.matchExpr, depth + 1u);
                for(const Stmt* cs : sc.statements)
                    selfStmt(selfExpr, selfStmt, selfType, cs, depth + 1u);
            }
            for(const Stmt* gs : s->gpuForInitStmts)
                selfStmt(selfExpr, selfStmt, selfType, gs, depth + 1u);
            for(const Expr* e : s->gpuForConditions)
                selfExpr(selfExpr, selfStmt, selfType, e, depth + 1u);
            for(const Expr* e : s->gpuForStepExprs)
                selfExpr(selfExpr, selfStmt, selfType, e, depth + 1u);
            for(const Expr* e : s->gpuForCounts)
                selfExpr(selfExpr, selfStmt, selfType, e, depth + 1u);
            for(const Expr* e : s->gpuForStarts)
                selfExpr(selfExpr, selfStmt, selfType, e, depth + 1u);
            for(const Expr* e : s->gpuForSteps)
                selfExpr(selfExpr, selfStmt, selfType, e, depth + 1u);
            selfExpr(selfExpr, selfStmt, selfType, s->gpuCommandExpr, depth + 1u);
            selfExpr(selfExpr, selfStmt, selfType, s->gpuCpuThresholdExpr, depth + 1u);
            selfExpr(selfExpr, selfStmt, selfType, s->gpuShaderVariantExpr, depth + 1u);
            selfExpr(selfExpr, selfStmt, selfType, s->gpuForIndirectBuf, depth + 1u);
            selfExpr(selfExpr, selfStmt, selfType, s->gpuForIndirectOffset, depth + 1u);
            selfExpr(selfExpr, selfStmt, selfType, s->gpuForRangeExpr, depth + 1u);
            selfType(selfExpr, selfStmt, selfType, s->gpuForRangeElemType, depth + 1u);
        };
        const auto walkTemplateParams = [&](const Span<const TemplateParamDecl> params) -> void{
            for(const TemplateParamDecl& tp : params){
                walkTypeRef(walkExpr, walkStmt, walkTypeRef, tp.constValueType, 0u);
                for(const TypeRef* bound : tp.interfaceBounds)
                    walkTypeRef(walkExpr, walkStmt, walkTypeRef, bound, 0u);
            }
        };
        const auto walkMethod = [&](const MethodDecl* const m) -> void{
            if(!m)
                return;
            walkTemplateParams(m->ownerTemplateParamDecls);
            walkTemplateParams(m->templateParams);
            walkTypeRef(walkExpr, walkStmt, walkTypeRef, m->returnType, 0u);
            for(const ParamDecl& p : m->params)
                walkTypeRef(walkExpr, walkStmt, walkTypeRef, p.type, 0u);
            for(const Stmt* s : m->body)
                walkStmt(walkExpr, walkStmt, walkTypeRef, s, 0u);
        };

        for(const EnumDecl* en : unit.enums){
            if(!en)
                continue;
            for(const EnumEntry& ee : en->entries)
                walkExpr(walkExpr, walkStmt, walkTypeRef, ee.valueExpr, 0u);
        }
        for(const InterfaceDecl* iface : unit.interfaces){
            if(!iface)
                continue;
            walkTemplateParams(iface->templateParams);
            for(const TypeRef* base : iface->baseInterfaces)
                walkTypeRef(walkExpr, walkStmt, walkTypeRef, base, 0u);
            for(const MethodDecl* m : iface->methods)
                walkMethod(m);
        }
        for(const ClassDecl* cls : unit.classes){
            if(!cls)
                continue;
            walkTemplateParams(cls->templateParams);
            for(const TypeRef* impl : cls->implementedInterfaces)
                walkTypeRef(walkExpr, walkStmt, walkTypeRef, impl, 0u);
            for(const FieldDecl* f : cls->fields){
                if(!f)
                    continue;
                walkTypeRef(walkExpr, walkStmt, walkTypeRef, f->type, 0u);
                walkExpr(walkExpr, walkStmt, walkTypeRef, f->defaultExpr, 0u);
                for(const Expr* a : f->ctorArgs)
                    walkExpr(walkExpr, walkStmt, walkTypeRef, a, 0u);
            }
            for(const MethodDecl* m : cls->methods)
                walkMethod(m);
        }
        for(const TypeAliasDecl* ta : unit.typeAliases){
            if(!ta)
                continue;
            walkTemplateParams(ta->templateParams);
            walkTypeRef(walkExpr, walkStmt, walkTypeRef, ta->aliasedType, 0u);
        }
        for(const Stmt* gc : unit.globalConstants)
            walkStmt(walkExpr, walkStmt, walkTypeRef, gc, 0u);
        for(const ShaderGlobalDecl* sg : unit.shaderGlobals){
            if(sg)
                walkTypeRef(walkExpr, walkStmt, walkTypeRef, sg->type, 0u);
        }
        for(const MethodDecl* fn : unit.freeFunctions)
            walkMethod(fn);
        for(const MethodDecl* om : unit.outOfLineMethods)
            walkMethod(om);
        for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
            if(!inst)
                continue;
            for(const TypeArg& ta : inst->templateArgs){
                walkTypeRef(walkExpr, walkStmt, walkTypeRef, ta.type, 0u);
                walkExpr(walkExpr, walkStmt, walkTypeRef, ta.constantExpr, 0u);
            }
        }
        for(const StaticAssertion& sa : unit.staticAssertions){
            walkExpr(walkExpr, walkStmt, walkTypeRef, sa.condition, 0u);
            walkExpr(walkExpr, walkStmt, walkTypeRef, sa.message, 0u);
        }
        if(!anyWanted)
            return;

        b8 changed = true;
        const auto markTypeRef = [&](const auto& self, const TypeRef* const tr, const u32 depth) -> void{
            if(!tr || depth > 16u || tr->isFuncType)
                return;
            if(!tr->name.empty()){
                const auto it = slangIndexByName.find(tr->name);
                if(it != slangIndexByName.end() && wanted[it->second] == 0u){
                    wanted[it->second] = 1u;
                    changed = true;
                }
            }
            for(const TypeArg& arg : tr->templateArgs)
                self(self, arg.type, depth + 1u);
        };
        while(changed){
            changed = false;
            for(usize i = 0u; i < m_slangStructs.size(); ++i){
                if(wanted[i] == 0u)
                    continue;
                for(const BuiltinSlangStructField& f : m_slangStructs[i].fields)
                    markTypeRef(markTypeRef, f.type, 0u);
            }
        }

        for(usize i = 0u; i < m_slangStructs.size(); ++i){
            if(wanted[i] == 0u)
                continue;
            const BuiltinSlangStructRecord& rec = m_slangStructs[i];
            if(declaredNames.find(rec.name) != declaredNames.end())
                continue;
            declaredNames.emplace(rec.name);
            ClassDecl* const dst = AllocateAstNode<ClassDecl>(arena);
            dst->name = InternArenaString(arena, rec.name);
            dst->cppExportName = InternArenaString(arena, rec.cppExportName);
            dst->cppNamespace = InternArenaString(arena, rec.cppNamespace);
            dst->requiredHeader = InternArenaString(arena, rec.requiredHeader);
            dst->isExtern = true;
            dst->isImported = true;
            dst->isSlangStruct = true;
            dst->hasExplicitLayout = rec.hasExplicitLayout;
            dst->totalSize = rec.totalSize;
            dst->totalAlign = rec.totalAlign;
            dst->isSmallValue = rec.isSmallValue;
            dst->isCopyConstructible = rec.isCopyConstructible;
            dst->isCopyAssignable = rec.isCopyAssignable;
            dst->isMoveConstructible = rec.isMoveConstructible;
            dst->isMoveAssignable = rec.isMoveAssignable;
            dst->isSelfDefaulted = rec.isSelfDefaulted;
            dst->isNothrowDefaultConstructible = rec.isNothrowDefaultConstructible;
            dst->isBinarySerializable = rec.isBinarySerializable;
            dst->emitsBraceFieldInit = rec.emitsBraceFieldInit;
            dst->isEqualitySwitch = rec.isEqualitySwitch;
            dst->fields.reserve(rec.fields.size());
            dst->orderedFields.reserve(rec.fields.size());
            for(const BuiltinSlangStructField& f : rec.fields){
                FieldDecl* const dstField = AllocateAstNode<FieldDecl>(arena);
                dstField->name = InternArenaString(arena, f.name);
                dstField->access = AccessSpecifier::Public;
                dstField->type = CloneTypeRef(arena, f.type, true);
                dstField->isConst = f.isConst;
                dst->fields.push_back(dstField);
                dst->orderedFields.push_back(dstField);
            }
            unit.classes.push_back(dst);
        }
    }


private:
    [[nodiscard]] b8 tryReadProjectFile(const MStringView relativePath, MetaArena& arena, MString& outText, WatchedPreludeList* watchedList = nullptr)const{
        const auto recordWatched = [&](const ::Path<MetaArena>& diskPath, const b8 fromRoot){
            if(!watchedList)
                return;
            const Expected<DiskFileStamp> stamp = QueryDiskFileStamp(diskPath);
            if(!stamp)
                return;
            for(const WatchedPreludeFile& existing : watchedList->files){
                if(existing.fromProjectRoot == fromRoot && existing.relativePath == relativePath)
                    return;
            }
            WatchedPreludeFile entry(watchedList->arena);
            entry.relativePath.assign(relativePath.data(), relativePath.size());
            entry.fileSize = stamp->sizeBytes;
            entry.mtimeLow = stamp->mtimeLow;
            entry.mtimeHigh = stamp->mtimeHigh;
            entry.fromProjectRoot = fromRoot;
            entry.siblingHeader = FindPreludeSiblingHeader(relativePath, fromRoot, watchedList->arena);
            watchedList->files.push_back(Move(entry));
        };

        const auto tryReadCandidate = [&](const b8 fromRoot) -> b8{
            ::Path<MetaArena> diskPath(arena);
            if(!BuildProjectCandidatePath(relativePath, fromRoot, arena, diskPath))
                return false;
            outText.clear();
            if(!ReadTextFile(diskPath, outText))
                return false;
            recordWatched(diskPath, fromRoot);
            return true;
        };

        return tryReadCandidate(true) || tryReadCandidate(false);
    }

    void insertUniqueIndex(HashMap<MStringView, usize, MetaArena, MStringViewHash>& map, const MStringView key, const usize idx){
        if(!key.empty())
            map.emplace(key, idx);
    }

    void insertUniquePairIndex(HashMap<StringViewPair, usize, MetaArena, StringViewPairHash>& map, const MStringView a, const MStringView b, const usize idx){
        if(!a.empty() && !b.empty())
            map.emplace(StringViewPair{ a, b }, idx);
    }

    [[nodiscard]] MStringView ownString(const MStringView text){
        if(text.empty())
            return {};
        const char* const srcBegin = m_sourceText.data();
        const char* const srcEnd = srcBegin + m_sourceText.size();
        if(text.data() >= srcBegin && text.data() + text.size() <= srcEnd)
            return text;
        m_ownedStrings.push_back(MakeGlobalUnique<MString>(m_arena, text.data(), text.size(), m_arena));
        const MString& stored = *m_ownedStrings.back();
        return MStringView(stored.data(), stored.size());
    }

    [[nodiscard]] MStringView allocOwnedString(MString&& text){
        if(text.empty())
            return {};
        m_ownedStrings.push_back(MakeGlobalUnique<MString>(m_arena, Move(text)));
        const MString& stored = *m_ownedStrings.back();
        return MStringView(stored.data(), stored.size());
    }

    [[nodiscard]] Expr* cloneConstantExpr(const Expr* const src){
        if(!src)
            return nullptr;
        m_ownedExprs.push_back(MakeGlobalUnique<Expr>(m_arena, m_arena));
        Expr* const dst = m_ownedExprs.back().get();
        dst->kind = src->kind;
        dst->layoutQuery = src->layoutQuery;
        dst->op = src->op;
        dst->span = src->span;
        dst->text = ownString(src->text);
        dst->isPostfix = src->isPostfix;
        dst->lhs = cloneConstantExpr(src->lhs);
        dst->rhs = cloneConstantExpr(src->rhs);
        dst->targetType = cloneTypeRef(src->targetType);
        dst->scopeChain.reserve(src->scopeChain.size());
        for(const MStringView seg : src->scopeChain)
            dst->scopeChain.push_back(ownString(seg));
        dst->arguments.reserve(src->arguments.size());
        for(const Expr* const arg : src->arguments)
            dst->arguments.push_back(cloneConstantExpr(arg));
        return dst;
    }

    [[nodiscard]] TypeRef* cloneTypeRef(const TypeRef* const src){
        if(!src)
            return nullptr;
        m_ownedTypeRefs.push_back(MakeGlobalUnique<TypeRef>(m_arena, m_arena));
        TypeRef* const dst = m_ownedTypeRefs.back().get();
        dst->name = ownString(src->name);
        dst->refMode = src->refMode;
        dst->funcCaptureBytes = src->funcCaptureBytes;
        dst->span = src->span;
        dst->isFuncType = src->isFuncType;
        dst->isAuto = src->isAuto;
        dst->templateArgs.reserve(src->templateArgs.size());
        for(const TypeArg& arg : src->templateArgs)
            dst->templateArgs.push_back(TypeArg{ cloneTypeRef(arg.type), cloneConstantExpr(arg.constantExpr) });
        dst->funcReturnType = cloneTypeRef(src->funcReturnType);
        dst->funcParams.reserve(src->funcParams.size());
        for(const FuncParamType& fp : src->funcParams)
            dst->funcParams.push_back(FuncParamType{ fp.mode, cloneTypeRef(fp.type) });
        return dst;
    }

    [[nodiscard]] Span<const TemplateParamDecl> cloneTemplateParams(const Span<const TemplateParamDecl> src){
        if(src.empty())
            return {};
        m_ownedTemplateParamLists.push_back(MakeGlobalUnique<MVector<TemplateParamDecl>>(m_arena, m_arena));
        MVector<TemplateParamDecl>& dstList = *m_ownedTemplateParamLists.back();
        dstList.reserve(src.size());
        for(const TemplateParamDecl& tp : src){
            dstList.emplace_back(m_arena);
            TemplateParamDecl& dst = dstList.back();
            dst.name = ownString(tp.name);
            dst.constValueType = cloneTypeRef(tp.constValueType);
            dst.interfaceBounds.reserve(tp.interfaceBounds.size());
            for(const TypeRef* const bound : tp.interfaceBounds)
                dst.interfaceBounds.push_back(cloneTypeRef(bound));
            dst.span = tp.span;
        }
        return Span<const TemplateParamDecl>(dstList.data(), dstList.size());
    }

    MString buildPairKey(const MStringView a, const MStringView b){
        MString key(m_arena);
        key.reserve(a.size() + 1u + b.size());
        key.append(a.data(), a.size());
        key.push_back('\n');
        key.append(b.data(), b.size());
        return key;
    }

    [[nodiscard]] BuiltinFunctionArgRule::Enum allocRuleId()const noexcept{
        return static_cast<BuiltinFunctionArgRule::Enum>(
            static_cast<usize>(BuiltinFunctionArgRule::StaticCount) + m_argRules.size()
        );
    }

    [[nodiscard]] BuiltinFunctionArgRule::Enum resolveArgRule(const ParamDecl& param){
        if(!param.type)
            return BuiltinFunctionArgRule::Any;
        const TypeRef& type = *param.type;
        const b8 isMut = (param.mode == ParamPassingMode::Mut || param.mode == ParamPassingMode::Out);

        if(type.isFuncType){
            if(type.funcParams.size() > BuiltinVisitorRuleInfo::s_MaxParams)
                return BuiltinFunctionArgRule::Any;
            BuiltinVisitorRuleInfo info{};
            info.paramCount = static_cast<u8>(type.funcParams.size());
            MString vKey(m_arena);
            vKey.push_back(static_cast<char>('0' + info.paramCount));
            for(u8 i = 0u; i < info.paramCount; ++i){
                const FuncParamType& fp = type.funcParams[i];
                info.paramTypes[i] = ownString(fp.type ? fp.type->name : MStringView{});
                info.paramMutable[i] = (fp.mode == ParamPassingMode::Mut);
                vKey.push_back('\n');
                vKey.append(info.paramTypes[i].data(), info.paramTypes[i].size());
                vKey.push_back('\t');
                vKey.push_back(info.paramMutable[i] ? '1' : '0');
            }
            if(const auto it = m_visitorRuleByKey.find(MStringView(vKey.data(), vKey.size())); it != m_visitorRuleByKey.end())
                return it->second;
            const BuiltinFunctionArgRule::Enum ruleId = allocRuleId();
            info.rule = ruleId;
            m_argRules.push_back(BuiltinFunctionArgRuleInfo{ ruleId, {}, {}, {}, false, false, false });
            m_visitorRules.push_back(info);
            m_visitorRuleByKey.emplace(Move(vKey), ruleId);
            return ruleId;
        }

        if(type.isAuto)
            return isMut ? BuiltinFunctionArgRule::MutAny : BuiltinFunctionArgRule::Any;

        const MStringView tname = type.name;
        if(!isMut && tname == BuiltinTypeSemantics::StringViewTypeName())
            return BuiltinFunctionArgRule::TextView;
        if(isMut && tname == "String")
            return BuiltinFunctionArgRule::MutString;
        if(isMut && tname == "CompactString")
            return BuiltinFunctionArgRule::MutTextBuffer;
        if(isMut && tname == BuiltinTypeSemantics::UInt32ScalarTypeName())
            return BuiltinFunctionArgRule::MutU32;
        if(!isMut && tname == BuiltinTypeSemantics::UInt32ScalarTypeName())
            return BuiltinFunctionArgRule::U32Scalar;
        if(!isMut && tname == BuiltinTypeSemantics::Int64ScalarTypeName())
            return BuiltinFunctionArgRule::I64Scalar;
        if(isMut && tname == BuiltinTypeSemantics::UInt64ScalarTypeName())
            return BuiltinFunctionArgRule::MutU64;
        if(!isMut && tname == BuiltinTypeSemantics::UInt64ScalarTypeName())
            return BuiltinFunctionArgRule::U64Scalar;
        if(isMut && tname == BuiltinTypeSemantics::UsizeScalarTypeName())
            return BuiltinFunctionArgRule::MutUsize;
        if(isMut && tname == BuiltinTypeSemantics::Float32ScalarTypeName())
            return BuiltinFunctionArgRule::MutF32Scalar;
        if(!isMut && tname == BuiltinTypeSemantics::Float32ScalarTypeName())
            return BuiltinFunctionArgRule::F32Scalar;
        if(isMut && tname == BuiltinTypeSemantics::Float64ScalarTypeName())
            return BuiltinFunctionArgRule::MutF64Scalar;
        if(!isMut && tname == BuiltinTypeSemantics::Float64ScalarTypeName())
            return BuiltinFunctionArgRule::F64Scalar;
        if(!isMut && tname == BuiltinTypeSemantics::BoolScalarTypeName())
            return BuiltinFunctionArgRule::BoolScalar;
        if(!isMut && tname == "isize")
            return BuiltinFunctionArgRule::Integer;
        if(!isMut && tname == BuiltinTypeSemantics::NameTypeName())
            return BuiltinFunctionArgRule::NameValue;
        if(!isMut && tname == BuiltinTypeSemantics::PathTypeName())
            return BuiltinFunctionArgRule::PathValue;
        if(tname == BuiltinTypeSemantics::VectorSingleTypeName())
            return isMut ? BuiltinFunctionArgRule::MutVectorSingleArg : BuiltinFunctionArgRule::VectorSingleArg;
        if(tname == BuiltinTypeSemantics::VectorDoubleTypeName())
            return isMut ? BuiltinFunctionArgRule::MutVectorDoubleArg : BuiltinFunctionArgRule::VectorDoubleArg;
        if(tname == "MatrixSingle")
            return isMut ? BuiltinFunctionArgRule::MutMatrixSingleArg : BuiltinFunctionArgRule::MatrixSingleArg;
        if(tname == "MatrixDouble")
            return isMut ? BuiltinFunctionArgRule::MutMatrixDoubleArg : BuiltinFunctionArgRule::MatrixDoubleArg;
        if(tname == "Span" && type.templateArgs.size() == 1u && type.templateArgs[0].type){
            const MStringView elemName = type.templateArgs[0].type->name;
            if(elemName == BuiltinTypeSemantics::ByteScalarTypeName())
                return isMut ? BuiltinFunctionArgRule::MutableByteSequence : BuiltinFunctionArgRule::ReadableByteSequence;
            if(isMut && elemName == BuiltinTypeSemantics::UInt32ScalarTypeName())
                return BuiltinFunctionArgRule::MutableU32Sequence;
            if(isMut && elemName == BuiltinTypeSemantics::UInt64ScalarTypeName())
                return BuiltinFunctionArgRule::MutableU64Sequence;
            if(!isMut && elemName == BuiltinTypeSemantics::UsizeScalarTypeName())
                return BuiltinFunctionArgRule::UsizeSpan;
        }
        if(isMut && tname == "FixedVector" && type.templateArgs.size() == 2u && type.templateArgs[0].type && type.templateArgs[0].type->name == BuiltinTypeSemantics::ByteScalarTypeName())
            return BuiltinFunctionArgRule::MutByteFixedVector;
        if(isMut && tname == "Array" && type.templateArgs.size() == 2u && type.templateArgs[0].type && type.templateArgs[0].type->name == BuiltinTypeSemantics::UInt64ScalarTypeName()){
            const Expr* countExpr = type.templateArgs[1].constantExpr;
            u64 parsedCount = 0u;
            if(countExpr && countExpr->kind == ExprKind::IntegerLiteral && LiteralDecoder::TryParseUnsignedIntegerLiteral(countExpr->text, parsedCount) && parsedCount == 64u)
                return BuiltinFunctionArgRule::MutableU64Array64;
        }

        MString key = buildPairKey(tname, isMut ? MStringView("1") : MStringView("0"));
        if(const auto it = m_exactRuleByKey.find(MStringView(key.data(), key.size())); it != m_exactRuleByKey.end())
            return it->second;

        const BuiltinFunctionArgRule::Enum ruleId = allocRuleId();
        const MStringView ownedType = ownString(tname);
        const MStringView msgPrefix = isMut
            ? MStringView("built-in function argument must be a mutable ")
            : MStringView("built-in function argument must be ");
        const MStringView msgSuffix = isMut ? MStringView(" variable") : MStringView{};
        MString msg(m_arena);
        msg.reserve(msgPrefix.size() + ownedType.size() + msgSuffix.size());
        msg.append(msgPrefix.data(), msgPrefix.size());
        msg.append(ownedType.data(), ownedType.size());
        msg.append(msgSuffix.data(), msgSuffix.size());
        const MStringView ownedMsg = allocOwnedString(Move(msg));

        m_argRules.push_back(BuiltinFunctionArgRuleInfo{ ruleId, ownedType, ownedType, ownedMsg, isMut, false, false });
        m_exactRuleByKey.emplace(Move(key), ruleId);
        return ruleId;
    }

    void unpackReturnType(
        const TypeRef* const retType,
        const MStringView templateParamName,
        MStringView& outTypeName,
        MStringView& outTypeArgName,
        MStringView& outNestedTypeArgName,
        MStringView& outErrorTypeName,
        BuiltinFunctionReturnRule::Enum* const outReturnRule
    ){
        outTypeName = {};
        outTypeArgName = {};
        outNestedTypeArgName = {};
        outErrorTypeName = {};
        if(outReturnRule)
            *outReturnRule = BuiltinFunctionReturnRule::FixedType;
        if(!retType)
            return;

        if(!templateParamName.empty()){
            if(retType->name == templateParamName){
                if(outReturnRule)
                    *outReturnRule = BuiltinFunctionReturnRule::CallTemplateArg0;
                return;
            }
            if(!retType->templateArgs.empty() && retType->templateArgs[0].type){
                const TypeRef* const arg0 = retType->templateArgs[0].type;
                if(arg0->name == templateParamName){
                    outTypeName = ownString(retType->name);
                    if(retType->templateArgs.size() >= 2u && retType->templateArgs[1].type)
                        outErrorTypeName = ownString(retType->templateArgs[1].type->name);
                    if(outReturnRule)
                        *outReturnRule = BuiltinFunctionReturnRule::CallTemplateArg0;
                    return;
                }
                if(!arg0->templateArgs.empty() && arg0->templateArgs[0].type && arg0->templateArgs[0].type->name == templateParamName){
                    outTypeName = ownString(retType->name);
                    outTypeArgName = ownString(arg0->name);
                    if(retType->templateArgs.size() >= 2u && retType->templateArgs[1].type)
                        outErrorTypeName = ownString(retType->templateArgs[1].type->name);
                    if(outReturnRule)
                        *outReturnRule = BuiltinFunctionReturnRule::CallTemplateArg0;
                    return;
                }
            }
        }

        outTypeName = ownString(retType->name);
        if(!retType->templateArgs.empty() && retType->templateArgs[0].type){
            const TypeRef* const arg0 = retType->templateArgs[0].type;
            outTypeArgName = ownString(arg0->name);
            if(!arg0->templateArgs.empty() && arg0->templateArgs[0].type)
                outNestedTypeArgName = ownString(arg0->templateArgs[0].type->name);
        }
        if(retType->templateArgs.size() >= 2u && retType->templateArgs[1].type)
            outErrorTypeName = ownString(retType->templateArgs[1].type->name);
    }

    void loadEnums(const MVector<EnumDecl*>& enums){
        for(const EnumDecl* en : enums){
            if(!en || en->name.empty())
                continue;
            BuiltinEnumInfo info{};
            info.adhdName = ownString(en->name);
            info.cppTypeName = ownString(en->cppExportName);
            info.cppScopeName = ownString(ContractSemantics::StripWrappedNwbEnumSuffix(en->cppExportName));
            info.requiredHeader = ownString(en->requiredHeader);
            info.byteSize = static_cast<u32>(en->underlyingSize);
            info.byteAlign = static_cast<u32>(en->underlyingAlign);
            info.isFlag = en->isFlag;

            const usize idx = m_enums.size();
            m_enums.push_back(info);
            insertUniqueIndex(m_enumByName, info.adhdName, idx);

            for(const EnumEntry& entry : en->entries){
                if(entry.name.empty())
                    continue;
                const MStringView ownedEntry = ownString(entry.name);
                m_enumEntries.push_back(BuiltinEnumEntryInfo{ info.adhdName, ownedEntry });
                m_enumEntryByKey.insert(StringViewPair{ info.adhdName, ownedEntry });
            }
        }
    }

    void loadClasses(const MVector<ClassDecl*>& classes){
        HashMap<MStringView, const ClassDecl*, MetaArena, MStringViewHash> slangCandidates(m_arena);
        for(const ClassDecl* cls : classes){
            if(cls && !cls->name.empty() && cls->isSlangStruct && !cls->fields.empty())
                slangCandidates.emplace(cls->name, cls);
        }

        const auto isTypeGpuPortable = [&](const TypeRef* const tr) -> b8{
            return IsTypeGpuPortableWith(
                tr,
                [](const TypeRef* const t)noexcept{ return t; },
                [](const MStringView name)noexcept{ return StripScopePrefix(name); },
                [&](const MStringView base){
                    if(m_enumByName.find(base) != m_enumByName.end())
                        return true;
                    for(const BuiltinSlangStructRecord& rec : m_slangStructs){
                        if(rec.name == base)
                            return true;
                    }
                    return false;
                },
                [&](const MStringView base) -> const ClassDecl*{
                    const auto candIt = slangCandidates.find(base);
                    return candIt != slangCandidates.end() ? candIt->second : nullptr;
                });
        };

        for(const ClassDecl* cls : classes){
            if(!cls || cls->name.empty())
                continue;
            BuiltinObjectTypeInfo obj{};
            obj.adhdName = ownString(cls->name);
            obj.cppExportName = ownString(cls->cppExportName);
            obj.requiredHeader = ownString(cls->requiredHeader);
            obj.byteSize = cls->hasExplicitLayout ? static_cast<u32>(cls->totalSize) : 8u;
            obj.byteAlign = cls->hasExplicitLayout ? static_cast<u32>(cls->totalAlign) : 8u;
            obj.isArenaBacked = cls->isArenaOwner;
            obj.isSelfDefaulted = cls->isSelfDefaulted;
            obj.isNothrowDefaultConstructible = cls->isNothrowDefaultConstructible;
            obj.isSmallValue = cls->isSmallValue;
            obj.isBorrowView = cls->isBorrowView;
            obj.isBinarySerializable = cls->isBinarySerializable;
            obj.isSingleValueCtor = false;
            obj.emitsBraceFieldInit = cls->emitsBraceFieldInit;
            obj.isStringLike = false;
            obj.isStringSwitch = cls->isEqualitySwitch;
            obj.isNonThreadSafeContainer = cls->isNonThreadSafeContainer;
            obj.isNwbMapKey = false;
            obj.arenaCtorMode = cls->arenaCtorMode;
            obj.isCopyMoveConstructible = cls->isCopyConstructible;
            obj.isAssignable = cls->isCopyAssignable;
            obj.isAbstract = cls->isAbstract;
            obj.isPolymorphicBase = cls->isPolymorphicBase;
            obj.isEmptyBase = cls->isEmptyBase;
            obj.formatArgWrapKind = 0u;
            obj.templateParams = cloneTemplateParams(cls->templateParams);

            const usize objIdx = m_objectTypes.size();
            m_objectTypes.push_back(obj);
            insertUniqueIndex(m_objectTypeByName, obj.adhdName, objIdx);

            ClassDecl* polyDecl = nullptr;
            if(cls->isPolymorphicBase){
                m_polymorphicDecls.push_back(MakeGlobalUnique<ClassDecl>(m_arena, m_arena));
                polyDecl = m_polymorphicDecls.back().get();
                polyDecl->name = obj.adhdName;
                polyDecl->isExtern = true;
                polyDecl->isPolymorphicBase = true;
                polyDecl->externBaseConstructors.reserve(cls->externBaseConstructors.size());
                for(const ClassDecl::ExternBaseCtorInfo& bc : cls->externBaseConstructors){
                    ClassDecl::ExternBaseCtorInfo copyBc(m_arena);
                    copyBc.minArgs = bc.minArgs;
                    copyBc.isNothrow = bc.isNothrow;
                    copyBc.params.reserve(bc.params.size());
                    for(const ClassDecl::ExternBaseCtorParam& bp : bc.params)
                        copyBc.params.push_back(ClassDecl::ExternBaseCtorParam{ ownString(bp.canonicalType), bp.isConst, bp.isReference });
                    polyDecl->externBaseConstructors.push_back(Move(copyBc));
                }
                insertUniqueIndex(m_polymorphicDeclByName, obj.adhdName, m_polymorphicDecls.size() - 1u);
            }

            b8 allSlangFieldsPortable = cls->isSlangStruct && !cls->fields.empty();
            if(allSlangFieldsPortable){
                for(const FieldDecl* field : cls->fields){
                    if(!field || field->isStatic || !field->type || field->name.empty() || !isTypeGpuPortable(field->type)){
                        allSlangFieldsPortable = false;
                        break;
                    }
                }
            }
            if(allSlangFieldsPortable){
                BuiltinSlangStructRecord rec(m_arena);
                rec.name = obj.adhdName;
                rec.cppExportName = obj.cppExportName;
                if(!cls->cppNamespace.empty()){
                    rec.cppNamespace = ownString(cls->cppNamespace);
                }
                else if(!obj.cppExportName.empty()){
                    MStringView trimmed = obj.cppExportName;
                    if(trimmed.starts_with(ContractSemantics::s_CppScopeSeparator))
                        trimmed.remove_prefix(ContractSemantics::s_CppScopeSeparator.size());
                    const usize lastSep = trimmed.rfind(ContractSemantics::s_CppScopeSeparator);
                    if(lastSep != MStringView::npos)
                        rec.cppNamespace = ownString(trimmed.substr(0u, lastSep));
                }
                rec.requiredHeader = obj.requiredHeader;
                rec.totalSize = cls->totalSize;
                rec.totalAlign = cls->totalAlign;
                rec.hasExplicitLayout = cls->hasExplicitLayout;
                rec.isSmallValue = cls->isSmallValue;
                rec.isCopyConstructible = cls->isCopyConstructible;
                rec.isCopyAssignable = cls->isCopyAssignable;
                rec.isMoveConstructible = cls->isMoveConstructible;
                rec.isMoveAssignable = cls->isMoveAssignable;
                rec.isSelfDefaulted = cls->isSelfDefaulted;
                rec.isNothrowDefaultConstructible = cls->isNothrowDefaultConstructible;
                rec.isBinarySerializable = cls->isBinarySerializable;
                rec.emitsBraceFieldInit = cls->emitsBraceFieldInit;
                rec.isEqualitySwitch = cls->isEqualitySwitch;
                for(const FieldDecl* field : cls->fields){
                    if(!field || field->isStatic || !field->type || field->name.empty())
                        continue;
                    rec.fields.push_back(BuiltinSlangStructField{
                        ownString(field->name),
                        cloneTypeRef(field->type),
                        field->isConst
                    });
                }
                m_slangStructs.push_back(Move(rec));
            }

            for(const FieldDecl* field : cls->fields){
                if(!field || !field->type || field->name.empty())
                    continue;
                BuiltinFieldInfo fInfo{};
                fInfo.receiverTypeName = obj.adhdName;
                fInfo.fieldName = ownString(field->name);
                fInfo.fieldTypeName = ownString(field->type->name);
                if(!field->type->templateArgs.empty()){
                    if(field->type->templateArgs[0].type)
                        fInfo.elemTypeName = ownString(field->type->templateArgs[0].type->name);
                    if(field->type->templateArgs.size() >= 2u)
                        fInfo.countExpr = cloneConstantExpr(field->type->templateArgs[1].constantExpr);
                }
                if(SymbolTable::IsSimdRegisterType(fInfo.fieldTypeName) && m_simdFieldTypes.find(obj.adhdName) == m_simdFieldTypes.end())
                    m_simdFieldTypes.emplace(MString(obj.adhdName.data(), obj.adhdName.size(), m_arena), 1u);

                const usize fIdx = m_fields.size();
                m_fields.push_back(fInfo);
                insertUniquePairIndex(m_fieldByKey, obj.adhdName, fInfo.fieldName, fIdx);
            }

            for(const MethodDecl* method : cls->methods){
                if(!method || method->name.empty())
                    continue;
                BuiltinReceiverMethodInfo rm{};
                rm.receiverTypeName = obj.adhdName;
                rm.methodName = ownString(method->name);
                const MStringView methodTplName = !method->templateParams.empty() ? method->templateParams[0].name : MStringView{};
                const MStringView classTplName = (!cls->templateParams.empty() && !cls->templateParams[0].constValueType) ? cls->templateParams[0].name : MStringView{};
                if(method->returnType && !classTplName.empty() && method->returnType->templateArgs.empty() && method->returnType->name == classTplName){
                    rm.returnsFirstTypeArg = true;
                }
                else if(method->returnType && !classTplName.empty() && !method->returnType->templateArgs.empty()
                    && method->returnType->templateArgs[0].type
                    && method->returnType->templateArgs[0].type->templateArgs.empty()
                    && method->returnType->templateArgs[0].type->name == classTplName)
                {
                    rm.returnsFirstTypeArg = true;
                    rm.returnTypeName = ownString(method->returnType->name);
                    rm.returnTypeArgRefMode = method->returnType->templateArgs[0].type->refMode;
                    if(method->returnType->templateArgs.size() >= 2u && method->returnType->templateArgs[1].type)
                        rm.returnErrorTypeName = ownString(method->returnType->templateArgs[1].type->name);
                }
                else{
                    unpackReturnType(method->returnType, methodTplName, rm.returnTypeName, rm.returnTypeArgName, rm.returnNestedTypeArgName, rm.returnErrorTypeName, nullptr);
                    if(method->returnType && !method->returnType->templateArgs.empty() && method->returnType->templateArgs[0].type)
                        rm.returnTypeArgRefMode = method->returnType->templateArgs[0].type->refMode;
                }
                rm.synthesizeTypeRef = true;
                rm.isMutating = !method->isConst;
                rm.returnRefMode = method->returnType ? method->returnType->refMode : ParamPassingMode::None;
                rm.returnsReference = method->returnsReference || rm.returnRefMode != ParamPassingMode::None;
                rm.allowsCppUnwind = method->allowsCppUnwind;

                const usize rmIdx = m_receiverMethods.size();
                m_receiverMethods.push_back(rm);
                insertUniquePairIndex(m_receiverMethodByKey, obj.adhdName, rm.methodName, rmIdx);

                if(!method->isVariadic && !method->isOperator && method->params.size() <= 9u){
                    BuiltinReceiverSignatureInfo sig{};
                    sig.receiverTypeName = obj.adhdName;
                    sig.methodName = rm.methodName;
                    for(BuiltinFunctionArgRule::Enum& r : sig.argRules)
                        r = BuiltinFunctionArgRule::Any;
                    sig.arity = static_cast<u8>(method->params.size());
                    sig.minArity = method->hasDefaultArgs ? static_cast<u8>(method->minArgCount) : sig.arity;
                    sig.allowsCppUnwind = method->allowsCppUnwind;
                    for(usize pi = 0u; pi < method->params.size(); ++pi){
                        sig.argRules[pi] = resolveArgRule(method->params[pi]);
                        if(method->params[pi].cppConstReference)
                            sig.cppConstReferenceMask |= 1u << pi;
                        if(method->params[pi].retainsBorrow)
                            sig.retainedArgMask |= 1u << pi;
                    }

                    const usize sigIdx = m_receiverSignatures.size();
                    m_receiverSignatures.push_back(sig);
                    insertUniquePairIndex(m_receiverSigByKey, obj.adhdName, rm.methodName, sigIdx);
                }

                if(polyDecl){
                    m_polymorphicMethods.push_back(MakeGlobalUnique<MethodDecl>(m_arena, m_arena));
                    MethodDecl* const mCopy = m_polymorphicMethods.back().get();
                    mCopy->name = rm.methodName;
                    mCopy->isConst = method->isConst;
                    mCopy->isVariadic = method->isVariadic;
                    mCopy->allowsCppUnwind = method->allowsCppUnwind;
                    mCopy->returnType = cloneTypeRef(method->returnType);
                    mCopy->params.reserve(method->params.size());
                    for(const ParamDecl& p : method->params){
                        ParamDecl pCopy{};
                        pCopy.mode = p.mode;
                        pCopy.name = ownString(p.name);
                        pCopy.type = cloneTypeRef(p.type);
                        pCopy.cppConstReference = p.cppConstReference;
                        mCopy->params.push_back(Move(pCopy));
                    }
                    polyDecl->methods.push_back(mCopy);
                }
            }
        }

        const auto computeTypeLayout = [&](const auto& self, const TypeRef& type, const u32 depth, usize& outSize, usize& outAlign)noexcept -> void{
            if(depth > 16u || type.refMode != ParamPassingMode::None || type.isFuncType){
                outSize = 8u;
                outAlign = 8u;
                return;
            }
            const MStringView tname = type.name;
            if(const BuiltinScalarTypeInfo* scalarInfo = BuiltinTypeSemantics::FindBuiltinScalarType(tname)){
                outSize = scalarInfo->byteSize;
                outAlign = scalarInfo->byteAlign;
                return;
            }
            if(const BuiltinObjectTypeInfo* objInfo = FindBuiltinByAdhdName(s_BuiltinObjectTypes, tname)){
                outSize = objInfo->byteSize;
                outAlign = objInfo->byteAlign;
                return;
            }
            if(const BuiltinObjectTypeInfo* objInfo = findObjectType(tname)){
                outSize = objInfo->byteSize;
                outAlign = objInfo->byteAlign;
                return;
            }
            if(const BuiltinEnumInfo* enumInfo = findEnum(tname)){
                outSize = enumInfo->byteSize;
                outAlign = enumInfo->byteAlign;
                return;
            }
            if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinByAdhdName(s_BuiltinUnalignedVectorTypes, tname)){
                outSize = unalignedInfo->byteSize;
                outAlign = unalignedInfo->byteAlign;
                return;
            }
            if(const BuiltinSimdVectorInfo* vecInfo = FindBuiltinByAdhdName(s_BuiltinSimdVectorTypes, tname)){
                outSize = vecInfo->byteSize;
                outAlign = vecInfo->byteAlign;
                return;
            }
            if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinByAdhdName(s_BuiltinSimdMatrixTypes, tname)){
                outSize = matInfo->byteSize;
                outAlign = matInfo->byteAlign;
                return;
            }
            if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinByAdhdName(s_BuiltinGenericTypes, tname)){
                if(genericInfo->byteSize > 0u){
                    outSize = genericInfo->byteSize;
                    outAlign = genericInfo->byteAlign;
                    return;
                }
                const auto resolveInner = [&](const TypeRef& innerType, const u32 innerDepth, usize& innerSize, usize& innerAlign)noexcept{
                    self(self, innerType, innerDepth, innerSize, innerAlign);
                };
                const auto parseCount = [](const TypeArg& countArg)noexcept -> usize{
                    const Expr* countExpr = countArg.constantExpr;
                    u64 countVal = 0u;
                    if(countExpr && countExpr->kind == ExprKind::IntegerLiteral && LiteralDecoder::TryParseUnsignedIntegerLiteral(countExpr->text, countVal) && countVal > 0u)
                        return static_cast<usize>(countVal);
                    return 1u;
                };
                if(ResolveInlineGenericLayout(*genericInfo, type, depth, resolveInner, parseCount, outSize, outAlign))
                    return;
            }
            outSize = 8u;
            outAlign = 8u;
        };

        for(usize pass = 0u; pass <= classes.size(); ++pass){
            b8 changed = false;
            for(const ClassDecl* cls : classes){
                if(!cls || cls->name.empty() || cls->hasExplicitLayout)
                    continue;
                const auto it = m_objectTypeByName.find(cls->name);
                if(it == m_objectTypeByName.end())
                    continue;
                usize computedSize = 8u;
                usize computedAlign = 8u;
                const auto resolveField = [&](const TypeRef& fieldType, usize& fieldSize, usize& fieldAlign)noexcept{
                    computeTypeLayout(computeTypeLayout, fieldType, 0u, fieldSize, fieldAlign);
                };
                ComputeSequentialExternClassLayout(*cls, cls->isPolymorphicBase, resolveField, computedSize, computedAlign);
                const u32 newSize = computedSize <= Limit<u32>::s_Max ? static_cast<u32>(computedSize) : Limit<u32>::s_Max;
                const u32 newAlign = computedAlign <= Limit<u32>::s_Max ? static_cast<u32>(computedAlign) : Limit<u32>::s_Max;
                BuiltinObjectTypeInfo& obj = m_objectTypes[it->second];
                if(obj.byteSize != newSize || obj.byteAlign != newAlign){
                    obj.byteSize = newSize;
                    obj.byteAlign = newAlign;
                    changed = true;
                }
            }
            if(!changed)
                break;
        }
    }

    void loadFunctions(const MVector<MethodDecl*>& functions){
        for(const MethodDecl* fn : functions){
            if(!fn || fn->name.empty())
                continue;
            BuiltinFunctionInfo info{};
            info.adhdName = ownString(fn->name);
            info.cppExportName = ownString(fn->cppExportName);
            info.requiredHeader = ownString(fn->requiredHeader);
            const MStringView fnTplName = !fn->templateParams.empty() ? fn->templateParams[0].name : MStringView{};
            unpackReturnType(fn->returnType, fnTplName, info.returnTypeName, info.returnTypeArgName, info.returnNestedTypeArgName, info.returnErrorTypeName, &info.returnRule);
            info.minArity = fn->minArgCount;
            info.arity = fn->params.size() <= info.argRules.size() ? fn->params.size() : info.argRules.size();
            info.byteViewArgMask = fn->byteViewArgMask;
            info.platformLiteralArgMask = fn->platformLiteralArgMask;
            info.prependsScratchArena = fn->injectsCallerArena;
            info.isVariadic = fn->isVariadic;
            info.wrapsFormatArgs = false;
            info.requiresExplicitTypeArg = !fn->templateParams.empty();
            info.returnsBorrowedView = fn->returnsBorrowedView;
            info.rejectsSimdStorage = false;
            info.returnsReference = fn->returnsReference || (fn->returnType && fn->returnType->refMode != ParamPassingMode::None);
            info.allowsCppUnwind = fn->allowsCppUnwind;
            info.isResolvedExtern = fn->isResolvedExtern;
            for(BuiltinFunctionArgRule::Enum& r : info.argRules)
                r = BuiltinFunctionArgRule::Any;
            for(usize pi = 0u; pi < info.arity; ++pi){
                const ParamDecl& param = fn->params[pi];
                if(!fnTplName.empty() && param.type && param.type->name == fnTplName && param.type->templateArgs.empty()){
                    info.explicitTypeParamMask |= 1u << pi;
                    info.argRules[pi] = (param.mode == ParamPassingMode::Mut || param.mode == ParamPassingMode::Out) ? BuiltinFunctionArgRule::MutAny : BuiltinFunctionArgRule::Any;
                }
                else
                    info.argRules[pi] = resolveArgRule(param);
                if(fn->params[pi].retainsBorrow)
                    info.retainedArgMask |= 1u << pi;
            }

            const usize fnIdx = m_functions.size();
            m_functions.push_back(info);
            insertUniqueIndex(m_functionByName, info.adhdName, fnIdx);
            IndexScopedSymbolKey(m_scopedFunctionByKey, info.cppExportName, fnIdx, true);
        }
    }

    void loadGlobalConstants(const MVector<Stmt*>& constants){
        for(const Stmt* stmt : constants){
            if(!stmt || stmt->kind != StmtKind::VarDecl || stmt->name.empty() || !stmt->varType)
                continue;
            BuiltinGlobalConstantInfo gc{};
            gc.adhdName = ownString(stmt->name);
            gc.cppExportName = ownString(stmt->cppExportName);
            gc.adhdTypeName = ownString(stmt->varType->name);
            gc.requiredHeader = ownString(stmt->requiredHeader);

            const usize gcIdx = m_globalConstants.size();
            m_globalConstants.push_back(gc);
            insertUniqueIndex(m_globalConstantByName, gc.adhdName, gcIdx);
            IndexScopedSymbolKey(m_scopedConstantByKey, gc.cppExportName, gcIdx, false);
        }
    }

    void loadRegistrations(const MVector<RegistrationBinding>& bindings){
        for(const RegistrationBinding& binding : bindings){
            if(binding.name.empty() || binding.cppName.empty() || binding.header.empty())
                continue;
            RegistrationBinding stored{};
            stored.name = ownString(binding.name);
            stored.cppName = ownString(binding.cppName);
            stored.header = ownString(binding.header);
            stored.parameterCount = binding.parameterCount;
            const usize regIdx = m_registrations.size();
            m_registrations.push_back(stored);
            insertUniqueIndex(m_registrationByName, stored.name, regIdx);
        }
    }

    void recordLoadError(const MStringView source, const Span<const ParseError> errors, const MStringView fallback){
        m_loadError.assign("ADHD extern prelude");
        if(!source.empty())
            m_loadError.append(" '").append(source).append("'");
        if(errors.empty()){
            m_loadError.append(": ").append(fallback);
            return;
        }
        const ParseError& first = errors.front();
        m_loadError.append(StringFormat(m_arena, ":{}:{}: {}", first.line, first.column, first.message));
    }

    void resetRegistryState()noexcept{
        m_sourceText.clear();
        m_loadError.clear();
        m_ownedStrings.clear();
        m_ownedTypeRefs.clear();
        m_ownedExprs.clear();
        m_ownedTemplateParamLists.clear();
        m_objectTypes.clear();
        m_enums.clear();
        m_enumEntries.clear();
        m_fields.clear();
        m_receiverMethods.clear();
        m_receiverSignatures.clear();
        m_argRules.clear();
        m_visitorRules.clear();
        m_functions.clear();
        m_globalConstants.clear();
        m_registrations.clear();
        m_objectTypeByName.clear();
        m_enumByName.clear();
        m_enumEntryByKey.clear();
        m_fieldByKey.clear();
        m_receiverMethodByKey.clear();
        m_receiverSigByKey.clear();
        m_functionByName.clear();
        m_scopedFunctionByKey.clear();
        m_globalConstantByName.clear();
        m_scopedConstantByKey.clear();
        m_registrationByName.clear();
        m_simdFieldTypes.clear();
        m_exactRuleByKey.clear();
        m_visitorRuleByKey.clear();
        m_polymorphicDecls.clear();
        m_polymorphicMethods.clear();
        m_polymorphicDeclByName.clear();
        m_slangStructs.clear();
    }

    void rebuildLookupIndices(){
        for(usize i = 0u; i < m_enums.size(); ++i)
            insertUniqueIndex(m_enumByName, m_enums[i].adhdName, i);
        for(const BuiltinEnumEntryInfo& entry : m_enumEntries)
            m_enumEntryByKey.insert(StringViewPair{ entry.adhdEnumName, entry.entryName });
        for(usize i = 0u; i < m_objectTypes.size(); ++i)
            insertUniqueIndex(m_objectTypeByName, m_objectTypes[i].adhdName, i);
        for(usize i = 0u; i < m_fields.size(); ++i){
            const BuiltinFieldInfo& fInfo = m_fields[i];
            insertUniquePairIndex(m_fieldByKey, fInfo.receiverTypeName, fInfo.fieldName, i);
            if(SymbolTable::IsSimdRegisterType(fInfo.fieldTypeName) && m_simdFieldTypes.find(fInfo.receiverTypeName) == m_simdFieldTypes.end())
                m_simdFieldTypes.emplace(MString(fInfo.receiverTypeName.data(), fInfo.receiverTypeName.size(), m_arena), 1u);
        }
        for(usize i = 0u; i < m_receiverMethods.size(); ++i)
            insertUniquePairIndex(m_receiverMethodByKey, m_receiverMethods[i].receiverTypeName, m_receiverMethods[i].methodName, i);
        for(usize i = 0u; i < m_receiverSignatures.size(); ++i)
            insertUniquePairIndex(m_receiverSigByKey, m_receiverSignatures[i].receiverTypeName, m_receiverSignatures[i].methodName, i);
        for(usize i = 0u; i < m_functions.size(); ++i){
            insertUniqueIndex(m_functionByName, m_functions[i].adhdName, i);
            IndexScopedSymbolKey(m_scopedFunctionByKey, m_functions[i].cppExportName, i, true);
        }
        for(usize i = 0u; i < m_globalConstants.size(); ++i){
            insertUniqueIndex(m_globalConstantByName, m_globalConstants[i].adhdName, i);
            IndexScopedSymbolKey(m_scopedConstantByKey, m_globalConstants[i].cppExportName, i, false);
        }
        for(usize i = 0u; i < m_registrations.size(); ++i)
            insertUniqueIndex(m_registrationByName, m_registrations[i].name, i);
        for(usize i = 0u; i < m_polymorphicDecls.size(); ++i)
            insertUniqueIndex(m_polymorphicDeclByName, m_polymorphicDecls[i]->name, i);
    }

    [[nodiscard]] b8 tryLoadBinaryCache(MetaArena& scratchArena){
        const ::Path<MetaArena> cachePath = ResolvePreludeCachePath(scratchArena);
        Vector<u8, MetaArena> fileBytes(scratchArena);
        if(!ReadBinaryFile(cachePath, fileBytes) || fileBytes.size() < 20u)
            return false;

        PreludeBinaryReader reader(fileBytes.data(), fileBytes.size());
        u32 magic = 0u;
        u32 version = 0u;
        u64 schemaSig = 0u;
        u32 watchedCount = 0u;
        if(!reader.readValue(magic) || !reader.readValue(version) || !reader.readValue(schemaSig) || !reader.readValue(watchedCount))
            return false;
        if(magic != s_BinaryCacheMagic || version != s_BinaryCacheVersion || schemaSig != ComputeBinaryCacheSchemaSignature())
            return false;
        if(watchedCount < 2u || watchedCount > 16384u)
            return false;

        ::Path<MetaArena> candidateDiskPath(scratchArena);
        for(u32 wi = 0u; wi < watchedCount; ++wi){
            MStringView relPath;
            u64 expectedSize = 0u;
            u64 expectedMtimeLow = 0u;
            u64 expectedMtimeHigh = 0u;
            b8 fromRoot = false;
            b8 hadSiblingHeader = false;
            if(!reader.readRawStringView(relPath)
                || !reader.readValue(expectedSize)
                || !reader.readValue(expectedMtimeLow)
                || !reader.readValue(expectedMtimeHigh)
                || !reader.readBool(fromRoot)
                || !reader.readBool(hadSiblingHeader)
            )
                return false;
            if(hadSiblingHeader != !FindPreludeSiblingHeader(relPath, fromRoot, scratchArena).empty())
                return false;
            if(!BuildProjectCandidatePath(relPath, fromRoot, scratchArena, candidateDiskPath))
                return false;
            const Expected<DiskFileStamp> stamp = QueryDiskFileStamp(candidateDiskPath);
            if(!stamp)
                return false;
            if(stamp->sizeBytes != expectedSize || stamp->mtimeLow != expectedMtimeLow || stamp->mtimeHigh != expectedMtimeHigh)
                return false;
        }

        u32 stringBlobSize = 0u;
        if(!reader.readValue(stringBlobSize) || !reader.hasRemaining(stringBlobSize))
            return false;

        resetRegistryState();
        m_sourceText.resize(stringBlobSize);
        if(!reader.readBytes(m_sourceText.data(), stringBlobSize)){
            resetRegistryState();
            return false;
        }

        const auto resolveTypePtr = [&](const i32 idx)noexcept -> TypeRef*{
            if(idx < 0 || static_cast<usize>(idx) >= m_ownedTypeRefs.size())
                return nullptr;
            return m_ownedTypeRefs[static_cast<usize>(idx)].get();
        };
        const auto resolveExprPtr = [&](const i32 idx)noexcept -> Expr*{
            if(idx < 0 || static_cast<usize>(idx) >= m_ownedExprs.size())
                return nullptr;
            return m_ownedExprs[static_cast<usize>(idx)].get();
        };

        const auto readTypeRefAndPopulate = [&]() -> b8{
            u32 typeRefCount = 0u;
            u32 exprCount = 0u;
            if(!reader.readValue(typeRefCount) || typeRefCount > 65536u
                || !reader.readValue(exprCount) || exprCount > 65536u)
                return false;
            m_ownedTypeRefs.reserve(typeRefCount);
            for(u32 i = 0u; i < typeRefCount; ++i)
                m_ownedTypeRefs.push_back(MakeGlobalUnique<TypeRef>(m_arena, m_arena));
            m_ownedExprs.reserve(exprCount);
            for(u32 i = 0u; i < exprCount; ++i)
                m_ownedExprs.push_back(MakeGlobalUnique<Expr>(m_arena, m_arena));

            for(u32 i = 0u; i < typeRefCount; ++i){
                TypeRef& tr = *m_ownedTypeRefs[i];
                u8 refModeByte = 0u;
                u64 captureBytes = 0u;
                i32 funcRetIdx = -1;
                u32 tplArgCount = 0u;
                u32 funcParamCount = 0u;
                if(!reader.readStringRef(m_sourceText, tr.name)
                    || !reader.readValue(refModeByte)
                    || !reader.readValue(captureBytes)
                    || !reader.readValue(tr.span)
                    || !reader.readBool(tr.isFuncType)
                    || !reader.readBool(tr.isAuto)
                    || !reader.readValue(tplArgCount)
                    || !reader.readValue(funcRetIdx)
                    || !reader.readValue(funcParamCount)
                )
                    return false;
                if(tplArgCount > 1024u || funcParamCount > 1024u)
                    return false;
                tr.refMode = static_cast<ParamPassingMode::Enum>(refModeByte);
                tr.funcCaptureBytes = static_cast<usize>(captureBytes);
                tr.funcReturnType = resolveTypePtr(funcRetIdx);
                tr.templateArgs.reserve(tplArgCount);
                for(u32 a = 0u; a < tplArgCount; ++a){
                    i32 argTypeIdx = -1;
                    i32 constExprIdx = -1;
                    if(!reader.readValue(argTypeIdx) || !reader.readValue(constExprIdx))
                        return false;
                    tr.templateArgs.push_back(TypeArg{ resolveTypePtr(argTypeIdx), resolveExprPtr(constExprIdx) });
                }
                tr.funcParams.reserve(funcParamCount);
                for(u32 p = 0u; p < funcParamCount; ++p){
                    u8 pModeByte = 0u;
                    i32 pTypeIdx = -1;
                    if(!reader.readValue(pModeByte) || !reader.readValue(pTypeIdx))
                        return false;
                    tr.funcParams.push_back(FuncParamType{ static_cast<ParamPassingMode::Enum>(pModeByte), resolveTypePtr(pTypeIdx) });
                }
            }

            for(u32 i = 0u; i < exprCount; ++i){
                Expr& expr = *m_ownedExprs[i];
                u8 kindByte = 0u;
                u8 layoutByte = 0u;
                u16 opVal = 0u;
                b8 isPostfix = false;
                i32 lhsIdx = -1;
                i32 rhsIdx = -1;
                i32 targetTypeIdx = -1;
                u32 scopeCount = 0u;
                u32 argCount = 0u;
                if(!reader.readValue(kindByte)
                    || !reader.readValue(layoutByte)
                    || !reader.readValue(opVal)
                    || !reader.readBool(isPostfix)
                    || !reader.readStringRef(m_sourceText, expr.text)
                    || !reader.readValue(expr.span)
                    || !reader.readValue(lhsIdx)
                    || !reader.readValue(rhsIdx)
                    || !reader.readValue(targetTypeIdx)
                    || !reader.readValue(scopeCount)
                    || !reader.readValue(argCount)
                )
                    return false;
                if(scopeCount > 256u || argCount > 256u)
                    return false;
                expr.kind = static_cast<ExprKind::Enum>(kindByte);
                expr.layoutQuery = static_cast<LayoutQueryKind::Enum>(layoutByte);
                expr.op = static_cast<TokenType::Enum>(opVal);
                expr.isPostfix = isPostfix;
                expr.lhs = resolveExprPtr(lhsIdx);
                expr.rhs = resolveExprPtr(rhsIdx);
                expr.targetType = resolveTypePtr(targetTypeIdx);
                expr.scopeChain.reserve(scopeCount);
                for(u32 s = 0u; s < scopeCount; ++s){
                    MStringView seg;
                    if(!reader.readStringRef(m_sourceText, seg))
                        return false;
                    expr.scopeChain.push_back(seg);
                }
                expr.arguments.reserve(argCount);
                for(u32 a = 0u; a < argCount; ++a){
                    i32 argIdx = -1;
                    if(!reader.readValue(argIdx))
                        return false;
                    expr.arguments.push_back(resolveExprPtr(argIdx));
                }
            }

            u32 tplListCount = 0u;
            if(!reader.readValue(tplListCount) || tplListCount > 65536u)
                return false;
            m_ownedTemplateParamLists.reserve(tplListCount);
            for(u32 li = 0u; li < tplListCount; ++li){
                u32 paramCount = 0u;
                if(!reader.readValue(paramCount) || paramCount > 1024u)
                    return false;
                m_ownedTemplateParamLists.push_back(MakeGlobalUnique<MVector<TemplateParamDecl>>(m_arena, m_arena));
                MVector<TemplateParamDecl>& list = *m_ownedTemplateParamLists.back();
                list.reserve(paramCount);
                for(u32 pi = 0u; pi < paramCount; ++pi){
                    list.emplace_back(m_arena);
                    TemplateParamDecl& tp = list.back();
                    i32 constTypeIdx = -1;
                    u32 boundCount = 0u;
                    if(!reader.readStringRef(m_sourceText, tp.name)
                        || !reader.readValue(constTypeIdx)
                        || !reader.readValue(tp.span)
                        || !reader.readValue(boundCount)
                        || boundCount > 1024u
                    )
                        return false;
                    tp.constValueType = resolveTypePtr(constTypeIdx);
                    tp.interfaceBounds.reserve(boundCount);
                    for(u32 bi = 0u; bi < boundCount; ++bi){
                        i32 boundIdx = -1;
                        if(!reader.readValue(boundIdx))
                            return false;
                        tp.interfaceBounds.push_back(resolveTypePtr(boundIdx));
                    }
                }
            }
            return true;
        };

        if(!readTypeRefAndPopulate()){
            resetRegistryState();
            return false;
        }

        u32 objCount = 0u;
        if(!reader.readValue(objCount) || objCount > 65536u){
            resetRegistryState();
            return false;
        }
        m_objectTypes.reserve(objCount);
        for(u32 i = 0u; i < objCount; ++i){
            BuiltinObjectTypeInfo obj{};
            i32 tplListIdx = -1;
            if(!reader.readStringRef(m_sourceText, obj.adhdName)
                || !reader.readStringRef(m_sourceText, obj.cppExportName)
                || !reader.readStringRef(m_sourceText, obj.requiredHeader)
                || !reader.readValue(obj.byteSize)
                || !reader.readValue(obj.byteAlign)
                || !reader.readBool(obj.isArenaBacked)
                || !reader.readBool(obj.isSelfDefaulted)
                || !reader.readBool(obj.isNothrowDefaultConstructible)
                || !reader.readBool(obj.isSmallValue)
                || !reader.readBool(obj.isBorrowView)
                || !reader.readBool(obj.isBinarySerializable)
                || !reader.readBool(obj.emitsBraceFieldInit)
                || !reader.readBool(obj.isStringSwitch)
                || !reader.readBool(obj.isNonThreadSafeContainer)
                || !reader.readValue(obj.arenaCtorMode)
                || !reader.readBool(obj.isCopyMoveConstructible)
                || !reader.readBool(obj.isAssignable)
                || !reader.readBool(obj.isAbstract)
                || !reader.readBool(obj.isPolymorphicBase)
                || !reader.readBool(obj.isEmptyBase)
                || !reader.readValue(tplListIdx)
            ){
                resetRegistryState();
                return false;
            }
            if(tplListIdx >= 0 && static_cast<usize>(tplListIdx) < m_ownedTemplateParamLists.size()){
                const MVector<TemplateParamDecl>& list = *m_ownedTemplateParamLists[static_cast<usize>(tplListIdx)];
                obj.templateParams = Span<const TemplateParamDecl>(list.data(), list.size());
            }
            m_objectTypes.push_back(obj);
        }

        u32 enumCount = 0u;
        if(!reader.readValue(enumCount) || enumCount > 65536u){
            resetRegistryState();
            return false;
        }
        m_enums.reserve(enumCount);
        for(u32 i = 0u; i < enumCount; ++i){
            BuiltinEnumInfo en{};
            if(!reader.readStringRef(m_sourceText, en.adhdName)
                || !reader.readStringRef(m_sourceText, en.cppTypeName)
                || !reader.readStringRef(m_sourceText, en.cppScopeName)
                || !reader.readStringRef(m_sourceText, en.requiredHeader)
                || !reader.readValue(en.byteSize)
                || !reader.readValue(en.byteAlign)
                || !reader.readBool(en.isFlag)
            ){
                resetRegistryState();
                return false;
            }
            m_enums.push_back(en);
        }

        u32 enumEntryCount = 0u;
        if(!reader.readValue(enumEntryCount) || enumEntryCount > 262144u){
            resetRegistryState();
            return false;
        }
        m_enumEntries.reserve(enumEntryCount);
        for(u32 i = 0u; i < enumEntryCount; ++i){
            BuiltinEnumEntryInfo entry{};
            if(!reader.readStringRef(m_sourceText, entry.adhdEnumName) || !reader.readStringRef(m_sourceText, entry.entryName)){
                resetRegistryState();
                return false;
            }
            m_enumEntries.push_back(entry);
        }

        u32 fieldCount = 0u;
        if(!reader.readValue(fieldCount) || fieldCount > 262144u){
            resetRegistryState();
            return false;
        }
        m_fields.reserve(fieldCount);
        for(u32 i = 0u; i < fieldCount; ++i){
            BuiltinFieldInfo field{};
            i32 countExprIdx = -1;
            if(!reader.readStringRef(m_sourceText, field.receiverTypeName)
                || !reader.readStringRef(m_sourceText, field.fieldName)
                || !reader.readStringRef(m_sourceText, field.fieldTypeName)
                || !reader.readStringRef(m_sourceText, field.elemTypeName)
                || !reader.readValue(countExprIdx)
            ){
                resetRegistryState();
                return false;
            }
            field.countExpr = resolveExprPtr(countExprIdx);
            m_fields.push_back(field);
        }

        u32 rmCount = 0u;
        if(!reader.readValue(rmCount) || rmCount > 262144u){
            resetRegistryState();
            return false;
        }
        m_receiverMethods.reserve(rmCount);
        for(u32 i = 0u; i < rmCount; ++i){
            BuiltinReceiverMethodInfo rm{};
            u8 retRefModeByte = 0u;
            u8 retArgRefModeByte = 0u;
            if(!reader.readStringRef(m_sourceText, rm.receiverTypeName)
                || !reader.readStringRef(m_sourceText, rm.methodName)
                || !reader.readStringRef(m_sourceText, rm.returnTypeName)
                || !reader.readStringRef(m_sourceText, rm.returnTypeArgName)
                || !reader.readStringRef(m_sourceText, rm.returnNestedTypeArgName)
                || !reader.readStringRef(m_sourceText, rm.returnErrorTypeName)
                || !reader.readBool(rm.synthesizeTypeRef)
                || !reader.readBool(rm.isMutating)
                || !reader.readBool(rm.returnsReference)
                || !reader.readValue(retRefModeByte)
                || !reader.readValue(retArgRefModeByte)
                || !reader.readBool(rm.returnsFirstTypeArg)
                || !reader.readBool(rm.allowsCppUnwind)
                || !reader.readValue(rm.retainedArgMask)
            ){
                resetRegistryState();
                return false;
            }
            rm.returnRefMode = static_cast<ParamPassingMode::Enum>(retRefModeByte);
            rm.returnTypeArgRefMode = static_cast<ParamPassingMode::Enum>(retArgRefModeByte);
            m_receiverMethods.push_back(rm);
        }

        u32 sigCount = 0u;
        if(!reader.readValue(sigCount) || sigCount > 262144u){
            resetRegistryState();
            return false;
        }
        m_receiverSignatures.reserve(sigCount);
        for(u32 i = 0u; i < sigCount; ++i){
            BuiltinReceiverSignatureInfo sig{};
            if(!reader.readStringRef(m_sourceText, sig.receiverTypeName) || !reader.readStringRef(m_sourceText, sig.methodName)){
                resetRegistryState();
                return false;
            }
            for(BuiltinFunctionArgRule::Enum& r : sig.argRules){
                u16 rv = 0u;
                if(!reader.readValue(rv)){
                    resetRegistryState();
                    return false;
                }
                r = static_cast<BuiltinFunctionArgRule::Enum>(rv);
            }
            if(!reader.readValue(sig.arity)
                || !reader.readValue(sig.minArity)
                || sig.minArity > sig.arity
                || sig.arity > sig.argRules.size()
                || !reader.readValue(sig.retainedArgMask)
                || !reader.readValue(sig.cppConstReferenceMask)
                || !reader.readBool(sig.allowsCppUnwind)
            ){
                resetRegistryState();
                return false;
            }
            m_receiverSignatures.push_back(sig);
        }

        u32 ruleCount = 0u;
        if(!reader.readValue(ruleCount) || ruleCount > 65536u){
            resetRegistryState();
            return false;
        }
        m_argRules.reserve(ruleCount);
        for(u32 i = 0u; i < ruleCount; ++i){
            BuiltinFunctionArgRuleInfo r{};
            u16 rv = 0u;
            if(!reader.readValue(rv)
                || !reader.readStringRef(m_sourceText, r.expectedParamType)
                || !reader.readStringRef(m_sourceText, r.requiredExactType)
                || !reader.readStringRef(m_sourceText, r.errorMessage)
                || !reader.readBool(r.isMut)
                || !reader.readBool(r.requiresStringLike)
                || !reader.readBool(r.requiresIntegerScalar)
            ){
                resetRegistryState();
                return false;
            }
            r.rule = static_cast<BuiltinFunctionArgRule::Enum>(rv);
            m_argRules.push_back(r);
        }

        u32 visitorCount = 0u;
        if(!reader.readValue(visitorCount) || visitorCount > 65536u){
            resetRegistryState();
            return false;
        }
        m_visitorRules.reserve(visitorCount);
        for(u32 i = 0u; i < visitorCount; ++i){
            BuiltinVisitorRuleInfo vr{};
            u16 rv = 0u;
            u8 paramCount = 0u;
            if(!reader.readValue(rv)
                || !reader.readValue(paramCount)
                || paramCount > BuiltinVisitorRuleInfo::s_MaxParams
            ){
                resetRegistryState();
                return false;
            }
            vr.rule = static_cast<BuiltinFunctionArgRule::Enum>(rv);
            vr.paramCount = paramCount;
            for(u8 p = 0u; p < paramCount; ++p){
                if(!reader.readStringRef(m_sourceText, vr.paramTypes[p])
                    || !reader.readBool(vr.paramMutable[p])
                ){
                    resetRegistryState();
                    return false;
                }
            }
            m_visitorRules.push_back(vr);
        }

        u32 fnCount = 0u;
        if(!reader.readValue(fnCount) || fnCount > 65536u){
            resetRegistryState();
            return false;
        }
        m_functions.reserve(fnCount);
        for(u32 i = 0u; i < fnCount; ++i){
            BuiltinFunctionInfo fn{};
            u64 minArity = 0u;
            u64 arity = 0u;
            u8 retRuleByte = 0u;
            if(!reader.readStringRef(m_sourceText, fn.adhdName)
                || !reader.readStringRef(m_sourceText, fn.cppExportName)
                || !reader.readStringRef(m_sourceText, fn.returnTypeName)
                || !reader.readStringRef(m_sourceText, fn.returnTypeArgName)
                || !reader.readStringRef(m_sourceText, fn.returnNestedTypeArgName)
                || !reader.readStringRef(m_sourceText, fn.returnErrorTypeName)
                || !reader.readStringRef(m_sourceText, fn.requiredHeader)
                || !reader.readValue(minArity)
                || !reader.readValue(arity)
                || !reader.readValue(retRuleByte)
                || !reader.readBool(fn.prependsScratchArena)
                || !reader.readBool(fn.isVariadic)
                || !reader.readBool(fn.requiresExplicitTypeArg)
                || !reader.readBool(fn.returnsBorrowedView)
                || !reader.readBool(fn.returnsReference)
                || !reader.readBool(fn.allowsCppUnwind)
                || !reader.readBool(fn.isResolvedExtern)
            ){
                resetRegistryState();
                return false;
            }
            fn.minArity = static_cast<usize>(minArity);
            fn.arity = static_cast<usize>(arity);
            fn.returnRule = static_cast<BuiltinFunctionReturnRule::Enum>(retRuleByte);
            for(BuiltinFunctionArgRule::Enum& r : fn.argRules){
                u16 rv = 0u;
                if(!reader.readValue(rv)){
                    resetRegistryState();
                    return false;
                }
                r = static_cast<BuiltinFunctionArgRule::Enum>(rv);
            }
            if(!reader.readValue(fn.retainedArgMask)
                || !reader.readValue(fn.explicitTypeParamMask)
                || !reader.readValue(fn.byteViewArgMask)
                || !reader.readValue(fn.platformLiteralArgMask)
            ){
                resetRegistryState();
                return false;
            }
            m_functions.push_back(fn);
        }

        u32 gcCount = 0u;
        if(!reader.readValue(gcCount) || gcCount > 65536u){
            resetRegistryState();
            return false;
        }
        m_globalConstants.reserve(gcCount);
        for(u32 i = 0u; i < gcCount; ++i){
            BuiltinGlobalConstantInfo gc{};
            if(!reader.readStringRef(m_sourceText, gc.adhdName)
                || !reader.readStringRef(m_sourceText, gc.cppExportName)
                || !reader.readStringRef(m_sourceText, gc.adhdTypeName)
                || !reader.readStringRef(m_sourceText, gc.requiredHeader)
            ){
                resetRegistryState();
                return false;
            }
            m_globalConstants.push_back(gc);
        }

        u32 regCount = 0u;
        if(!reader.readValue(regCount) || regCount > 65536u){
            resetRegistryState();
            return false;
        }
        m_registrations.reserve(regCount);
        for(u32 i = 0u; i < regCount; ++i){
            RegistrationBinding reg{};
            u64 paramCount = 0u;
            if(!reader.readStringRef(m_sourceText, reg.name)
                || !reader.readStringRef(m_sourceText, reg.cppName)
                || !reader.readStringRef(m_sourceText, reg.header)
                || !reader.readValue(paramCount)
            ){
                resetRegistryState();
                return false;
            }
            reg.parameterCount = static_cast<usize>(paramCount);
            m_registrations.push_back(reg);
        }

        u32 polyMethodCount = 0u;
        if(!reader.readValue(polyMethodCount) || polyMethodCount > 65536u){
            resetRegistryState();
            return false;
        }
        m_polymorphicMethods.reserve(polyMethodCount);
        for(u32 i = 0u; i < polyMethodCount; ++i){
            m_polymorphicMethods.push_back(MakeGlobalUnique<MethodDecl>(m_arena, m_arena));
            MethodDecl* const method = m_polymorphicMethods.back().get();
            i32 returnTypeIdx = -1;
            u32 paramCount = 0u;
            if(!reader.readStringRef(m_sourceText, method->name)
                || !reader.readBool(method->isConst)
                || !reader.readBool(method->isVariadic)
                || !reader.readBool(method->allowsCppUnwind)
                || !reader.readValue(returnTypeIdx)
                || !reader.readValue(paramCount)
                || paramCount > 1024u
            ){
                resetRegistryState();
                return false;
            }
            method->returnType = resolveTypePtr(returnTypeIdx);
            method->params.reserve(paramCount);
            for(u32 pi = 0u; pi < paramCount; ++pi){
                ParamDecl param{};
                u8 modeByte = 0u;
                i32 paramTypeIdx = -1;
                if(!reader.readValue(modeByte)
                    || !reader.readStringRef(m_sourceText, param.name)
                    || !reader.readValue(paramTypeIdx)
                    || !reader.readBool(param.cppConstReference)
                ){
                    resetRegistryState();
                    return false;
                }
                param.mode = static_cast<ParamPassingMode::Enum>(modeByte);
                param.type = resolveTypePtr(paramTypeIdx);
                method->params.push_back(Move(param));
            }
        }

        u32 polyDeclCount = 0u;
        if(!reader.readValue(polyDeclCount) || polyDeclCount > 65536u){
            resetRegistryState();
            return false;
        }
        m_polymorphicDecls.reserve(polyDeclCount);
        for(u32 i = 0u; i < polyDeclCount; ++i){
            m_polymorphicDecls.push_back(MakeGlobalUnique<ClassDecl>(m_arena, m_arena));
            ClassDecl* const cls = m_polymorphicDecls.back().get();
            u32 methodCount = 0u;
            u32 baseCtorCount = 0u;
            if(!reader.readStringRef(m_sourceText, cls->name)
                || !reader.readBool(cls->isExtern)
                || !reader.readBool(cls->isPolymorphicBase)
                || !reader.readValue(methodCount)
                || methodCount > 65536u
                || !reader.readValue(baseCtorCount)
                || baseCtorCount > 4096u
            ){
                resetRegistryState();
                return false;
            }
            cls->methods.reserve(methodCount);
            for(u32 mi = 0u; mi < methodCount; ++mi){
                u32 methodIdx = 0u;
                if(!reader.readValue(methodIdx) || methodIdx >= m_polymorphicMethods.size()){
                    resetRegistryState();
                    return false;
                }
                cls->methods.push_back(m_polymorphicMethods[methodIdx].get());
            }
            cls->externBaseConstructors.reserve(baseCtorCount);
            for(u32 bi = 0u; bi < baseCtorCount; ++bi){
                ClassDecl::ExternBaseCtorInfo bc(m_arena);
                u32 bcParamCount = 0u;
                if(!reader.readValue(bc.minArgs)
                    || !reader.readBool(bc.isNothrow)
                    || !reader.readValue(bcParamCount)
                    || bcParamCount > 1024u
                ){
                    resetRegistryState();
                    return false;
                }
                bc.params.reserve(bcParamCount);
                for(u32 pi = 0u; pi < bcParamCount; ++pi){
                    ClassDecl::ExternBaseCtorParam bp{};
                    if(!reader.readStringRef(m_sourceText, bp.canonicalType)
                        || !reader.readBool(bp.isConst)
                        || !reader.readBool(bp.isReference)
                    ){
                        resetRegistryState();
                        return false;
                    }
                    bc.params.push_back(bp);
                }
                cls->externBaseConstructors.push_back(Move(bc));
            }
        }

        u32 slangStructCount = 0u;
        if(!reader.readValue(slangStructCount) || slangStructCount > 65536u){
            resetRegistryState();
            return false;
        }
        m_slangStructs.reserve(slangStructCount);
        for(u32 i = 0u; i < slangStructCount; ++i){
            BuiltinSlangStructRecord rec(m_arena);
            u64 totalSize64 = 0u;
            u64 totalAlign64 = 0u;
            u32 fieldCount = 0u;
            if(!reader.readStringRef(m_sourceText, rec.name)
                || !reader.readStringRef(m_sourceText, rec.cppExportName)
                || !reader.readStringRef(m_sourceText, rec.cppNamespace)
                || !reader.readStringRef(m_sourceText, rec.requiredHeader)
                || !reader.readValue(totalSize64)
                || !reader.readValue(totalAlign64)
                || !reader.readBool(rec.hasExplicitLayout)
                || !reader.readBool(rec.isSmallValue)
                || !reader.readBool(rec.isCopyConstructible)
                || !reader.readBool(rec.isCopyAssignable)
                || !reader.readBool(rec.isMoveConstructible)
                || !reader.readBool(rec.isMoveAssignable)
                || !reader.readBool(rec.isSelfDefaulted)
                || !reader.readBool(rec.isNothrowDefaultConstructible)
                || !reader.readBool(rec.isBinarySerializable)
                || !reader.readBool(rec.emitsBraceFieldInit)
                || !reader.readBool(rec.isEqualitySwitch)
                || !reader.readValue(fieldCount)
                || fieldCount > 4096u
            ){
                resetRegistryState();
                return false;
            }
            rec.totalSize = static_cast<usize>(totalSize64);
            rec.totalAlign = static_cast<usize>(totalAlign64);
            rec.fields.reserve(fieldCount);
            for(u32 fi = 0u; fi < fieldCount; ++fi){
                BuiltinSlangStructField f{};
                i32 fieldTypeIdx = -1;
                if(!reader.readStringRef(m_sourceText, f.name)
                    || !reader.readValue(fieldTypeIdx)
                    || !reader.readBool(f.isConst)
                ){
                    resetRegistryState();
                    return false;
                }
                f.type = resolveTypePtr(fieldTypeIdx);
                if(fieldTypeIdx >= 0 && !f.type){
                    resetRegistryState();
                    return false;
                }
                rec.fields.push_back(f);
            }
            m_slangStructs.push_back(Move(rec));
        }

        if(!reader.atEnd()){
            resetRegistryState();
            return false;
        }

        rebuildLookupIndices();
        return true;
    }

    void saveBinaryCache(const WatchedPreludeList& watchedList, MetaArena& scratchArena)const{
        if(watchedList.files.size() < 2u || !m_loadError.empty())
            return;

        PreludeBinaryWriter writer(scratchArena);

        MVector<const TypeRef*> flatTypeRefs(scratchArena);
        HashMap<const TypeRef*, i32, MetaArena> typeRefIndices(scratchArena);
        MVector<const Expr*> flatExprs(scratchArena);
        HashMap<const Expr*, i32, MetaArena> exprIndices(scratchArena);
        const auto registerExprAndType = [&](const auto& self, const TypeRef* const tr, const Expr* const expr) -> void{
            if(tr && typeRefIndices.find(tr) == typeRefIndices.end()){
                const i32 idx = static_cast<i32>(flatTypeRefs.size());
                flatTypeRefs.push_back(tr);
                typeRefIndices.emplace(tr, idx);
                for(const TypeArg& arg : tr->templateArgs){
                    self(self, arg.type, nullptr);
                    self(self, nullptr, arg.constantExpr);
                }
                self(self, tr->funcReturnType, nullptr);
                for(const FuncParamType& fp : tr->funcParams)
                    self(self, fp.type, nullptr);
            }
            if(expr && exprIndices.find(expr) == exprIndices.end()){
                const i32 idx = static_cast<i32>(flatExprs.size());
                flatExprs.push_back(expr);
                exprIndices.emplace(expr, idx);
                self(self, nullptr, expr->lhs);
                self(self, nullptr, expr->rhs);
                self(self, expr->targetType, nullptr);
                for(const Expr* const arg : expr->arguments)
                    self(self, nullptr, arg);
            }
        };
        const auto registerTypeRef = [&](const TypeRef* const tr) -> void{
            registerExprAndType(registerExprAndType, tr, nullptr);
        };
        const auto registerExpr = [&](const Expr* const expr) -> void{
            registerExprAndType(registerExprAndType, nullptr, expr);
        };

        for(const auto& tpListPtr : m_ownedTemplateParamLists){
            for(const TemplateParamDecl& tp : *tpListPtr){
                registerTypeRef(tp.constValueType);
                for(const TypeRef* const bound : tp.interfaceBounds)
                    registerTypeRef(bound);
            }
        }
        for(const auto& methodPtr : m_polymorphicMethods){
            if(!methodPtr)
                continue;
            registerTypeRef(methodPtr->returnType);
            for(const ParamDecl& p : methodPtr->params)
                registerTypeRef(p.type);
        }
        for(const BuiltinFieldInfo& f : m_fields)
            registerExpr(f.countExpr);
        for(const BuiltinSlangStructRecord& rec : m_slangStructs){
            for(const BuiltinSlangStructField& f : rec.fields)
                registerTypeRef(f.type);
        }

        HashMap<const TemplateParamDecl*, i32, MetaArena> tplListByFirstPtr(scratchArena);
        for(usize li = 0u; li < m_ownedTemplateParamLists.size(); ++li){
            const MVector<TemplateParamDecl>& list = *m_ownedTemplateParamLists[li];
            if(!list.empty())
                tplListByFirstPtr.emplace(list.data(), static_cast<i32>(li));
        }

        writer.writeValue(static_cast<u32>(flatTypeRefs.size()));
        writer.writeValue(static_cast<u32>(flatExprs.size()));
        for(const TypeRef* const tr : flatTypeRefs){
            writer.writeString(tr->name);
            writer.writeValue(static_cast<u8>(tr->refMode));
            writer.writeValue(static_cast<u64>(tr->funcCaptureBytes));
            writer.writeValue(tr->span);
            writer.writeBool(tr->isFuncType);
            writer.writeBool(tr->isAuto);
            writer.writeValue(static_cast<u32>(tr->templateArgs.size()));
            const i32 retIdx = tr->funcReturnType ? typeRefIndices.find(tr->funcReturnType)->second : -1;
            writer.writeValue(retIdx);
            writer.writeValue(static_cast<u32>(tr->funcParams.size()));
            for(const TypeArg& arg : tr->templateArgs){
                const i32 argIdx = arg.type ? typeRefIndices.find(arg.type)->second : -1;
                const i32 constExprIdx = arg.constantExpr ? exprIndices.find(arg.constantExpr)->second : -1;
                writer.writeValue(argIdx);
                writer.writeValue(constExprIdx);
            }
            for(const FuncParamType& fp : tr->funcParams){
                writer.writeValue(static_cast<u8>(fp.mode));
                const i32 ptIdx = fp.type ? typeRefIndices.find(fp.type)->second : -1;
                writer.writeValue(ptIdx);
            }
        }
        for(const Expr* const expr : flatExprs){
            writer.writeValue(static_cast<u8>(expr->kind));
            writer.writeValue(static_cast<u8>(expr->layoutQuery));
            writer.writeValue(static_cast<u16>(expr->op));
            writer.writeBool(expr->isPostfix);
            writer.writeString(expr->text);
            writer.writeValue(expr->span);
            const i32 lhsIdx = expr->lhs ? exprIndices.find(expr->lhs)->second : -1;
            const i32 rhsIdx = expr->rhs ? exprIndices.find(expr->rhs)->second : -1;
            const i32 targetTypeIdx = expr->targetType ? typeRefIndices.find(expr->targetType)->second : -1;
            writer.writeValue(lhsIdx);
            writer.writeValue(rhsIdx);
            writer.writeValue(targetTypeIdx);
            writer.writeValue(static_cast<u32>(expr->scopeChain.size()));
            writer.writeValue(static_cast<u32>(expr->arguments.size()));
            for(const MStringView seg : expr->scopeChain)
                writer.writeString(seg);
            for(const Expr* const arg : expr->arguments){
                const i32 argIdx = arg ? exprIndices.find(arg)->second : -1;
                writer.writeValue(argIdx);
            }
        }

        writer.writeValue(static_cast<u32>(m_ownedTemplateParamLists.size()));
        for(const auto& tpListPtr : m_ownedTemplateParamLists){
            const MVector<TemplateParamDecl>& list = *tpListPtr;
            writer.writeValue(static_cast<u32>(list.size()));
            for(const TemplateParamDecl& tp : list){
                writer.writeString(tp.name);
                const i32 cvIdx = tp.constValueType ? typeRefIndices.find(tp.constValueType)->second : -1;
                writer.writeValue(cvIdx);
                writer.writeValue(tp.span);
                writer.writeValue(static_cast<u32>(tp.interfaceBounds.size()));
                for(const TypeRef* const bound : tp.interfaceBounds){
                    const i32 bIdx = bound ? typeRefIndices.find(bound)->second : -1;
                    writer.writeValue(bIdx);
                }
            }
        }

        writer.writeValue(static_cast<u32>(m_objectTypes.size()));
        for(const BuiltinObjectTypeInfo& obj : m_objectTypes){
            writer.writeString(obj.adhdName);
            writer.writeString(obj.cppExportName);
            writer.writeString(obj.requiredHeader);
            writer.writeValue(obj.byteSize);
            writer.writeValue(obj.byteAlign);
            writer.writeBool(obj.isArenaBacked);
            writer.writeBool(obj.isSelfDefaulted);
            writer.writeBool(obj.isNothrowDefaultConstructible);
            writer.writeBool(obj.isSmallValue);
            writer.writeBool(obj.isBorrowView);
            writer.writeBool(obj.isBinarySerializable);
            writer.writeBool(obj.emitsBraceFieldInit);
            writer.writeBool(obj.isStringSwitch);
            writer.writeBool(obj.isNonThreadSafeContainer);
            writer.writeValue(obj.arenaCtorMode);
            writer.writeBool(obj.isCopyMoveConstructible);
            writer.writeBool(obj.isAssignable);
            writer.writeBool(obj.isAbstract);
            writer.writeBool(obj.isPolymorphicBase);
            writer.writeBool(obj.isEmptyBase);
            i32 tplListIdx = -1;
            if(!obj.templateParams.empty()){
                const auto it = tplListByFirstPtr.find(obj.templateParams.data());
                if(it != tplListByFirstPtr.end())
                    tplListIdx = it->second;
            }
            writer.writeValue(tplListIdx);
        }

        writer.writeValue(static_cast<u32>(m_enums.size()));
        for(const BuiltinEnumInfo& en : m_enums){
            writer.writeString(en.adhdName);
            writer.writeString(en.cppTypeName);
            writer.writeString(en.cppScopeName);
            writer.writeString(en.requiredHeader);
            writer.writeValue(en.byteSize);
            writer.writeValue(en.byteAlign);
            writer.writeBool(en.isFlag);
        }

        writer.writeValue(static_cast<u32>(m_enumEntries.size()));
        for(const BuiltinEnumEntryInfo& entry : m_enumEntries){
            writer.writeString(entry.adhdEnumName);
            writer.writeString(entry.entryName);
        }

        writer.writeValue(static_cast<u32>(m_fields.size()));
        for(const BuiltinFieldInfo& f : m_fields){
            writer.writeString(f.receiverTypeName);
            writer.writeString(f.fieldName);
            writer.writeString(f.fieldTypeName);
            writer.writeString(f.elemTypeName);
            const i32 countExprIdx = f.countExpr ? exprIndices.find(f.countExpr)->second : -1;
            writer.writeValue(countExprIdx);
        }

        writer.writeValue(static_cast<u32>(m_receiverMethods.size()));
        for(const BuiltinReceiverMethodInfo& rm : m_receiverMethods){
            writer.writeString(rm.receiverTypeName);
            writer.writeString(rm.methodName);
            writer.writeString(rm.returnTypeName);
            writer.writeString(rm.returnTypeArgName);
            writer.writeString(rm.returnNestedTypeArgName);
            writer.writeString(rm.returnErrorTypeName);
            writer.writeBool(rm.synthesizeTypeRef);
            writer.writeBool(rm.isMutating);
            writer.writeBool(rm.returnsReference);
            writer.writeValue(static_cast<u8>(rm.returnRefMode));
            writer.writeValue(static_cast<u8>(rm.returnTypeArgRefMode));
            writer.writeBool(rm.returnsFirstTypeArg);
            writer.writeBool(rm.allowsCppUnwind);
            writer.writeValue(rm.retainedArgMask);
        }

        writer.writeValue(static_cast<u32>(m_receiverSignatures.size()));
        for(const BuiltinReceiverSignatureInfo& sig : m_receiverSignatures){
            writer.writeString(sig.receiverTypeName);
            writer.writeString(sig.methodName);
            for(const BuiltinFunctionArgRule::Enum r : sig.argRules)
                writer.writeValue(static_cast<u16>(r));
            writer.writeValue(sig.arity);
            writer.writeValue(sig.minArity);
            writer.writeValue(sig.retainedArgMask);
            writer.writeValue(sig.cppConstReferenceMask);
            writer.writeBool(sig.allowsCppUnwind);
        }

        writer.writeValue(static_cast<u32>(m_argRules.size()));
        for(const BuiltinFunctionArgRuleInfo& r : m_argRules){
            writer.writeValue(static_cast<u16>(r.rule));
            writer.writeString(r.expectedParamType);
            writer.writeString(r.requiredExactType);
            writer.writeString(r.errorMessage);
            writer.writeBool(r.isMut);
            writer.writeBool(r.requiresStringLike);
            writer.writeBool(r.requiresIntegerScalar);
        }

        writer.writeValue(static_cast<u32>(m_visitorRules.size()));
        for(const BuiltinVisitorRuleInfo& vr : m_visitorRules){
            writer.writeValue(static_cast<u16>(vr.rule));
            writer.writeValue(vr.paramCount);
            for(u8 p = 0u; p < vr.paramCount; ++p){
                writer.writeString(vr.paramTypes[p]);
                writer.writeBool(vr.paramMutable[p]);
            }
        }

        writer.writeValue(static_cast<u32>(m_functions.size()));
        for(const BuiltinFunctionInfo& fn : m_functions){
            writer.writeString(fn.adhdName);
            writer.writeString(fn.cppExportName);
            writer.writeString(fn.returnTypeName);
            writer.writeString(fn.returnTypeArgName);
            writer.writeString(fn.returnNestedTypeArgName);
            writer.writeString(fn.returnErrorTypeName);
            writer.writeString(fn.requiredHeader);
            writer.writeValue(static_cast<u64>(fn.minArity));
            writer.writeValue(static_cast<u64>(fn.arity));
            writer.writeValue(static_cast<u8>(fn.returnRule));
            writer.writeBool(fn.prependsScratchArena);
            writer.writeBool(fn.isVariadic);
            writer.writeBool(fn.requiresExplicitTypeArg);
            writer.writeBool(fn.returnsBorrowedView);
            writer.writeBool(fn.returnsReference);
            writer.writeBool(fn.allowsCppUnwind);
            writer.writeBool(fn.isResolvedExtern);
            for(const BuiltinFunctionArgRule::Enum r : fn.argRules)
                writer.writeValue(static_cast<u16>(r));
            writer.writeValue(fn.retainedArgMask);
            writer.writeValue(fn.explicitTypeParamMask);
            writer.writeValue(fn.byteViewArgMask);
            writer.writeValue(fn.platformLiteralArgMask);
        }

        writer.writeValue(static_cast<u32>(m_globalConstants.size()));
        for(const BuiltinGlobalConstantInfo& gc : m_globalConstants){
            writer.writeString(gc.adhdName);
            writer.writeString(gc.cppExportName);
            writer.writeString(gc.adhdTypeName);
            writer.writeString(gc.requiredHeader);
        }

        writer.writeValue(static_cast<u32>(m_registrations.size()));
        for(const RegistrationBinding& reg : m_registrations){
            writer.writeString(reg.name);
            writer.writeString(reg.cppName);
            writer.writeString(reg.header);
            writer.writeValue(static_cast<u64>(reg.parameterCount));
        }

        HashMap<const MethodDecl*, u32, MetaArena> polyMethodToIndex(scratchArena);
        writer.writeValue(static_cast<u32>(m_polymorphicMethods.size()));
        for(usize mi = 0u; mi < m_polymorphicMethods.size(); ++mi){
            const MethodDecl* const method = m_polymorphicMethods[mi].get();
            if(method)
                polyMethodToIndex.emplace(method, static_cast<u32>(mi));
            writer.writeString(method ? method->name : MStringView{});
            writer.writeBool(method ? method->isConst : false);
            writer.writeBool(method ? method->isVariadic : false);
            writer.writeBool(method ? method->allowsCppUnwind : false);
            const i32 retTypeIdx = (method && method->returnType) ? typeRefIndices.find(method->returnType)->second : -1;
            writer.writeValue(retTypeIdx);
            const u32 paramCount = method ? static_cast<u32>(method->params.size()) : 0u;
            writer.writeValue(paramCount);
            if(method){
                for(const ParamDecl& param : method->params){
                    writer.writeValue(static_cast<u8>(param.mode));
                    writer.writeString(param.name);
                    const i32 pTypeIdx = param.type ? typeRefIndices.find(param.type)->second : -1;
                    writer.writeValue(pTypeIdx);
                    writer.writeBool(param.cppConstReference);
                }
            }
        }

        writer.writeValue(static_cast<u32>(m_polymorphicDecls.size()));
        for(const auto& clsPtr : m_polymorphicDecls){
            const ClassDecl* const cls = clsPtr.get();
            writer.writeString(cls ? cls->name : MStringView{});
            writer.writeBool(cls ? cls->isExtern : false);
            writer.writeBool(cls ? cls->isPolymorphicBase : false);
            const u32 methodCount = cls ? static_cast<u32>(cls->methods.size()) : 0u;
            writer.writeValue(methodCount);
            const u32 baseCtorCount = cls ? static_cast<u32>(cls->externBaseConstructors.size()) : 0u;
            writer.writeValue(baseCtorCount);
            if(cls){
                for(const MethodDecl* const m : cls->methods){
                    const auto it = polyMethodToIndex.find(m);
                    writer.writeValue(it != polyMethodToIndex.end() ? it->second : 0u);
                }
                for(const ClassDecl::ExternBaseCtorInfo& bc : cls->externBaseConstructors){
                    writer.writeValue(bc.minArgs);
                    writer.writeBool(bc.isNothrow);
                    writer.writeValue(static_cast<u32>(bc.params.size()));
                    for(const ClassDecl::ExternBaseCtorParam& bp : bc.params){
                        writer.writeString(bp.canonicalType);
                        writer.writeBool(bp.isConst);
                        writer.writeBool(bp.isReference);
                    }
                }
            }
        }

        writer.writeValue(static_cast<u32>(m_slangStructs.size()));
        for(const BuiltinSlangStructRecord& rec : m_slangStructs){
            writer.writeString(rec.name);
            writer.writeString(rec.cppExportName);
            writer.writeString(rec.cppNamespace);
            writer.writeString(rec.requiredHeader);
            writer.writeValue(static_cast<u64>(rec.totalSize));
            writer.writeValue(static_cast<u64>(rec.totalAlign));
            writer.writeBool(rec.hasExplicitLayout);
            writer.writeBool(rec.isSmallValue);
            writer.writeBool(rec.isCopyConstructible);
            writer.writeBool(rec.isCopyAssignable);
            writer.writeBool(rec.isMoveConstructible);
            writer.writeBool(rec.isMoveAssignable);
            writer.writeBool(rec.isSelfDefaulted);
            writer.writeBool(rec.isNothrowDefaultConstructible);
            writer.writeBool(rec.isBinarySerializable);
            writer.writeBool(rec.emitsBraceFieldInit);
            writer.writeBool(rec.isEqualitySwitch);
            writer.writeValue(static_cast<u32>(rec.fields.size()));
            for(const BuiltinSlangStructField& f : rec.fields){
                writer.writeString(f.name);
                const i32 fieldTypeIdx = f.type ? typeRefIndices.find(f.type)->second : -1;
                writer.writeValue(fieldTypeIdx);
                writer.writeBool(f.isConst);
            }
        }

        PreludeBinaryWriter headerWriter(scratchArena);
        headerWriter.writeValue(s_BinaryCacheMagic);
        headerWriter.writeValue(s_BinaryCacheVersion);
        headerWriter.writeValue(ComputeBinaryCacheSchemaSignature());
        headerWriter.writeValue(static_cast<u32>(watchedList.files.size()));
        for(const WatchedPreludeFile& wf : watchedList.files){
            headerWriter.writeRawString(MStringView(wf.relativePath.data(), wf.relativePath.size()));
            headerWriter.writeValue(wf.fileSize);
            headerWriter.writeValue(wf.mtimeLow);
            headerWriter.writeValue(wf.mtimeHigh);
            headerWriter.writeBool(wf.fromProjectRoot);
            headerWriter.writeBool(!wf.siblingHeader.empty());
        }
        const MString& blob = writer.stringBlob();
        headerWriter.writeValue(static_cast<u32>(blob.size()));

        const Vector<u8, MetaArena>& headerBytes = headerWriter.payloadBytes();
        const Vector<u8, MetaArena>& payloadBytes = writer.payloadBytes();
        Vector<u8, MetaArena> fullImage(scratchArena);
        fullImage.reserve(headerBytes.size() + blob.size() + payloadBytes.size());
        fullImage.insert(fullImage.end(), headerBytes.begin(), headerBytes.end());
        if(!blob.empty()){
            const u8* blobBytes = reinterpret_cast<const u8*>(blob.data());
            fullImage.insert(fullImage.end(), blobBytes, blobBytes + blob.size());
        }
        fullImage.insert(fullImage.end(), payloadBytes.begin(), payloadBytes.end());

        const ::Path<MetaArena> cachePath = ResolvePreludeCachePath(scratchArena);
        CacheDetail::WriteBinaryFileAtomic(scratchArena, cachePath, fullImage);
    }

    void load(){
        MetaArena parseArena(MetascriptArenaScope::s_ParserScratch);
        if(tryLoadBinaryCache(parseArena))
            return;

        Alloc::ScratchArena scratchArena(MetascriptArenaScope::s_ParserScratch);
        WatchedPreludeList watchedList(parseArena);

        MString rawGlobalSource(parseArena);
        const b8 loadedGlobal = tryReadProjectFile(ContractSemantics::s_GlobalExternPreludePath, parseArena, rawGlobalSource, &watchedList);
        MString rawCoreSource(parseArena);
        const b8 loadedCore = tryReadProjectFile(ContractSemantics::s_CoreExternPreludePath, parseArena, rawCoreSource, &watchedList);
        if(!loadedGlobal || rawGlobalSource.empty() || !loadedCore || rawCoreSource.empty()){
            const MStringView source = (!loadedGlobal || rawGlobalSource.empty()) ? ContractSemantics::s_GlobalExternPreludePath : ContractSemantics::s_CoreExternPreludePath;
            recordLoadError(source, {}, "file is missing or empty");
            return;
        }

        MString rawPreludeSource(parseArena);
        rawPreludeSource.reserve(rawGlobalSource.size() + 2u + rawCoreSource.size());
        rawPreludeSource.append(rawGlobalSource.data(), rawGlobalSource.size());
        rawPreludeSource.append("\r\n", 2u);
        rawPreludeSource.append(rawCoreSource.data(), rawCoreSource.size());

        MVector<ParseError> errors(parseArena);
        PreludeIncludeResolver includeResolver(*this, &watchedList);
        Preprocessor preprocessor(parseArena, scratchArena, errors, &includeResolver, false);
        m_sourceText.clear();
        const b8 preprocessed = preprocessor.process(MStringView(rawPreludeSource.data(), rawPreludeSource.size()), m_sourceText);
        if(!preprocessed || !errors.empty() || m_sourceText.empty()){
            recordLoadError({}, errors, "preprocessing yielded no declarations");
            return;
        }

        const MStringView activeSource(m_sourceText.data(), m_sourceText.size());
        TranslationUnit parseUnit(parseArena);
        ParserCursor cursor(parseArena, scratchArena, errors, activeSource);
        DeclParser declParser(cursor, activeSource, &preprocessor);
        const b8 parsed = declParser.parseTranslationUnit(parseUnit, &includeResolver);
        if(!parsed || !errors.empty()){
            const MStringView token = cursor.current().text;
            MStringView source;
            if(!token.empty() && token.data() >= activeSource.data() && token.data() < activeSource.data() + activeSource.size())
                source = preprocessor.includedFileAtOffset(static_cast<usize>(token.data() - activeSource.data()));
            recordLoadError(source, errors, "unable to parse declarations");
            return;
        }

        {
            MVector<MString> extraHeaders(parseArena);
            MStringMap<u8> seenExtraHeaders(parseArena);
            const auto addExtraHeader = [&](const MStringView raw){
                if(!raw.empty())
                    CacheDetail::AddExistingUnique(extraHeaders, seenExtraHeaders, MString(raw.data(), raw.size(), parseArena));
            };
            addExtraHeader(MStringView("global/global.h"));
            addExtraHeader(MStringView("core/global.h"));
            for(const WatchedPreludeFile& wf : watchedList.files)
                addExtraHeader(MStringView(wf.siblingHeader.data(), wf.siblingHeader.size()));

            MVector<MString> includedCppHeaders(parseArena);
            CppExternTraitResolveOptions traitOpts;
            traitOpts.extraHeaders = Span<const MString>(extraHeaders.data(), extraHeaders.size());
            traitOpts.enableAutoProjectIncludes = true;
            traitOpts.useDiskCache = false;
            traitOpts.outProjectIncludedFiles = &includedCppHeaders;
            CppExternTraitResolver::ResolveTranslationUnitTraits(traitOpts, parseArena, parseUnit);

            MString projectRootNorm(parseArena);
#if defined(NWB_PROJECT_SOURCE_DIR)
            projectRootNorm = CacheDetail::NormalizeSlashes(parseArena, MStringView(NWB_PROJECT_SOURCE_DIR));
            while(projectRootNorm.size() > 1u && projectRootNorm.back() == '/')
                projectRootNorm.pop_back();
#endif
            MStringMap<u8> seenWatched(parseArena);
            for(const WatchedPreludeFile& wf : watchedList.files)
                seenWatched.emplace(wf.relativePath, 1u);

            for(const MString& absCppPath : includedCppHeaders){
                MStringView relView(absCppPath.data(), absCppPath.size());
                b8 fromRoot = false;
                if(!projectRootNorm.empty() && relView.size() > projectRootNorm.size() + 1u
                    && relView.starts_with(MStringView(projectRootNorm.data(), projectRootNorm.size()))
                    && relView[projectRootNorm.size()] == '/'
                ){
                    relView = relView.substr(projectRootNorm.size() + 1u);
                    fromRoot = true;
                }
                if(seenWatched.find(relView) != seenWatched.end())
                    continue;
                ::Path<MetaArena> diskPath(parseArena);
                if(!BuildProjectCandidatePath(relView, fromRoot, parseArena, diskPath))
                    continue;
                const Expected<DiskFileStamp> stamp = QueryDiskFileStamp(diskPath);
                if(!stamp)
                    continue;
                MString storedRel(relView.data(), relView.size(), parseArena);
                seenWatched.emplace(storedRel, 1u);
                WatchedPreludeFile wf(parseArena);
                wf.relativePath = Move(storedRel);
                wf.fileSize = stamp->sizeBytes;
                wf.mtimeLow = stamp->mtimeLow;
                wf.mtimeHigh = stamp->mtimeHigh;
                wf.fromProjectRoot = fromRoot;
                watchedList.files.push_back(Move(wf));
            }
        }

        loadEnums(parseUnit.enums);
        loadClasses(parseUnit.classes);
        loadFunctions(parseUnit.freeFunctions);
        loadGlobalConstants(parseUnit.globalConstants);
        loadRegistrations(parseUnit.registrationBindings);
        saveBinaryCache(watchedList, parseArena);
    }


private:
    MetaArena m_arena;
    MString m_sourceText;
    MString m_loadError;
    MVector<GlobalUniquePtr<MString>> m_ownedStrings;
    MVector<GlobalUniquePtr<TypeRef>> m_ownedTypeRefs;
    MVector<GlobalUniquePtr<Expr>> m_ownedExprs;
    MVector<GlobalUniquePtr<MVector<TemplateParamDecl>>> m_ownedTemplateParamLists;
    MVector<BuiltinObjectTypeInfo> m_objectTypes;
    MVector<BuiltinEnumInfo> m_enums;
    MVector<BuiltinEnumEntryInfo> m_enumEntries;
    MVector<BuiltinFieldInfo> m_fields;
    MVector<BuiltinReceiverMethodInfo> m_receiverMethods;
    MVector<BuiltinReceiverSignatureInfo> m_receiverSignatures;
    MVector<BuiltinFunctionArgRuleInfo> m_argRules;
    MVector<BuiltinVisitorRuleInfo> m_visitorRules;
    MVector<BuiltinFunctionInfo> m_functions;
    MVector<BuiltinGlobalConstantInfo> m_globalConstants;
    MVector<RegistrationBinding> m_registrations;
    HashMap<MStringView, usize, MetaArena, MStringViewHash> m_objectTypeByName;
    HashMap<MStringView, usize, MetaArena, MStringViewHash> m_enumByName;
    HashSet<StringViewPair, MetaArena, StringViewPairHash> m_enumEntryByKey;
    HashMap<StringViewPair, usize, MetaArena, StringViewPairHash> m_fieldByKey;
    HashMap<StringViewPair, usize, MetaArena, StringViewPairHash> m_receiverMethodByKey;
    HashMap<StringViewPair, usize, MetaArena, StringViewPairHash> m_receiverSigByKey;
    HashMap<MStringView, usize, MetaArena, MStringViewHash> m_functionByName;
    HashMap<StringViewPair, usize, MetaArena, StringViewPairHash> m_scopedFunctionByKey;
    HashMap<MStringView, usize, MetaArena, MStringViewHash> m_globalConstantByName;
    HashMap<StringViewPair, usize, MetaArena, StringViewPairHash> m_scopedConstantByKey;
    HashMap<MStringView, usize, MetaArena, MStringViewHash> m_registrationByName;
    MStringMap<u8> m_simdFieldTypes;
    MStringMap<BuiltinFunctionArgRule::Enum> m_exactRuleByKey;
    MStringMap<BuiltinFunctionArgRule::Enum> m_visitorRuleByKey;
    MVector<GlobalUniquePtr<ClassDecl>> m_polymorphicDecls;
    MVector<GlobalUniquePtr<MethodDecl>> m_polymorphicMethods;
    HashMap<MStringView, usize, MetaArena, MStringViewHash> m_polymorphicDeclByName;
    MVector<BuiltinSlangStructRecord> m_slangStructs;
};

[[nodiscard]] inline const CoreExternRegistry& GetCoreExternRegistry()noexcept{
    static const CoreExternRegistry s_Registry;
    return s_Registry;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


MStringView BuiltinPreludeLoadError()noexcept{
    return __hidden_adhd_type_utils::GetCoreExternRegistry().loadError();
}

const BuiltinObjectTypeInfo* FindStaticBuiltinObjectType(const MStringView name)noexcept{
    return __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findObjectType(name);
}

const BuiltinObjectTypeInfo* FindBuiltinObjectType(const MStringView name)noexcept{
    if(const BuiltinObjectTypeInfo* info = FindStaticBuiltinObjectType(name))
        return info;
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findObjectType(name);
}

const BuiltinEnumInfo* FindBuiltinEnum(const MStringView name)noexcept{
    if(const BuiltinEnumInfo* info = __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findEnum(name))
        return info;
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findEnum(name);
}

b8 HasBuiltinEnumEntry(const MStringView enumName, const MStringView entryName)noexcept{
    if(__hidden_adhd_type_utils::GetStaticBuiltinTableIndex().hasEnumEntry(enumName, entryName))
        return true;
    return __hidden_adhd_type_utils::GetCoreExternRegistry().hasEnumEntry(enumName, entryName);
}

b8 IsArenaFirstCtorType(const MStringView name)noexcept{
    return MatchObjectOrGenericType(
        name,
        [](const BuiltinObjectTypeInfo& info)noexcept{ return info.arenaCtorMode == ArenaCtorMode::First; },
        [](const BuiltinGenericTypeInfo& genericInfo)noexcept{ return genericInfo.arenaFirstInCtor; }
    );
}

b8 OmitsArenaInCtorType(const MStringView name)noexcept{
    if(const BuiltinObjectTypeInfo* info = FindBuiltinObjectType(name))
        return info->arenaCtorMode == ArenaCtorMode::Omit;
    return false;
}

const BuiltinGenericTypeInfo* FindBuiltinGenericType(const MStringView name)noexcept{
    return __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findGenericType(name);
}

b8 FindBuiltinBinaryHashMemberSuffix(const MStringView name, MStringView& outMemberSuffix)noexcept{
    if(const BuiltinBinaryHashTypeInfo* info = __hidden_adhd_type_utils::FindBuiltinByAdhdName(BuiltinTableDetail::s_BuiltinBinaryHashTypes, name)){
        outMemberSuffix = info->memberSuffix;
        return true;
    }
    return false;
}

const BuiltinNwbValueTypeInfo* FindBuiltinNwbValueType(const MStringView name)noexcept{
    return __hidden_adhd_type_utils::FindBuiltinByAdhdName(BuiltinTableDetail::s_BuiltinNwbValueTypes, name);
}

const BuiltinUnalignedVectorInfo* FindBuiltinUnalignedVectorType(const MStringView name)noexcept{
    return __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findUnalignedVectorType(name);
}

MStringView SelectResultType(const MStringView condition, const MStringView whenTrue, const MStringView whenFalse)noexcept{
    if(SymbolTable::IsSimdRegisterVectorType(whenTrue))
        return whenTrue;
    if(SymbolTable::IsSimdRegisterVectorType(whenFalse))
        return whenFalse;
    if(BuiltinTypeSemantics::IsBoolScalarType(whenTrue) && FindBuiltinUnalignedVectorType(whenFalse))
        return whenFalse;
    if(!BuiltinTypeSemantics::IsScalarType(whenTrue) || !BuiltinTypeSemantics::IsScalarType(whenFalse))
        return whenTrue;
    const MStringView promoted = BuiltinTypeSemantics::PromoteFloatScalarTypes(whenTrue, whenFalse);
    const BuiltinUnalignedVectorInfo* mask = FindBuiltinUnalignedVectorType(condition);
    if(!mask || !BuiltinTypeSemantics::IsBoolScalarType(mask->laneScalarType))
        return promoted.empty() ? whenTrue : promoted;
    if(promoted == BuiltinTypeSemantics::Float64ScalarTypeName())
        return BuiltinTypeSemantics::VectorDoubleTypeName();
    if(promoted == BuiltinTypeSemantics::Float32ScalarTypeName())
        return BuiltinTypeSemantics::VectorSingleTypeName();
    if(promoted == BuiltinTypeSemantics::Float16ScalarTypeName())
        return "VectorHalf";
    for(const BuiltinUnalignedVectorInfo& info : BuiltinTableDetail::s_BuiltinUnalignedVectorTypes){
        if(info.lanes == mask->lanes && info.laneScalarType == whenTrue && !info.isHalfFloat)
            return info.adhdName;
    }
    return whenTrue;
}

const BuiltinSimdVectorInfo* FindBuiltinSimdVectorType(const MStringView name)noexcept{
    return __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findSimdVectorType(name);
}

const BuiltinSimdMatrixInfo* FindBuiltinSimdMatrixType(const MStringView name)noexcept{
    return __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findSimdMatrixType(name);
}

b8 IsValidBuiltinVectorOrMatrixCtorArity(const MStringView baseTypeName, const usize argCount)noexcept{
    if(SymbolTable::IsSimdRegisterVectorType(baseTypeName))
        return argCount <= 4u;
    if(SymbolTable::IsSimdRegisterMatrixType(baseTypeName))
        return argCount == 0u || argCount == 1u || argCount == 3u || argCount == 4u || argCount == 9u || argCount == 12u || argCount == 16u;
    const auto hasValidLaneArity = [argCount](const u32 lanes, const u32 altCtorArity, const b8 allowTwoArg)noexcept -> b8{
        return argCount == 0u || argCount == 1u || (allowTwoArg && argCount == 2u) || argCount == lanes || (altCtorArity > 0u && argCount == altCtorArity);
    };
    if(const BuiltinSimdVectorInfo* vecInfo = FindBuiltinSimdVectorType(baseTypeName))
        return hasValidLaneArity(vecInfo->lanes, vecInfo->altCtorArity, vecInfo->lanes == 4u);
    if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(baseTypeName))
        return hasValidLaneArity(unalignedInfo->lanes, unalignedInfo->altCtorArity, unalignedInfo->lanes == 4u && !unalignedInfo->isHalfFloat);
    if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(baseTypeName))
        return argCount == 0u || argCount == 1u || argCount == matInfo->elemCount;
    return true;
}

b8 FindBuiltinFixedLayout(const MStringView name, usize& outSize, usize& outAlign)noexcept{
    if(const BuiltinScalarTypeInfo* scalarInfo = BuiltinTypeSemantics::FindBuiltinScalarType(name)){
        outSize = scalarInfo->byteSize;
        outAlign = scalarInfo->byteAlign;
        return true;
    }
    if(const BuiltinObjectTypeInfo* objInfo = FindBuiltinObjectType(name)){
        outSize = objInfo->byteSize;
        outAlign = objInfo->byteAlign;
        return true;
    }
    if(const BuiltinEnumInfo* enumInfo = FindBuiltinEnum(name)){
        outSize = enumInfo->byteSize;
        outAlign = enumInfo->byteAlign;
        return true;
    }
    if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(name)){
        outSize = unalignedInfo->byteSize;
        outAlign = unalignedInfo->byteAlign;
        return true;
    }
    if(const BuiltinSimdVectorInfo* vecInfo = FindBuiltinSimdVectorType(name)){
        outSize = vecInfo->byteSize;
        outAlign = vecInfo->byteAlign;
        return true;
    }
    if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(name)){
        outSize = matInfo->byteSize;
        outAlign = matInfo->byteAlign;
        return true;
    }
    if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(name); genericInfo && genericInfo->byteSize > 0u){
        outSize = genericInfo->byteSize;
        outAlign = genericInfo->byteAlign;
        return true;
    }
    return false;
}

const BuiltinMemberMethodInfo* FindBuiltinMemberMethod(const MStringView name)noexcept{
    return __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findMemberMethod(name);
}

GpuOperationSupport GpuReceiverSupport(const MStringView recvBase, const MStringView mName)noexcept{
    const BuiltinReceiverMethodInfo* info = FindBuiltinReceiverMethod(recvBase, mName);
    const GpuHandleKind::Enum recvHk = BuiltinTypeSemantics::ClassifyGpuHandleType(recvBase);
    if(!info){
        const b8 typedBuffer = recvHk == GpuHandleKind::Span || recvHk == GpuHandleKind::Buffer;
        return { true, !typedBuffer, !typedBuffer };
    }
    if(!info->isShaderOnly)
        return { true, true, true };
    const b8 cpuMirror =
        ((recvHk == GpuHandleKind::Span || recvHk == GpuHandleKind::Buffer)
            && (mName == "loadUniform" || mName == "storeUniform" || BuiltinTypeSemantics::IsGpuAtomicMethodName(mName)))
        || (recvHk == GpuHandleKind::Ptr
            && (mName == "valid" || mName == "raw" || mName == "byteOffset" || mName == "offset"
                || mName == "load" || mName == "loadUniform" || mName == "store" || mName == "storeUniform"
                || mName == "rawPtr" || BuiltinTypeSemantics::IsGpuAtomicMethodName(mName)))
        || ((recvHk == GpuHandleKind::RawBuffer || recvHk == GpuHandleKind::RWRawBuffer)
            && BuiltinTypeSemantics::IsGpuRawBufferMethodCpuCompatible(mName))
        || (recvHk == GpuHandleKind::Constant && (mName == "load" || mName == "loadUniform" || mName == "valid"))
        || (BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(recvHk)
            && BuiltinTypeSemantics::IsGpuTextureMethodCpuCompatible(mName))
        || ((recvHk == GpuHandleKind::Sampler || recvHk == GpuHandleKind::SamplerComparison) && mName == "valid")
        || (recvHk == GpuHandleKind::AccelStruct && (mName == "get" || mName == "getUniform" || mName == "valid"))
        || recvBase == "RayQuery";
    return { false, cpuMirror, true };
}

GpuOperationSupport GpuBuiltinSupport(const BuiltinFunctionInfo& info, const MStringView name)noexcept{
    if(!info.isShaderOnly)
        return { true, true, true };
    const b8 cpuMirror = name == "GpuIndex" || name == "GpuIndex2" || name == "GpuIndex3"
        || BuiltinTypeSemantics::IsGpuWorkgroupIndexBuiltinName(name)
        || BuiltinTypeSemantics::IsGpuWaveBuiltinName(name)
        || BuiltinTypeSemantics::IsGpuGroupSyncBuiltinName(name)
        || BuiltinTypeSemantics::IsGpuMemoryBarrierOnlyBuiltinName(name)
        || BuiltinTypeSemantics::IsGpuInterlockedBuiltinName(name)
        || BuiltinTypeSemantics::IsGpuCpuCompatUtilityBuiltinName(name);
    return { false, cpuMirror, true };
}

const BuiltinReceiverMethodInfo* FindBuiltinReceiverMethod(const MStringView receiverTypeName, const MStringView methodName)noexcept{
    if(const BuiltinReceiverMethodInfo* info = __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findReceiverMethod(receiverTypeName, methodName))
        return info;
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findReceiverMethod(receiverTypeName, methodName);
}

const BuiltinReceiverSignatureInfo* FindBuiltinReceiverSignature(const MStringView receiverTypeName, const MStringView methodName)noexcept{
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findReceiverSignature(receiverTypeName, methodName);
}

const BuiltinReceiverSignatureInfo* FindBuiltinReceiverSignature(const MStringView receiverTypeName, const MStringView methodName, const usize argCount)noexcept{
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findReceiverSignature(receiverTypeName, methodName, argCount);
}

const ClassDecl* FindBuiltinPolymorphicInterfaceDecl(const MStringView adhdName)noexcept{
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findPolymorphicInterface(adhdName);
}

void MaterializeBuiltinSlangStructs(MetaArena& arena, TranslationUnit& unit){
    __hidden_adhd_type_utils::GetCoreExternRegistry().materializeSlangStructs(arena, unit);
}

b8 IsGpuPortableBuiltinOrScalarType(const MStringView baseName)noexcept{
    if(baseName.empty())
        return false;
    if(BuiltinTypeSemantics::IsScalarType(baseName))
        return baseName != "void" && baseName != "isize" && baseName != "usize";
    if(const BuiltinSimdVectorInfo* vec = FindBuiltinSimdVectorType(baseName))
        return vec->cppExportName != vec->regCppType;
    if(FindBuiltinUnalignedVectorType(baseName) != nullptr)
        return true;
    if(const BuiltinSimdMatrixInfo* mat = FindBuiltinSimdMatrixType(baseName))
        return mat->cppExportName != mat->regCppType;
    return BuiltinTypeSemantics::IsGpuHandleType(baseName);
}

const BuiltinFieldInfo* FindBuiltinField(const MStringView receiverTypeName, const MStringView fieldName)noexcept{
    if(const BuiltinFieldInfo* info = __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findField(receiverTypeName, fieldName))
        return info;
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findField(receiverTypeName, fieldName);
}

const BuiltinFunctionArgRuleInfo* FindBuiltinFunctionArgRule(const BuiltinFunctionArgRule::Enum rule)noexcept{
    const usize idx = static_cast<usize>(rule);
    if(idx < static_cast<usize>(BuiltinFunctionArgRule::StaticCount))
        return &BuiltinTableDetail::s_BuiltinFunctionArgRules[idx];
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findArgRule(rule);
}

const BuiltinVisitorRuleInfo* FindBuiltinVisitorRule(const BuiltinFunctionArgRule::Enum rule)noexcept{
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findVisitorRule(rule);
}

const BuiltinFunctionInfo* FindBuiltinFunction(const MStringView name)noexcept{
    if(const BuiltinFunctionInfo* info = __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findFunction(name))
        return info;
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findFunction(name);
}

const BuiltinNumericInfo& FindBuiltinNumericInfo(const MStringView name)noexcept{
    static constexpr BuiltinNumericInfo s_Unsupported{};
    const BuiltinFunctionInfo* info = __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findFunction(name);
    return info ? info->numeric : s_Unsupported;
}

const BuiltinFunctionInfo* FindBuiltinScopedFunction(const MStringView scopeTypeName, const MStringView memberName)noexcept{
    if(!memberName.empty()){
        const MStringView prefix = __hidden_adhd_type_utils::ResolveBuiltinScopePrefix(scopeTypeName);
        if(!prefix.empty()){
            if(const BuiltinFunctionInfo* info = __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findScopedFunction(prefix, memberName))
                return info;
        }
    }
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findScopedFunction(scopeTypeName, memberName);
}

const BuiltinGlobalConstantInfo* FindBuiltinGlobalConstant(const MStringView name)noexcept{
    if(const BuiltinGlobalConstantInfo* shaderConst = __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findShaderConstant(name))
        return shaderConst;
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findGlobalConstant(name);
}

const BuiltinGlobalConstantInfo* FindBuiltinScopedConstant(const MStringView scopeTypeName, const MStringView memberName)noexcept{
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findScopedConstant(scopeTypeName, memberName);
}

const RegistrationBinding* FindBuiltinRegistration(const MStringView name)noexcept{
    return __hidden_adhd_type_utils::GetCoreExternRegistry().findRegistration(name);
}

b8 IsShaderOnlyBuiltinType(const MStringView name)noexcept{
    return !__hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findShaderOnlyTypeSlangName(name).empty();
}

MStringView FindShaderBuiltinTypeSlangName(const MStringView adhdName)noexcept{
    return __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findShaderOnlyTypeSlangName(adhdName);
}

MStringView FindShaderBuiltinFunctionSlangName(const MStringView adhdName)noexcept{
    return __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findShaderFunctionSlangName(adhdName);
}

b8 IsShaderBuiltinVarExpr(const MStringView adhdName)noexcept{
    return __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().isShaderVarExpr(adhdName);
}

b8 IsBorrowViewType(const MStringView name)noexcept{
    return MatchObjectOrGenericType(
        name,
        [](const BuiltinObjectTypeInfo& objInfo)noexcept{ return objInfo.isBorrowView; },
        [](const BuiltinGenericTypeInfo& info)noexcept{ return info.isBorrowView; }
    );
}

b8 IsNonSerializableBuiltinType(const MStringView name)noexcept{
    if(SymbolTable::IsSimdRegisterType(name))
        return true;
    return MatchObjectOrGenericType(
        name,
        [](const BuiltinObjectTypeInfo& objInfo)noexcept{ return !objInfo.isBinarySerializable; },
        [](const BuiltinGenericTypeInfo& info)noexcept{ return !info.isBinarySerializable; }
    );
}

b8 IsSingleValueCtorBuiltinType(const MStringView name)noexcept{
    return MatchObjectOrGenericType(
        name,
        [](const BuiltinObjectTypeInfo& objInfo)noexcept{ return objInfo.isSingleValueCtor; },
        [](const BuiltinGenericTypeInfo& info)noexcept{ return info.isSingleValueCtor; }
    );
}

b8 NeedsBraceDefaultFieldInit(const MStringView name)noexcept{
    return MatchObjectOrGenericType(
        name,
        [](const BuiltinObjectTypeInfo& objInfo)noexcept{ return objInfo.emitsBraceFieldInit; },
        [](const BuiltinGenericTypeInfo& info)noexcept{ return info.emitsBraceFieldInit; }
    );
}

b8 IsStringLikeType(const MStringView name)noexcept{
    if(const BuiltinObjectTypeInfo* info = FindBuiltinObjectType(name))
        return info->isStringLike;
    return false;
}

b8 IsOwningStringType(const MStringView name)noexcept{
    if(const BuiltinObjectTypeInfo* info = FindBuiltinObjectType(name))
        return info->isStringLike && !info->isBorrowView;
    return false;
}

b8 HasMutableStringElements(const MStringView name)noexcept{
    if(const BuiltinObjectTypeInfo* info = FindBuiltinObjectType(name))
        return info->isStringLike && info->isArenaBacked;
    return false;
}

b8 IsStringByteAccessorMethod(const MStringView receiverTypeName, const MStringView methodName)noexcept{
    if(!IsStringLikeType(receiverTypeName))
        return false;
    const BuiltinReceiverMethodInfo* rm = FindBuiltinReceiverMethod(receiverTypeName, methodName);
    return rm && rm->returnTypeName == BuiltinTypeSemantics::ByteScalarTypeName();
}

b8 IsStringReceiverBorrowViewMethod(const MStringView receiverTypeName, const MStringView methodName)noexcept{
    if(!IsStringLikeType(receiverTypeName))
        return false;
    const BuiltinReceiverMethodInfo* rm = FindBuiltinReceiverMethod(receiverTypeName, methodName);
    return rm && rm->returnTypeName == BuiltinTypeSemantics::StringViewTypeName();
}

b8 IsBuiltinStringViewBorrowFunction(const MStringView name)noexcept{
    const BuiltinFunctionInfo* fn = FindBuiltinFunction(name);
    return fn && fn->returnsBorrowedView;
}

b8 IsContainerOrWrapperValueAccessMethod(const MStringView receiverTypeName, const MStringView methodName, const b8 includeStrings)noexcept{
    if(includeStrings && IsStringByteAccessorMethod(receiverTypeName, methodName))
        return true;
    const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(receiverTypeName);
    if(!genericInfo || genericInfo->isBorrowView)
        return false;
    if(FindSpecialMethodSemantics(methodName) == SpecialMethodKind::CheckedElementAccess)
        return genericInfo->isReflectedMap || genericInfo->isIndexableSequence;
    if(IsOptionalOrExpectedGenericType(receiverTypeName))
        return FindSpecialMethodSemantics(methodName) == SpecialMethodKind::UnwrapValue;
    if(genericInfo->inlineLayoutKind == InlineLayoutKind::Atomic)
        return false;
    const BuiltinMemberMethodInfo* memberInfo = FindBuiltinMemberMethod(methodName);
    return memberInfo && !memberInfo->isMutating && memberInfo->returnRule == BuiltinMemberReturnRule::FirstTypeArg;
}

b8 IsNwbMapKeyType(const MStringView name)noexcept{
    if(const BuiltinObjectTypeInfo* info = FindBuiltinObjectType(name))
        return info->isNwbMapKey;
    return false;
}

b8 IsImplicitlyConvertibleBuiltinType(const MStringView fromTypeName, const MStringView toTypeName)noexcept{
    return __hidden_adhd_type_utils::FindImplicitConversion(fromTypeName, toTypeName) != nullptr;
}

b8 DoesImplicitConversionPropagateFirstTypeArg(const MStringView fromTypeName, const MStringView toTypeName)noexcept{
    const BuiltinImplicitConversionInfo* info = __hidden_adhd_type_utils::FindImplicitConversion(fromTypeName, toTypeName);
    return info && info->propagatesFirstTypeArg;
}

b8 IsNonThreadSafeContainer(const MStringView typeName)noexcept{
    return MatchObjectOrGenericType(
        typeName,
        [](const BuiltinObjectTypeInfo& objInfo)noexcept{ return objInfo.isNonThreadSafeContainer; },
        [](const BuiltinGenericTypeInfo& info)noexcept{ return info.isNonThreadSafeContainer; }
    );
}

b8 IsFixedArrayContainerType(const MStringView name)noexcept{
    if(const BuiltinGenericTypeInfo* info = FindBuiltinGenericType(name))
        return info->inlineLayoutKind == InlineLayoutKind::Array;
    return false;
}

const TypeRef* UnwrapArrayElementType(const SymbolTable& symbols, const TypeRef* type)noexcept{
    const TypeRef* checkType = symbols.unwrapTypeAlias(type);
    while(checkType && !symbols.hasTypeSymbol(checkType->name) && IsFixedArrayContainerType(checkType->name)){
        if(checkType->templateArgs.empty() || !checkType->templateArgs[0].type)
            return nullptr;
        checkType = symbols.unwrapTypeAlias(checkType->templateArgs[0].type);
    }
    return checkType;
}

b8 IsOptionalContainerType(const MStringView name)noexcept{
    if(const BuiltinGenericTypeInfo* info = FindBuiltinGenericType(name))
        return info->inlineLayoutKind == InlineLayoutKind::Optional;
    return false;
}

b8 IsOptionalOrExpectedGenericType(const MStringView name)noexcept{
    if(const BuiltinGenericTypeInfo* info = FindBuiltinGenericType(name))
        return info->inlineLayoutKind == InlineLayoutKind::Expected || info->inlineLayoutKind == InlineLayoutKind::Optional;
    return false;
}

b8 IsAtomicGenericType(const MStringView name)noexcept{
    if(const BuiltinGenericTypeInfo* info = FindBuiltinGenericType(name))
        return info->inlineLayoutKind == InlineLayoutKind::Atomic;
    return false;
}

b8 IsAssetHandleType(const MStringView name)noexcept{
    if(const BuiltinGenericTypeInfo* info = FindBuiltinGenericType(name))
        return info->isAssetHandle;
    return false;
}

b8 CheckSwizzlePattern(const MStringView text, const u32 maxLanes, b8& outIsPattern, b8& outValidLanes)noexcept{
    outIsPattern = false;
    outValidLanes = true;
    if(text.empty() || text.size() > 4u)
        return false;

    b8 usesXYZW = false;
    b8 usesRGBA = false;
    u32 highestLane = 0u;

    for(usize i = 0u; i < text.size(); ++i){
        u32 lane = 0u;
        b8 isRgba = false;
        if(!TryMapSwizzleCharToLane(text[i], lane, &isRgba))
            return false;
        if(isRgba)
            usesRGBA = true;
        else
            usesXYZW = true;

        if(lane >= highestLane)
            highestLane = lane + 1u;
    }

    if(usesXYZW && usesRGBA){
        outIsPattern = true;
        outValidLanes = false;
        return true;
    }

    outIsPattern = true;
    outValidLanes = (highestLane <= maxLanes);
    return true;
}

b8 IsVoidTypeRef(const TypeRef* ref)noexcept{
    if(!ref)
        return true;
    return BuiltinTypeSemantics::IsVoidTypeName(ref->name) && ref->refMode == ParamPassingMode::None && !ref->isAuto && !ref->isFuncType && ref->templateArgs.empty();
}

i32 ScoreCallableParams(const SymbolTable& symbols, const Span<const ParamDecl> params, const Span<const MStringView> argTypeNames, const Span<const u8> argIsMut)noexcept{
    i32 score = 0;
    const usize count = params.size();
    for(usize i = 0u; i < count; ++i){
        if(i < argIsMut.size()){
            const b8 paramMut = (params[i].mode == ParamPassingMode::Mut || params[i].mode == ParamPassingMode::Out);
            if(paramMut == (argIsMut[i] != 0u))
                score += 8;
        }
        if(i < argTypeNames.size() && !argTypeNames[i].empty() && params[i].type){
            const MStringView paramBase = symbols.resolveBaseTypeName(params[i].type->name);
            const MStringView argBase = symbols.resolveBaseTypeName(argTypeNames[i]);
            if(paramBase == argBase)
                score += 16;
            else if(IsImplicitlyConvertibleBuiltinType(argBase, paramBase))
                score += 8;
        }
    }
    return score;
}

b8 IsReflectedLinearContainerType(const MStringView baseName)noexcept{
    if(const BuiltinGenericTypeInfo* info = FindBuiltinGenericType(baseName))
        return info->reflectedLinearKind != ReflectedLinearKind::None;
    return false;
}

b8 IsReflectedMapContainerType(const MStringView baseName)noexcept{
    if(const BuiltinGenericTypeInfo* info = FindBuiltinGenericType(baseName))
        return info->isReflectedMap;
    return false;
}

b8 IsNonCopyableBaseInterfaceName(const MStringView name)noexcept{
    return __hidden_adhd_type_utils::FindNonCopyableBaseInterface(name) != nullptr;
}

b8 IsMoveOnlyBaseInterfaceName(const MStringView name)noexcept{
    const BuiltinNonCopyableBaseInterfaceInfo* entry = __hidden_adhd_type_utils::FindNonCopyableBaseInterface(name);
    return entry != nullptr && entry->allowsMove;
}

MStringView FindNonCopyableBaseInterfaceCppName(const MStringView name)noexcept{
    const BuiltinNonCopyableBaseInterfaceInfo* entry = __hidden_adhd_type_utils::FindNonCopyableBaseInterface(name);
    return entry ? entry->cppExportName : name;
}

b8 IsMoveOnlyTypeName(const MStringView name)noexcept{
    const BuiltinGenericTypeInfo* info = FindBuiltinGenericType(name);
    return info && info->isMoveOnly;
}

b8 HasBuiltinSimdRegisterField(const MStringView typeName)noexcept{
    if(__hidden_adhd_type_utils::GetStaticBuiltinTableIndex().hasSimdRegisterField(typeName))
        return true;
    return __hidden_adhd_type_utils::GetCoreExternRegistry().hasSimdRegisterField(typeName);
}

b8 IsOverAlignedBuiltinType(const MStringView typeName)noexcept{
    usize byteSize = 0u;
    usize byteAlign = 0u;
    return FindBuiltinFixedLayout(typeName, byteSize, byteAlign) && byteAlign >= 16u;
}

b8 IsStringBorrowViewType(const MStringView name)noexcept{
    return IsStringLikeType(name) && IsBorrowViewType(name);
}

b8 AllowsInterfaceTypeArg(const MStringView name)noexcept{
    for(const PointerLikeGenericTypeEntry& entry : __hidden_adhd_type_utils::s_PointerLikeGenericTypes){
        if(entry.allowsInterfaceArg && entry.adhdName == name)
            return true;
    }
    return false;
}

b8 IsSmartPointerDerefType(const MStringView name)noexcept{
    for(const PointerLikeGenericTypeEntry& entry : __hidden_adhd_type_utils::s_PointerLikeGenericTypes){
        if(entry.isSmartPtrDeref && entry.adhdName == name)
            return true;
    }
    return false;
}

b8 IsLiteralConstObjectType(const MStringView name)noexcept{
    return ContainsStringView(__hidden_adhd_type_utils::s_LiteralConstObjectTypeNames, name);
}

const BuiltinFormatArgWrapInfo* FindFormatArgWrapInfo(const u8 wrapKindId)noexcept{
    for(const BuiltinFormatArgWrapInfo& info : __hidden_adhd_type_utils::s_FormatArgWraps){
        if(info.wrapKindId == wrapKindId)
            return &info;
    }
    return nullptr;
}

MStringView FindFloatSimdRegisterTypeName(const b8 isDouble)noexcept{
    for(const BuiltinSimdVectorInfo& info : __hidden_adhd_type_utils::s_BuiltinSimdVectorTypes){
        if(info.cppExportName == info.regCppType && info.isFloatReg && !info.isIntReg && !info.isMixed && info.isDoubleReg == isDouble && info.xyzScalarType != BuiltinTypeSemantics::Float16ScalarTypeName())
            return info.adhdName;
    }
    return {};
}

MStringView FindIntSimdStorageVectorTypeName(const b8 isDouble, const b8 isSigned)noexcept{
    for(const BuiltinSimdVectorInfo& info : __hidden_adhd_type_utils::s_BuiltinSimdVectorTypes){
        if(info.isIntReg && !info.isMixed && info.lanes == 4u && info.isDoubleReg == isDouble && info.isSignedInt == isSigned)
            return info.adhdName;
    }
    return {};
}

const BuiltinContainerArgConstraintInfo* FindContainerArgConstraint(const BuiltinFunctionArgRule::Enum rule)noexcept{
    return __hidden_adhd_type_utils::FindBuiltinByRule(__hidden_adhd_type_utils::s_ContainerArgConstraints, rule);
}

SpecialFunctionKind::Enum FindSpecialFunctionKind(const MStringView name)noexcept{
    return __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findSpecialFunctionKind(name);
}

SimdLaneZeroRuleKind::Enum FindSimdLaneZeroRule(const MStringView name)noexcept{
    return __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findSimdLaneZeroRule(name);
}

SpecialMethodKind::Enum FindSpecialMethodSemantics(const MStringView methodName)noexcept{
    return __hidden_adhd_type_utils::GetStaticBuiltinTableIndex().findSpecialMethodKind(methodName);
}

b8 BuiltinTypeSemantics::IsReservedPrimitiveOrContainerTypeName(const MStringView name)noexcept{
    for(const SpecialBuiltinTypeInfo& info : s_SpecialBuiltinTypes){
        if(info.isReservedPrimitive && info.adhdName == name)
            return true;
    }
    if(IsScalarType(name))
        return true;
    if(FindBuiltinSimdVectorType(name) != nullptr || FindBuiltinSimdMatrixType(name) != nullptr || FindBuiltinUnalignedVectorType(name) != nullptr)
        return true;
    const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(name);
    return genericInfo && genericInfo->requiredHeader.empty();
}

b8 BuiltinTypeSemantics::IsBuiltinTypeName(const MStringView name)noexcept{
    if(IsReservedPrimitiveOrContainerTypeName(name))
        return true;
    return FindBuiltinGenericType(name) != nullptr || FindBuiltinObjectType(name) != nullptr || FindBuiltinEnum(name) != nullptr;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

