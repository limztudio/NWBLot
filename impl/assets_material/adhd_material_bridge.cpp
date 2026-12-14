// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "adhd_material_bridge.h"

#include <core/metascript/adhd/bridge_utils.h>
#include <core/metascript/adhd/material_metadata.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Impl{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_material_bridge{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_MaterialBridgeArenaName("impl/assets_material/adhd_material_bridge");
using MetaPath = ::Path<Core::Metascript::MetaArena>;


void CopyExtractedInterface(
    const Core::Metascript::Adhd::ExtractedMaterialInterface& src,
    AdhdExtractedMaterialInterface& dst
){
    ::ArenaBase& outArena = dst.blocks.get_allocator().arena();
    dst.name.assign(src.name.data(), src.name.size());
    dst.constantByteSize = src.constantByteSize;
    dst.mutableByteSize = src.mutableByteSize;
    dst.hasMutableBlocks = src.hasMutableBlocks;
    dst.blocks.clear();
    dst.blocks.reserve(src.blocks.size());

    for(const Core::Metascript::Adhd::ExtractedMaterialBlock& srcBlk : src.blocks){
        AdhdExtractedMaterialBlock& dstBlk = dst.blocks.emplace_back(outArena);
        dstBlk.name.assign(srcBlk.name.data(), srcBlk.name.size());
        dstBlk.className.assign(srcBlk.className.data(), srcBlk.className.size());
        dstBlk.blockClass = static_cast<u8>(srcBlk.blockClass);
        dstBlk.storageByteBegin = srcBlk.storageByteBegin;
        dstBlk.byteSize = srcBlk.byteSize;
        dstBlk.fields.reserve(srcBlk.fields.size());

        for(const Core::Metascript::Adhd::ExtractedMaterialField& srcFld : srcBlk.fields){
            AdhdExtractedMaterialField& dstFld = dstBlk.fields.emplace_back(outArena);
            dstFld.name.assign(srcFld.name.data(), srcFld.name.size());
            dstFld.fieldType = static_cast<u32>(srcFld.fieldType);
            dstFld.offset = srcFld.offset;
            dstFld.byteSize = srcFld.byteSize;
            dstFld.defaultWords = ::UInt4U(
                srcFld.defaultWords[0],
                srcFld.defaultWords[1],
                srcFld.defaultWords[2],
                srcFld.defaultWords[3]
            );
        }
    }
}

void ResetExtractedInterface(AdhdExtractedMaterialInterface& iface){
    iface.name.clear();
    iface.constantByteSize = 0u;
    iface.mutableByteSize = 0u;
    iface.hasMutableBlocks = false;
    iface.blocks.clear();
}

[[nodiscard]] b8 RunMaterialInterfaceExtraction(
    const ::Path<::ArenaBase>& sourcePath,
    const Span<const ::Path<::ArenaBase>> includeDirectories,
    const b8 requireInterface,
    b8& outFoundInterface,
    AdhdExtractedMaterialInterface& outInterface,
    AString<::ArenaBase>& outErrorMessage
){
    using namespace Core::Metascript;

    outFoundInterface = false;
    ResetExtractedInterface(outInterface);
    outErrorMessage.clear();

    MetaArena metaArena(s_MaterialBridgeArenaName);
    MetaPath effectivePath(metaArena);
    MString sourceGeneric(metaArena);
    MString sourceText(metaArena);
    if(!Adhd::ReadAdhdBridgeSourceFile(sourcePath, true, "ADHD material source", metaArena, effectivePath, sourceGeneric, sourceText, outErrorMessage))
        return false;

    if(!requireInterface && !Adhd::MaterialMetadataExtractor::MayDeclareMaterialInterface(MStringView(sourceText.data(), sourceText.size()), metaArena))
        return true;

    const MString parentGeneric = PathToGenericString<MChar>(metaArena, effectivePath.parentPath());
    Adhd::AdhdBridgeIncludeResolver resolver(
        MStringView(parentGeneric.data(), parentGeneric.size()),
        includeDirectories,
        metaArena,
        MStringView(sourceGeneric.data(), sourceGeneric.size())
    );

    MVector<Adhd::ExtractedMaterialInterface> interfaces(metaArena);
    MVector<ParseError> errors(metaArena);
    const MStringView genericView(sourceGeneric.data(), sourceGeneric.size());
    if(!Adhd::MaterialMetadataExtractor::ExtractFromSource(
        MStringView(sourceText.data(), sourceText.size()),
        genericView,
        {},
        false,
        metaArena,
        interfaces,
        errors,
        &resolver
    )){
        Adhd::FormatAdhdBridgeErrors(AStringView(sourceGeneric.data(), sourceGeneric.size()), errors, "ADHD material interface inspection failed with no diagnostics", outErrorMessage);
        return false;
    }

    if(interfaces.empty()){
        if(!requireInterface)
            return true;
        outErrorMessage.assign("ADHD material interface '");
        outErrorMessage.append(sourceGeneric.data(), sourceGeneric.size());
        outErrorMessage.append("' must declare one material interface class containing only public '[material_constant]' or '[material_mutable]' block fields without initializers");
        return false;
    }

    if(interfaces.size() != 1u){
        outErrorMessage.assign("ADHD material interface '");
        outErrorMessage.append(sourceGeneric.data(), sourceGeneric.size());
        outErrorMessage.append("' must declare at most one material interface class (found multiple)");
        return false;
    }

    CopyExtractedInterface(interfaces[0], outInterface);
    outFoundInterface = true;
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 ExtractAdhdMaterialInterface(
    const ::Path<::ArenaBase>& sourcePath,
    const Span<const ::Path<::ArenaBase>> includeDirectories,
    AdhdExtractedMaterialInterface& outInterface,
    AString<::ArenaBase>& outErrorMessage
){
    b8 foundInterface = false;
    return __hidden_adhd_material_bridge::RunMaterialInterfaceExtraction(
        sourcePath,
        includeDirectories,
        true,
        foundInterface,
        outInterface,
        outErrorMessage
    );
}

b8 TryExtractAdhdMaterialInterfaceIfPresent(
    const ::Path<::ArenaBase>& sourcePath,
    const Span<const ::Path<::ArenaBase>> includeDirectories,
    b8& outFoundInterface,
    AdhdExtractedMaterialInterface& outInterface,
    AString<::ArenaBase>& outErrorMessage
){
    return __hidden_adhd_material_bridge::RunMaterialInterfaceExtraction(
        sourcePath,
        includeDirectories,
        false,
        outFoundInterface,
        outInterface,
        outErrorMessage
    );
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

