// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "module.h"
#include "cook_entry_registry.h"

#include <core/alloc/scratch.h>
#include <core/metascript/parser.h>

#include <global/not_null.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename V>
using CookDependencyMap = HashMap<T, V, CookArena, Hasher<T>, EqualTo<T>>;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ResolvedCookPaths;

struct CookDependencyItemContext{
    const Path& assetRoot;
    AStringView virtualRoot;
    const Path& nwbFilePath;
    const ResolvedCookPaths& resolvedPaths;
    Name assetType = s_NameNone;
    Name virtualPath = s_NameNone;
    const Core::Metascript::Value& asset;
    const Core::Metascript::Document* document = nullptr;
    AssetArena& arena;
    ScratchArena& scratchArena;


public:
    template<typename Visitor>
    [[nodiscard]] b8 visitDocument(Visitor&& visitor)const{
        return document && visitor(*document);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ICookDependencyCollector : NoCopy{
public:
    virtual ~ICookDependencyCollector()noexcept = default;


public:
    [[nodiscard]] virtual b8 addAssetDependency(const Name& virtualPath, const Name& expectedAssetType = s_NameNone) = 0;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using CookDependencyExtractFunction = b8 (*)(const CookDependencyItemContext& context, ICookDependencyCollector& collector);
using CookSourceAssetValidateFunction = b8 (*)(const ResolvedCookPaths& resolvedPaths, AStringView sourceFilePath, Name virtualPath);

struct DefaultCookEntryAssetDescriptor{
    Name virtualPath = s_NameNone;
    Name assetType = s_NameNone;
    AStringView virtualPathText{};
};


class CookDependencyRegistry : NoCopy{
private:
    struct DynamicExtractorEntry{
        CookEntryDynamicTypeMatcher matchesType = nullptr;
        Name categoryAssetType = s_NameNone;
        NotNull<CookDependencyExtractFunction> extractDependencies;
    };

    struct SourceAssetTypeEntry{
        CookString extension;
        NotNull<CookSourceAssetValidateFunction> validate;

        SourceAssetTypeEntry(CookArena& arena, const AStringView inExtension, const NotNull<CookSourceAssetValidateFunction> inValidate)
            : extension(inExtension, arena)
            , validate(inValidate)
        {}
    };

    using ExtractorLookup = CookDependencyMap<Name, NotNull<CookDependencyExtractFunction>>;
    using CategoryLookup = CookDependencyMap<Name, Name>;
    using DynamicExtractorVector = CookVector<DynamicExtractorEntry>;
    using SourceAssetTypeLookup = CookDependencyMap<Name, SourceAssetTypeEntry>;


public:
    explicit CookDependencyRegistry(CookArena& arena)noexcept
        : m_arena(arena)
        , m_lookup(0, Hasher<Name>(), EqualTo<Name>(), arena)
        , m_categories(0, Hasher<Name>(), EqualTo<Name>(), arena)
        , m_dynamicExtractors(arena)
        , m_sourceAssetTypes(0, Hasher<Name>(), EqualTo<Name>(), arena)
        , m_defaultEntryText(arena)
    {}
    CookDependencyRegistry(CookDependencyRegistry&& other)
        : m_arena(other.m_arena)
        , m_lookup(Move(other.m_lookup))
        , m_categories(Move(other.m_categories))
        , m_dynamicExtractors(Move(other.m_dynamicExtractors))
        , m_sourceAssetTypes(Move(other.m_sourceAssetTypes))
        , m_defaultEntryText(Move(other.m_defaultEntryText))
        , m_defaultEntryAsset(other.m_defaultEntryAsset)
    {
        m_defaultEntryAsset.virtualPathText = AStringView(m_defaultEntryText);
        other.m_defaultEntryAsset = {};
    }


public:
    b8 registerType(const Name& assetType, CookDependencyExtractFunction extractDependencies, const Name& categoryAssetType = s_NameNone);
    b8 registerDynamicType(CookEntryDynamicTypeMatcher matchesType, CookDependencyExtractFunction extractDependencies, const Name& categoryAssetType = s_NameNone);
    b8 registerSourceAssetType(const Name& assetType, AStringView extension, CookSourceAssetValidateFunction validate);
    b8 registerDefaultEntryAsset(const Name& virtualPath, const Name& assetType, AStringView virtualPathText);

    [[nodiscard]] CookDependencyExtractFunction find(const Name& assetType)const noexcept;
    [[nodiscard]] b8 isSourceAssetType(const Name& assetType)const noexcept;
    [[nodiscard]] AStringView findSourceAssetExtension(const Name& assetType)const noexcept;
    [[nodiscard]] b8 validateSourceAsset(const ResolvedCookPaths& resolvedPaths, const Name& assetType, AStringView sourceFilePath, Name virtualPath)const;
    [[nodiscard]] b8 matchesAssetType(const Name& actualType, const Name& expectedType)const noexcept;
    [[nodiscard]] b8 matchesAssetType(const Name& actualType, const Name& expectedType, Span<const Path> logicRoots)const;
    [[nodiscard]] const DefaultCookEntryAssetDescriptor& defaultEntryAsset()const noexcept{ return m_defaultEntryAsset; }
    [[nodiscard]] b8 extractDependencies(const CookDependencyItemContext& context, ICookDependencyCollector& collector)const;


private:
    CookArena& m_arena;
    ExtractorLookup m_lookup;
    CategoryLookup m_categories;
    DynamicExtractorVector m_dynamicExtractors;
    SourceAssetTypeLookup m_sourceAssetTypes;
    CookString m_defaultEntryText;
    DefaultCookEntryAssetDescriptor m_defaultEntryAsset;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using CookDependencyRegistrationFunction = b8 (*)(CookDependencyRegistry& registry);

class CookDependencyAutoRegistrar final{
public:
    explicit CookDependencyAutoRegistrar(CookDependencyRegistrationFunction function);
};

[[nodiscard]] b8 RegisterAutoCollectedCookDependencyTypes(CookDependencyRegistry& registry, ScratchArena& scratchArena);

#define NWB_REGISTER_COOK_DEPENDENCY(registerFn) \
    static ::NWB::Core::Assets::CookDependencyAutoRegistrar NWB_ASSETS_UNIQUE_NAME(s_NwbCookDependencyRegistrar_)(&registerFn);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

