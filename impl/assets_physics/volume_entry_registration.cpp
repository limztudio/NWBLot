// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <impl/assets_physics/volume_entry.adhd.h>
#include <impl/assets_physics/cook_source_io.h>

#include <core/assets/cook_dependency_registry.h>
#include <core/assets/cook_metadata.h>
#include <core/assets/volume/volume_prepare_registry.h>
#include <core/metascript/parser.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Impl{
namespace __hidden_assets_physics_volume_entry_registration{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr AStringView s_PhysicsExternalSourceKeys[] = {
    "source_mesh",
    "source_heightmap",
    "hole_mask_image",
    "source_material",
    "source_tet_mesh",
    "urdf_file",
    "mjcf_file",
    "source_skeleton",
};

[[nodiscard]] static b8 IsPhysicsExternalSourceKey(const AStringView key)noexcept{
    for(const AStringView candidate : s_PhysicsExternalSourceKeys){
        if(key == candidate)
            return true;
    }
    return false;
}

[[nodiscard]] static b8 MetaTextMayContainExternalPhysicsSource(const AStringView metaText)noexcept{
    for(const AStringView candidate : s_PhysicsExternalSourceKeys){
        if(metaText.find(candidate) != AStringView::npos)
            return true;
    }
    return false;
}

[[nodiscard]] static b8 CollectExternalPathsFromMetascriptValue(
    const Path& ownerNwbFile,
    const Core::Metascript::Value& value,
    Core::Assets::ScratchArena& scratchArena,
    Vector<::Path<Core::Assets::ScratchArena>, Core::Assets::ScratchArena>& outPaths,
    b8& outCanUseCache
)noexcept{
    if(value.isMap()){
        return value.forEachMapEntry([&](const Core::Metascript::MStringView key, const Core::Metascript::Value& fieldVal) -> b8{
            if(IsPhysicsExternalSourceKey(key)){
                if(!fieldVal.isString()){
                    outCanUseCache = false;
                    return false;
                }
                const AStringView refText = fieldVal.asString();
                ::Path<Core::Assets::ScratchArena> resolved(scratchArena);
                PhysicsCookIO::ResolvePhysicsSourcePath(ownerNwbFile, refText, resolved);
                outPaths.push_back(resolved);
                if(key == "source_mesh" && (HasCaseInsensitiveExtensionSuffix(refText, ".gltf") || HasCaseInsensitiveExtensionSuffix(refText, ".glb"))){
                    const b8 gltfOk = PhysicsCookIO::CollectGltfExternalBufferPaths(
                        resolved,
                        [&](const AStringView bufPathText) -> b8{
                            ::Path<Core::Assets::ScratchArena> bufPath(scratchArena, bufPathText);
                            outPaths.push_back(Move(bufPath));
                            return true;
                        }
                    );
                    if(!gltfOk){
                        outCanUseCache = false;
                        return false;
                    }
                }
                else if(key == "source_mesh" && HasCaseInsensitiveExtensionSuffix(refText, ".obj")){
                    const b8 objOk = PhysicsCookIO::CollectObjExternalMaterialPaths(
                        resolved,
                        [&](const AStringView mtlPathText) -> b8{
                            ::Path<Core::Assets::ScratchArena> mtlPath(scratchArena, mtlPathText);
                            outPaths.push_back(Move(mtlPath));
                            return true;
                        }
                    );
                    if(!objOk){
                        outCanUseCache = false;
                        return false;
                    }
                }
                if(key == "source_tet_mesh"){
                    if(HasCaseInsensitiveExtensionSuffix(refText, ".node")){
                        ::Path<Core::Assets::ScratchArena> elePath(resolved);
                        elePath.replaceExtension(".ele");
                        outPaths.push_back(Move(elePath));
                    }
                    else if(HasCaseInsensitiveExtensionSuffix(refText, ".ele")){
                        ::Path<Core::Assets::ScratchArena> nodePath(resolved);
                        nodePath.replaceExtension(".node");
                        outPaths.push_back(Move(nodePath));
                    }
                }
                return true;
            }
            return CollectExternalPathsFromMetascriptValue(ownerNwbFile, fieldVal, scratchArena, outPaths, outCanUseCache);
        });
    }
    if(value.isList()){
        const Span<const Core::Metascript::Value> items = value.listView();
        for(usize i = 0u; i < items.size(); ++i){
            if(!CollectExternalPathsFromMetascriptValue(ownerNwbFile, items[i], scratchArena, outPaths, outCanUseCache))
                return false;
        }
    }
    return true;
}

[[nodiscard]] static b8 CollectPhysicsExternalSourceFiles(
    const Core::Assets::CookExternalSourceCollectContext& context,
    Vector<::Path<Core::Assets::ScratchArena>, Core::Assets::ScratchArena>& outPaths,
    b8& outCanUseCache
)noexcept{
    if(!MetaTextMayContainExternalPhysicsSource(context.metaText))
        return true;

    const auto walkDocument = [&](const Core::Metascript::Document& doc)noexcept{
        doc.forEachDeclaration([&](const Core::Metascript::MStringView, const Core::Metascript::MStringView declVar) -> b8{
            const Core::Metascript::Value* varVal = doc.findVariable(declVar);
            if(varVal != nullptr && !CollectExternalPathsFromMetascriptValue(context.discoveredNwbFile.filePath, *varVal, context.scratchArena, outPaths, outCanUseCache))
                return false;
            return outCanUseCache;
        });
    };

    if(context.ensureParsedDocument == nullptr){
        outCanUseCache = false;
        return true;
    }

    const Core::Metascript::Document* const parsedDoc = context.ensureParsedDocument(context.ensureParsedDocumentUser);
    if(parsedDoc == nullptr){
        outCanUseCache = false;
        return true;
    }

    walkDocument(*parsedDoc);
    return true;
}


template<typename EntryT, typename AssetT, typename CodecT, const StringView& Prefix, typename ParseFn>
[[nodiscard]] static b8 RegisterPhysicsComponentCook(
    Core::Assets::CookEntryRegistry& registry,
    const tchar* const label,
    ParseFn&& parseFn
){
    return Core::Assets::RegisterCookEntry<EntryT, AssetT, CodecT, Prefix, true>(
        registry,
        label,
        true,
        Forward<ParseFn>(parseFn),
        [](const EntryT& entry){
            return BuildComponentAssetFromEntry<AssetT, EntryT>(entry);
        }
    );
}


static Core::Assets::CookEntryAutoRegistrar s_PhysicsCookEntriesRegistrar([](Core::Assets::CookEntryRegistry& registry){
    const auto componentLabel = FOUNDATION_TEXT("component");
    return RegisterPhysicsComponentCook<RigidBodyComponentCookEntry, RigidBodyComponentAsset, RigidBodyComponentCodec, s_RigidBodyComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParseRigidBodyComponentCookMetadata)
        )
        && RegisterPhysicsComponentCook<ColliderComponentCookEntry, ColliderComponentAsset, ColliderComponentCodec, s_ColliderComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParseColliderComponentCookMetadata)
        )
        && RegisterPhysicsComponentCook<JointComponentCookEntry, JointComponentAsset, JointComponentCodec, s_JointComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParseJointComponentCookMetadata)
        )
        && RegisterPhysicsComponentCook<PhysicsWorldConfigComponentCookEntry, PhysicsWorldConfigComponentAsset, PhysicsWorldConfigComponentCodec, s_PhysicsWorldConfigComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParsePhysicsWorldConfigComponentCookMetadata)
        )
        && RegisterPhysicsComponentCook<PhysicsParentComponentCookEntry, PhysicsParentComponentAsset, PhysicsParentComponentCodec, s_PhysicsParentComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParsePhysicsParentComponentCookMetadata)
        )
        && RegisterPhysicsComponentCook<CharacterControllerComponentCookEntry, CharacterControllerComponentAsset, CharacterControllerComponentCodec, s_CharacterControllerComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParseCharacterControllerComponentCookMetadata)
        )
        && RegisterPhysicsComponentCook<VehicleComponentCookEntry, VehicleComponentAsset, VehicleComponentCodec, s_VehicleComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParseVehicleComponentCookMetadata)
        )
        && RegisterPhysicsComponentCook<RagdollComponentCookEntry, RagdollComponentAsset, RagdollComponentCodec, s_RagdollComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParseRagdollComponentCookMetadata)
        )
        && RegisterPhysicsComponentCook<FluidVolumeComponentCookEntry, FluidVolumeComponentAsset, FluidVolumeComponentCodec, s_FluidVolumeComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParseFluidVolumeComponentCookMetadata)
        )
        && RegisterPhysicsComponentCook<ForceFieldComponentCookEntry, ForceFieldComponentAsset, ForceFieldComponentCodec, s_ForceFieldComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParseForceFieldComponentCookMetadata)
        )
        && RegisterPhysicsComponentCook<ArticulationComponentCookEntry, ArticulationComponentAsset, ArticulationComponentCodec, s_ArticulationComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParseArticulationComponentCookMetadata)
        )
        && RegisterPhysicsComponentCook<SoftBodyComponentCookEntry, SoftBodyComponentAsset, SoftBodyComponentCodec, s_SoftBodyComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParseSoftBodyComponentCookMetadata)
        )
        && RegisterPhysicsComponentCook<FractureComponentCookEntry, FractureComponentAsset, FractureComponentCodec, s_FractureComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParseFractureComponentCookMetadata)
        )
        && RegisterPhysicsComponentCook<GpuRenderTransformExportComponentCookEntry, GpuRenderTransformExportComponentAsset, GpuRenderTransformExportComponentCodec, s_GpuRenderTransformExportComponentDiagnosticPrefix>(
            registry, componentLabel, NWB_COOK_DISPATCH(ParseGpuRenderTransformExportComponentCookMetadata)
        )
        && Core::Assets::RegisterCookEntry<PhysicsMaterialCookEntry, PhysicsMaterialAsset, PhysicsMaterialAssetCodec, s_PhysicsMaterialDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("physics_material"), true, NWB_COOK_DISPATCH(ParsePhysicsMaterialCookMetadata), NWB_COOK_DISPATCH(BuildPhysicsMaterialAsset)
        )
        && Core::Assets::RegisterCookEntry<CollisionLayerMatrixCookEntry, CollisionLayerMatrixAsset, CollisionLayerMatrixAssetCodec, s_CollisionLayerMatrixDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("collision_layer_matrix"), true, NWB_COOK_DISPATCH(ParseCollisionLayerMatrixCookMetadata), NWB_COOK_DISPATCH(BuildCollisionLayerMatrixAsset)
        )
        && Core::Assets::RegisterCookEntry<ConvexHullCookEntry, ConvexHullAsset, ConvexHullAssetCodec, s_ConvexHullDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("convex_hull"), true, NWB_COOK_DISPATCH(ParseConvexHullCookMetadata), NWB_COOK_DISPATCH(BuildConvexHullAsset)
        )
        && Core::Assets::RegisterCookEntry<CompoundHullCookEntry, CompoundHullAsset, CompoundHullAssetCodec, s_CompoundHullDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("compound_hull"), true, NWB_COOK_DISPATCH(ParseCompoundHullCookMetadata), NWB_COOK_DISPATCH(BuildCompoundHullAsset)
        )
        && Core::Assets::RegisterCookEntry<CollisionMeshCookEntry, CollisionMeshAsset, CollisionMeshAssetCodec, s_CollisionMeshDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("collision_mesh"), true, NWB_COOK_DISPATCH(ParseCollisionMeshCookMetadata), NWB_COOK_DISPATCH(BuildCollisionMeshAsset)
        )
        && Core::Assets::RegisterCookEntry<HeightfieldCookEntry, HeightfieldAsset, HeightfieldAssetCodec, s_HeightfieldDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("heightfield"), true, NWB_COOK_DISPATCH(ParseHeightfieldCookMetadata), NWB_COOK_DISPATCH(BuildHeightfieldAsset)
        )
        && Core::Assets::RegisterCookEntry<SdfCookEntry, SdfAsset, SdfAssetCodec, s_SdfDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("physics_sdf"), true, NWB_COOK_DISPATCH(ParseSdfCookMetadata), NWB_COOK_DISPATCH(BuildSdfAsset)
        )
        && Core::Assets::RegisterCookEntry<ChainShapeCookEntry, ChainShapeAsset, ChainShapeAssetCodec, s_ChainShapeDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("physics_chain"), true, NWB_COOK_DISPATCH(ParseChainShapeCookMetadata), NWB_COOK_DISPATCH(BuildChainShapeAsset)
        )
        && Core::Assets::RegisterCookEntry<CompoundShapeCookEntry, CompoundShapeAsset, CompoundShapeAssetCodec, s_CompoundShapeDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("physics_compound"), true, NWB_COOK_DISPATCH(ParseCompoundShapeCookMetadata), NWB_COOK_DISPATCH(BuildCompoundShapeAsset)
        )
        && Core::Assets::RegisterCookEntry<FractureCookEntry, FractureAsset, FractureAssetCodec, s_FractureDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("physics_fracture"), true, NWB_COOK_DISPATCH(ParseFractureCookMetadata), NWB_COOK_DISPATCH(BuildFractureAsset)
        )
        && Core::Assets::RegisterCookEntry<SoftBodyCookEntry, SoftBodyAsset, SoftBodyAssetCodec, s_SoftBodyDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("physics_soft_body"), true, NWB_COOK_DISPATCH(ParseSoftBodyCookMetadata), NWB_COOK_DISPATCH(BuildSoftBodyAsset)
        )
        && Core::Assets::RegisterCookEntry<RagdollCookEntry, RagdollAsset, RagdollAssetCodec, s_RagdollDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("physics_ragdoll"), true, NWB_COOK_DISPATCH(ParseRagdollCookMetadata), NWB_COOK_DISPATCH(BuildRagdollAsset)
        )
        && Core::Assets::RegisterCookEntry<ArticulationCookEntry, ArticulationAsset, ArticulationAssetCodec, s_ArticulationDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("physics_articulation"), true, NWB_COOK_DISPATCH(ParseArticulationCookMetadata), NWB_COOK_DISPATCH(BuildArticulationAsset)
        )
        && Core::Assets::RegisterCookEntry<VehicleCookEntry, VehicleAsset, VehicleAssetCodec, s_VehicleDiagnosticPrefix, true>(
            registry, FOUNDATION_TEXT("physics_vehicle"), true, NWB_COOK_DISPATCH(ParseVehicleCookMetadata), NWB_COOK_DISPATCH(BuildVehicleAsset)
        );
});

template<typename EntryT>
[[nodiscard]] static Span<const EntryT> TryCookEntrySpan(const Core::Assets::CookEntryRegistry& registry, const Name& assetType)noexcept{
    if(!registry.has(assetType))
        return {};
    const auto& entries = registry.entries<EntryT>(assetType);
    return Span<const EntryT>(entries.data(), entries.size());
}

[[nodiscard]] static b8 PreparePhysicsSceneValidation(Core::Assets::AssetsVolumeCookDetail::AssetVolumePrepareContext& context){
    const Core::Assets::CookEntryRegistry& registry = context.parsedMetadata.entryRegistry;
    const Span<const SceneCookEntry> scenes = TryCookEntrySpan<SceneCookEntry>(registry, SceneAsset::AssetTypeName());
    if(scenes.empty())
        return true;

    Vector<Name, Core::Assets::ScratchArena> cachedPaths(context.scratchArena);
    for(const Core::Assets::NwbFileAssetCacheRecord& record : context.parsedMetadata.fileCacheRecords){
        if(!record.loadedFromCache)
            continue;
        for(const Name& cachedPath : record.cachedVirtualPaths)
            cachedPaths.push_back(cachedPath);
    }

    return ValidateScenePhysicsEntityReferences(
        scenes,
        TryCookEntrySpan<EntityCookEntry>(registry, EntityAsset::AssetTypeName()),
        TryCookEntrySpan<RigidBodyComponentCookEntry>(registry, RigidBodyComponentAsset::AssetTypeName()),
        TryCookEntrySpan<ColliderComponentCookEntry>(registry, ColliderComponentAsset::AssetTypeName()),
        TryCookEntrySpan<JointComponentCookEntry>(registry, JointComponentAsset::AssetTypeName()),
        TryCookEntrySpan<PhysicsParentComponentCookEntry>(registry, PhysicsParentComponentAsset::AssetTypeName()),
        TryCookEntrySpan<VehicleComponentCookEntry>(registry, VehicleComponentAsset::AssetTypeName()),
        TryCookEntrySpan<RagdollComponentCookEntry>(registry, RagdollComponentAsset::AssetTypeName()),
        TryCookEntrySpan<ArticulationComponentCookEntry>(registry, ArticulationComponentAsset::AssetTypeName()),
        TryCookEntrySpan<SoftBodyComponentCookEntry>(registry, SoftBodyComponentAsset::AssetTypeName()),
        Span<const Name>(cachedPaths.data(), cachedPaths.size()),
        true
    );
}


static Core::Assets::CookDependencyAutoRegistrar s_PhysicsDependencyRegistrar(&RegisterPhysicsComponentCookDependencies);
static Core::Assets::CookExternalSourceCollectorAutoRegistrar s_PhysicsExternalSourceRegistrar(&CollectPhysicsExternalSourceFiles);
static Core::Assets::AssetsVolumeCookDetail::AssetVolumePrepareAutoRegistrar s_PhysicsSceneValidationPreparer(&PreparePhysicsSceneValidation);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

