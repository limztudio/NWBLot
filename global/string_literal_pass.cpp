// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <global/string_literal_format.h>

#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/IR/Comdat.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DataLayout.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/GlobalVariable.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PassManager.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Plugins/PassPlugin.h>
#include <llvm/Support/Alignment.h>
#include <llvm/Support/Endian.h>
#include <llvm/Support/ErrorHandling.h>
#include <llvm/Support/MathExtras.h>
#include <llvm/Support/SHA256.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/TargetParser/Triple.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_string_literal_pass{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct TargetSectionFormat{
    llvm::StringRef sectionName;
    bool useComdat = true;
};

[[nodiscard]] TargetSectionFormat ResolveTargetSectionFormat(const llvm::Triple &targetTriple){
    if(targetTriple.isOSBinFormatCOFF())
        return { StringLiteralDetail::s_CoffSectionName, true };
    if(targetTriple.isOSBinFormatMachO())
        return { StringLiteralDetail::s_MachOSectionName, false };
    if(targetTriple.isOSBinFormatELF())
        return { StringLiteralDetail::s_ElfSectionName, true };

    llvm::report_fatal_error(llvm::Twine("Unsupported string-literal target triple: ") + targetTriple.str());
}

[[nodiscard]] bool IsEligibleLiteralName(const llvm::StringRef name)noexcept{
    return name.starts_with(".str") || name.starts_with(".L.str") || name.starts_with("??_C@");
}

[[nodiscard]] bool IsEligibleLinkage(const llvm::GlobalValue::LinkageTypes linkage)noexcept{
    return linkage == llvm::GlobalValue::LinkOnceODRLinkage || linkage == llvm::GlobalValue::InternalLinkage || linkage == llvm::GlobalValue::PrivateLinkage;
}

void SwapBytesByWidth(std::vector<uint8_t> &bytes, const size_t elementBytes)noexcept{
    if(elementBytes <= 1u)
        return;
    for(size_t offset = 0u; offset < bytes.size(); offset += elementBytes)
        std::reverse(bytes.begin() + static_cast<ptrdiff_t>(offset), bytes.begin() + static_cast<ptrdiff_t>(offset + elementBytes));
}

void AppendLittleEndian32(llvm::SmallVectorImpl<uint8_t> &output, const uint32_t value){
    uint8_t bytes[4];
    llvm::support::endian::write32le(bytes, value);
    output.append(std::begin(bytes), std::end(bytes));
}

[[nodiscard]] bool ExtractArrayBytesInTargetOrder(
    const llvm::Constant *initializer,
    const uint64_t elementCount,
    const uint32_t elementBytes,
    const bool targetIsLittleEndian,
    const bool hostIsLittleEndian,
    std::vector<uint8_t> &outBytes
){
    const size_t totalBytes = static_cast<size_t>(elementCount) * elementBytes;
    if(llvm::isa<llvm::ConstantAggregateZero>(initializer)){
        outBytes.assign(totalBytes, 0u);
        return true;
    }

    if(const auto *constantDataArray = llvm::dyn_cast<llvm::ConstantDataArray>(initializer)){
        const llvm::StringRef rawData = constantDataArray->getRawDataValues();
        if(rawData.size() != totalBytes)
            llvm::report_fatal_error("LLVM constant data has an inconsistent byte count");
        outBytes.assign(rawData.bytes_begin(), rawData.bytes_end());
        if(elementBytes > 1u && hostIsLittleEndian != targetIsLittleEndian)
            SwapBytesByWidth(outBytes, elementBytes);
        return true;
    }

    if(const auto *constantArray = llvm::dyn_cast<llvm::ConstantArray>(initializer)){
        outBytes.clear();
        outBytes.reserve(totalBytes);
        for(uint64_t index = 0u; index < elementCount; ++index){
            const auto *element = llvm::dyn_cast_or_null<llvm::ConstantInt>(constantArray->getOperand(static_cast<unsigned>(index)));
            if(!element)
                return false;
            const uint64_t elementValue = element->getZExtValue();
            if(targetIsLittleEndian){
                for(uint32_t byteIndex = 0u; byteIndex < elementBytes; ++byteIndex)
                    outBytes.push_back(static_cast<uint8_t>((elementValue >> (byteIndex * 8u)) & 0xFFu));
            }
            else{
                for(uint32_t byteIndex = elementBytes; byteIndex > 0u; --byteIndex)
                    outBytes.push_back(static_cast<uint8_t>((elementValue >> ((byteIndex - 1u) * 8u)) & 0xFFu));
            }
        }
        return true;
    }

    return false;
}

[[nodiscard]] bool HasTrailingNulTerminator(const std::vector<uint8_t> &bytes, const uint32_t elementBytes)noexcept{
    if(bytes.size() < elementBytes)
        return false;
    const size_t tailStart = bytes.size() - elementBytes;
    for(size_t byteIndex = tailStart; byteIndex < bytes.size(); ++byteIndex){
        if(bytes[byteIndex] != 0u)
            return false;
    }
    return true;
}

[[nodiscard]] std::string FormatDigestRecordName(const std::array<uint8_t, 32> &digest){
    static constexpr char s_HexDigits[] = "0123456789abcdef";
    std::string name(StringLiteralDetail::s_RecordNamePrefix);
    name.reserve(name.size() + digest.size() * 2u);
    for(const uint8_t byteValue : digest){
        name.push_back(s_HexDigits[(byteValue >> 4u) & 0x0Fu]);
        name.push_back(s_HexDigits[byteValue & 0x0Fu]);
    }
    return name;
}

struct LiteralCandidate{
    llvm::GlobalVariable *globalVariable = nullptr;
    llvm::ArrayType *arrayType = nullptr;
    llvm::IntegerType *elementType = nullptr;
    std::vector<uint8_t> rawBytes;
    uint32_t elementBytes = 0u;
    uint64_t alignment = 0u;
};

struct LiteralPoolKey{
    std::vector<uint8_t> rawBytes;
    uint32_t elementBytes = 0u;
    uint64_t alignment = 0u;

    [[nodiscard]] bool operator<(const LiteralPoolKey &other)const noexcept{
        if(elementBytes != other.elementBytes)
            return elementBytes < other.elementBytes;
        if(alignment != other.alignment)
            return alignment < other.alignment;
        return rawBytes < other.rawBytes;
    }
};

[[nodiscard]] bool TryBuildLiteralCandidate(
    const llvm::DataLayout &dataLayout,
    const bool targetIsLittleEndian,
    const bool hostIsLittleEndian,
    llvm::GlobalVariable *globalVariable,
    LiteralCandidate &outCandidate
){
    auto *arrayType = llvm::dyn_cast<llvm::ArrayType>(globalVariable->getValueType());
    if(!arrayType)
        return false;

    auto *elementType = llvm::dyn_cast<llvm::IntegerType>(arrayType->getElementType());
    if(!elementType)
        return false;

    const unsigned elementBits = elementType->getBitWidth();
    if(elementBits != 8u && elementBits != 16u && elementBits != 32u)
        return false;

    if(!IsEligibleLiteralName(globalVariable->getName()))
        return false;
    if(!globalVariable->isConstant())
        return false;
    if(globalVariable->getUnnamedAddr() != llvm::GlobalValue::UnnamedAddr::Global)
        return false;
    if(!IsEligibleLinkage(globalVariable->getLinkage()) || globalVariable->getDLLStorageClass() != llvm::GlobalValue::DefaultStorageClass)
        return false;
    if(globalVariable->isThreadLocal() || globalVariable->isExternallyInitialized())
        return false;
    if(globalVariable->getAddressSpace() != 0u)
        return false;
    if(globalVariable->hasSection())
        return false;
    if(!globalVariable->hasInitializer())
        return false;

    const uint64_t elementCount = arrayType->getNumElements();
    const uint32_t elementBytes = elementBits / 8u;
    if(elementCount == 0u)
        return false;
    if(elementCount > StringLiteralDetail::s_MaxRecordBytes / elementBytes)
        llvm::report_fatal_error("Literal byte count exceeds the current record contract");

    std::vector<uint8_t> rawBytes;
    if(!ExtractArrayBytesInTargetOrder(globalVariable->getInitializer(), elementCount, elementBytes, targetIsLittleEndian, hostIsLittleEndian, rawBytes))
        return false;
    if(!HasTrailingNulTerminator(rawBytes, elementBytes))
        return false;

    const uint64_t alignment = std::max<uint64_t>({
        globalVariable->getAlign().valueOrOne().value(),
        dataLayout.getABITypeAlign(arrayType).value(),
        StringLiteralDetail::s_RecordMinAlignment
    });
    if(!llvm::isPowerOf2_64(alignment))
        llvm::report_fatal_error("Literal alignment is not a power of two");

    outCandidate.globalVariable = globalVariable;
    outCandidate.arrayType = arrayType;
    outCandidate.elementType = elementType;
    outCandidate.rawBytes = std::move(rawBytes);
    outCandidate.elementBytes = elementBytes;
    outCandidate.alignment = alignment;
    return true;
}

[[nodiscard]] llvm::Constant *EmitPooledLiteralRecord(
    llvm::Module &module,
    const llvm::DataLayout &dataLayout,
    const LiteralCandidate &candidate,
    const TargetSectionFormat &sectionFormat,
    const bool targetIsLittleEndian,
    const bool hostIsLittleEndian
){
    llvm::LLVMContext &context = module.getContext();

    llvm::SmallVector<uint8_t, 128> hashInput;
    hashInput.reserve(candidate.rawBytes.size() + 8u);
    hashInput.append(candidate.rawBytes.begin(), candidate.rawBytes.end());
    AppendLittleEndian32(hashInput, candidate.elementBytes);
    AppendLittleEndian32(hashInput, static_cast<uint32_t>(candidate.alignment));
    const std::array<uint8_t, 32> digest = llvm::SHA256::hash(hashInput);

    const std::string recordName = FormatDigestRecordName(digest);
    if(module.getNamedGlobal(recordName))
        llvm::report_fatal_error(llvm::Twine("Input module already defines reserved literal record ") + recordName);

    uint64_t seed = llvm::support::endian::read64le(digest.data());
    if(seed == 0u)
        seed = 1u;

    const uint64_t payloadOffset = llvm::alignTo(StringLiteralDetail::s_RecordHeaderBytes, candidate.alignment);
    const uint64_t stride = llvm::alignTo(payloadOffset + candidate.rawBytes.size(), candidate.alignment);
    if(stride > StringLiteralDetail::s_MaxRecordBytes)
        llvm::report_fatal_error("Literal record stride exceeds the current record contract");

    std::vector<uint8_t> encodedBytes(candidate.rawBytes.size());
    for(size_t index = 0u; index < candidate.rawBytes.size(); ++index)
        encodedBytes[index] = candidate.rawBytes[index] ^ StringLiteralDetail::ComputeMaskByte(seed, index);
    if(candidate.elementBytes > 1u && hostIsLittleEndian != targetIsLittleEndian)
        SwapBytesByWidth(encodedBytes, candidate.elementBytes);

    llvm::Type *const byteType = llvm::Type::getInt8Ty(context);
    llvm::Type *const int32Type = llvm::Type::getInt32Ty(context);
    llvm::Type *const int64Type = llvm::Type::getInt64Ty(context);
    llvm::ArrayType *const prefixType = llvm::ArrayType::get(byteType, payloadOffset - StringLiteralDetail::s_RecordHeaderBytes);
    llvm::ArrayType *const tailType = llvm::ArrayType::get(byteType, stride - payloadOffset - candidate.rawBytes.size());

    llvm::StructType *const recordType = llvm::StructType::get(
        context,
        { int32Type, int32Type, int32Type, int32Type, int64Type, prefixType, candidate.arrayType, tailType },
        true
    );
    if(dataLayout.getTypeAllocSize(recordType) != stride)
        llvm::report_fatal_error("Packed LLVM record layout differs from its declared stride");

    const uint64_t elementCount = candidate.rawBytes.size() / candidate.elementBytes;
    const llvm::StringRef encodedView(reinterpret_cast<const char *>(encodedBytes.data()), encodedBytes.size());
    llvm::Constant *const encodedPayload = llvm::ConstantDataArray::getRaw(encodedView, elementCount, candidate.elementType);

    llvm::Constant *const recordInitializer = llvm::ConstantStruct::get(
        recordType,
        {
            llvm::ConstantInt::get(int32Type, StringLiteralDetail::s_RecordMagic),
            llvm::ConstantInt::get(int32Type, candidate.rawBytes.size()),
            llvm::ConstantInt::get(int32Type, payloadOffset),
            llvm::ConstantInt::get(int32Type, stride),
            llvm::ConstantInt::get(int64Type, seed),
            llvm::Constant::getNullValue(prefixType),
            encodedPayload,
            llvm::Constant::getNullValue(tailType)
        });

    auto *recordGlobal = new llvm::GlobalVariable(
        module,
        recordType,
        false,
        llvm::GlobalValue::WeakODRLinkage,
        recordInitializer,
        recordName
    );
    recordGlobal->setVisibility(llvm::GlobalValue::HiddenVisibility);
    recordGlobal->setAlignment(llvm::Align(candidate.alignment));
    recordGlobal->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Global);
    recordGlobal->setSection(sectionFormat.sectionName);
    if(sectionFormat.useComdat){
        llvm::Comdat *const comdat = module.getOrInsertComdat(recordName);
        comdat->setSelectionKind(llvm::Comdat::Any);
        recordGlobal->setComdat(comdat);
    }

    llvm::Constant *const zeroIndex = llvm::ConstantInt::get(int32Type, 0u);
    llvm::Constant *const payloadFieldIndex = llvm::ConstantInt::get(int32Type, StringLiteralDetail::s_RecordPayloadFieldIndex);
    llvm::Constant *const indices[] = { zeroIndex, payloadFieldIndex };
    return llvm::ConstantExpr::getInBoundsGetElementPtr(recordType, recordGlobal, indices);
}


class StringLiteralObfuscationPass final : public llvm::PassInfoMixin<StringLiteralObfuscationPass>{
public:
    llvm::PreservedAnalyses run(llvm::Module &module, llvm::ModuleAnalysisManager &){
        if(module.getDataLayoutStr().empty())
            llvm::report_fatal_error("Literal transformation requires an explicit target data layout");

        const TargetSectionFormat sectionFormat = ResolveTargetSectionFormat(module.getTargetTriple());
        const llvm::DataLayout &dataLayout = module.getDataLayout();
        const bool targetIsLittleEndian = dataLayout.isLittleEndian();
        const bool hostIsLittleEndian = (llvm::endianness::native == llvm::endianness::little);

        llvm::SmallVector<llvm::GlobalValue *, 16> usedGlobals;
        llvm::collectUsedGlobalVariables(module, usedGlobals, false);
        llvm::collectUsedGlobalVariables(module, usedGlobals, true);
        llvm::SmallPtrSet<const llvm::GlobalValue *, 32> retainedGlobals(usedGlobals.begin(), usedGlobals.end());

        llvm::SmallVector<llvm::GlobalVariable *, 64> globalsToVisit;
        for(llvm::GlobalVariable &globalVariable : module.globals())
            globalsToVisit.push_back(&globalVariable);

        std::map<LiteralPoolKey, llvm::Constant *> pooledRecords;
        bool changed = false;
        for(llvm::GlobalVariable *globalVariable : globalsToVisit){
            if(retainedGlobals.contains(globalVariable))
                continue;

            LiteralCandidate candidate;
            if(!TryBuildLiteralCandidate(dataLayout, targetIsLittleEndian, hostIsLittleEndian, globalVariable, candidate))
                continue;

            LiteralPoolKey poolKey{ candidate.rawBytes, candidate.elementBytes, candidate.alignment };
            llvm::Constant *payloadPointer = nullptr;
            const auto recordIt = pooledRecords.find(poolKey);
            if(recordIt != pooledRecords.end()){
                payloadPointer = recordIt->second;
            }
            else{
                payloadPointer = EmitPooledLiteralRecord(module, dataLayout, candidate, sectionFormat, targetIsLittleEndian, hostIsLittleEndian);
                pooledRecords.emplace(std::move(poolKey), payloadPointer);
            }

            globalVariable->replaceAllUsesWith(payloadPointer);
            globalVariable->eraseFromParent();
            changed = true;
        }

        if(!changed)
            return llvm::PreservedAnalyses::all();

        if(llvm::verifyModule(module, &llvm::errs()))
            llvm::report_fatal_error("StringLiteralObfuscationPass produced invalid LLVM IR");
        return llvm::PreservedAnalyses::none();
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


extern "C" LLVM_ABI_NOT_EXPORTED ::llvm::PassPluginLibraryInfo LLVM_ATTRIBUTE_WEAK llvmGetPassPluginInfo(){
    return {
        LLVM_PLUGIN_API_VERSION,
        "NwbStringLiteralPass",
        "1.0",
        [](llvm::PassBuilder &passBuilder){
            passBuilder.registerOptimizerLastEPCallback(
                [](llvm::ModulePassManager &modulePassManager, llvm::OptimizationLevel, llvm::ThinOrFullLTOPhase ltoPhase){
                    if(ltoPhase == llvm::ThinOrFullLTOPhase::ThinLTOPreLink || ltoPhase == llvm::ThinOrFullLTOPhase::FullLTOPreLink)
                        return;
                    modulePassManager.addPass(__hidden_string_literal_pass::StringLiteralObfuscationPass());
                });
            passBuilder.registerPipelineParsingCallback(
                [](llvm::StringRef name, llvm::ModulePassManager &modulePassManager, llvm::ArrayRef<llvm::PassBuilder::PipelineElement>){
                    if(name == "nwb-obfuscate-string-literals"){
                        modulePassManager.addPass(__hidden_string_literal_pass::StringLiteralObfuscationPass());
                        return true;
                    }
                    return false;
                });
        }
    };
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

