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

[[nodiscard]] TargetSectionFormat ResolveTargetSectionFormat(const llvm::Triple &TargetTriple){
    if(TargetTriple.isOSBinFormatCOFF())
        return { StringLiteralDetail::s_CoffSectionName, true };
    if(TargetTriple.isOSBinFormatMachO())
        return { StringLiteralDetail::s_MachOSectionName, false };
    if(TargetTriple.isOSBinFormatELF())
        return { StringLiteralDetail::s_ElfSectionName, true };

    llvm::report_fatal_error(llvm::Twine("Unsupported string-literal target triple: ") + TargetTriple.str());
}

[[nodiscard]] bool IsEligibleLiteralName(const llvm::StringRef Name)noexcept{
    return Name.starts_with(".str") || Name.starts_with(".L.str") || Name.starts_with("??_C@");
}

[[nodiscard]] bool IsEligibleLinkage(const llvm::GlobalValue::LinkageTypes Linkage)noexcept{
    return Linkage == llvm::GlobalValue::LinkOnceODRLinkage || Linkage == llvm::GlobalValue::InternalLinkage || Linkage == llvm::GlobalValue::PrivateLinkage;
}

void SwapBytesByWidth(std::vector<uint8_t> &Bytes, const size_t Width)noexcept{
    if(Width <= 1u)
        return;
    for(size_t Offset = 0u; Offset < Bytes.size(); Offset += Width)
        std::reverse(Bytes.begin() + static_cast<ptrdiff_t>(Offset), Bytes.begin() + static_cast<ptrdiff_t>(Offset + Width));
}

void AppendLittleEndian32(llvm::SmallVectorImpl<uint8_t> &Out, const uint32_t Value){
    uint8_t Bytes[4];
    llvm::support::endian::write32le(Bytes, Value);
    Out.append(std::begin(Bytes), std::end(Bytes));
}

[[nodiscard]] bool ExtractArrayBytesInTargetOrder(
    const llvm::Constant *Initializer,
    const uint64_t Count,
    const uint32_t Width,
    const bool TargetIsLittleEndian,
    const bool HostIsLittleEndian,
    std::vector<uint8_t> &OutBytes
){
    const size_t TotalBytes = static_cast<size_t>(Count) * Width;
    if(llvm::isa<llvm::ConstantAggregateZero>(Initializer)){
        OutBytes.assign(TotalBytes, 0u);
        return true;
    }

    if(const auto *CDA = llvm::dyn_cast<llvm::ConstantDataArray>(Initializer)){
        const llvm::StringRef RawData = CDA->getRawDataValues();
        if(RawData.size() != TotalBytes)
            llvm::report_fatal_error("LLVM constant data has an inconsistent byte count");
        OutBytes.assign(RawData.bytes_begin(), RawData.bytes_end());
        if(Width > 1u && HostIsLittleEndian != TargetIsLittleEndian)
            SwapBytesByWidth(OutBytes, Width);
        return true;
    }

    if(const auto *CA = llvm::dyn_cast<llvm::ConstantArray>(Initializer)){
        OutBytes.clear();
        OutBytes.reserve(TotalBytes);
        for(uint64_t Index = 0u; Index < Count; ++Index){
            const auto *ElemInt = llvm::dyn_cast_or_null<llvm::ConstantInt>(CA->getOperand(static_cast<unsigned>(Index)));
            if(!ElemInt)
                return false;
            const uint64_t Val = ElemInt->getZExtValue();
            if(TargetIsLittleEndian){
                for(uint32_t B = 0u; B < Width; ++B)
                    OutBytes.push_back(static_cast<uint8_t>((Val >> (B * 8u)) & 0xFFu));
            }
            else{
                for(uint32_t B = Width; B > 0u; --B)
                    OutBytes.push_back(static_cast<uint8_t>((Val >> ((B - 1u) * 8u)) & 0xFFu));
            }
        }
        return true;
    }

    return false;
}

[[nodiscard]] bool HasTrailingNulTerminator(const std::vector<uint8_t> &Bytes, const uint32_t Width)noexcept{
    if(Bytes.size() < Width)
        return false;
    const size_t TailStart = Bytes.size() - Width;
    for(size_t I = TailStart; I < Bytes.size(); ++I){
        if(Bytes[I] != 0u)
            return false;
    }
    return true;
}

[[nodiscard]] std::string FormatDigestRecordName(const std::array<uint8_t, 32> &Digest){
    static constexpr char s_HexDigits[] = "0123456789abcdef";
    std::string Name(StringLiteralDetail::s_RecordNamePrefix);
    Name.reserve(Name.size() + Digest.size() * 2u);
    for(const uint8_t Byte : Digest){
        Name.push_back(s_HexDigits[(Byte >> 4u) & 0x0Fu]);
        Name.push_back(s_HexDigits[Byte & 0x0Fu]);
    }
    return Name;
}

struct LiteralCandidate{
    llvm::GlobalVariable *Global = nullptr;
    llvm::ArrayType *ArrayTy = nullptr;
    llvm::IntegerType *ElementTy = nullptr;
    std::vector<uint8_t> Raw;
    uint32_t Width = 0u;
    uint64_t Alignment = 0u;
};

struct LiteralPoolKey{
    std::vector<uint8_t> Raw;
    uint32_t Width = 0u;
    uint64_t Alignment = 0u;

    [[nodiscard]] bool operator<(const LiteralPoolKey &Other)const noexcept{
        if(Width != Other.Width)
            return Width < Other.Width;
        if(Alignment != Other.Alignment)
            return Alignment < Other.Alignment;
        return Raw < Other.Raw;
    }
};

[[nodiscard]] bool TryBuildLiteralCandidate(
    llvm::GlobalVariable *GV,
    const llvm::DataLayout &DL,
    const bool TargetIsLittleEndian,
    const bool HostIsLittleEndian,
    LiteralCandidate &OutCandidate
){
    auto *ArrayTy = llvm::dyn_cast<llvm::ArrayType>(GV->getValueType());
    if(!ArrayTy)
        return false;

    auto *ElementTy = llvm::dyn_cast<llvm::IntegerType>(ArrayTy->getElementType());
    if(!ElementTy)
        return false;

    const unsigned Bits = ElementTy->getBitWidth();
    if(Bits != 8u && Bits != 16u && Bits != 32u)
        return false;

    if(!IsEligibleLiteralName(GV->getName()))
        return false;
    if(!GV->isConstant())
        return false;
    if(GV->getUnnamedAddr() != llvm::GlobalValue::UnnamedAddr::Global)
        return false;
    if(!IsEligibleLinkage(GV->getLinkage()) || GV->getDLLStorageClass() != llvm::GlobalValue::DefaultStorageClass)
        return false;
    if(GV->isThreadLocal() || GV->isExternallyInitialized())
        return false;
    if(GV->getAddressSpace() != 0u)
        return false;
    if(GV->hasSection())
        return false;
    if(!GV->hasInitializer())
        return false;

    const uint64_t Count = ArrayTy->getNumElements();
    const uint32_t Width = Bits / 8u;
    if(Count == 0u)
        return false;
    if(Count > StringLiteralDetail::s_MaxRecordBytes / Width)
        llvm::report_fatal_error("Literal byte count exceeds the current record contract");

    std::vector<uint8_t> Raw;
    if(!ExtractArrayBytesInTargetOrder(GV->getInitializer(), Count, Width, TargetIsLittleEndian, HostIsLittleEndian, Raw))
        return false;
    if(!HasTrailingNulTerminator(Raw, Width))
        return false;

    const uint64_t Alignment = std::max<uint64_t>({
        GV->getAlign().valueOrOne().value(),
        DL.getABITypeAlign(ArrayTy).value(),
        StringLiteralDetail::s_RecordMinAlignment
    });
    if(!llvm::isPowerOf2_64(Alignment))
        llvm::report_fatal_error("Literal alignment is not a power of two");

    OutCandidate.Global = GV;
    OutCandidate.ArrayTy = ArrayTy;
    OutCandidate.ElementTy = ElementTy;
    OutCandidate.Raw = std::move(Raw);
    OutCandidate.Width = Width;
    OutCandidate.Alignment = Alignment;
    return true;
}

[[nodiscard]] llvm::Constant *EmitPooledLiteralRecord(
    llvm::Module &M,
    const llvm::DataLayout &DL,
    const LiteralCandidate &Candidate,
    const TargetSectionFormat &Format,
    const bool TargetIsLittleEndian,
    const bool HostIsLittleEndian
){
    llvm::LLVMContext &Ctx = M.getContext();

    llvm::SmallVector<uint8_t, 128> HashInput;
    HashInput.reserve(Candidate.Raw.size() + 8u);
    HashInput.append(Candidate.Raw.begin(), Candidate.Raw.end());
    AppendLittleEndian32(HashInput, Candidate.Width);
    AppendLittleEndian32(HashInput, static_cast<uint32_t>(Candidate.Alignment));
    const std::array<uint8_t, 32> Digest = llvm::SHA256::hash(HashInput);

    const std::string RecordName = FormatDigestRecordName(Digest);
    if(M.getNamedGlobal(RecordName))
        llvm::report_fatal_error(llvm::Twine("Input module already defines reserved literal record ") + RecordName);

    uint64_t Seed = llvm::support::endian::read64le(Digest.data());
    if(Seed == 0u)
        Seed = 1u;

    const uint64_t PayloadOffset = llvm::alignTo(StringLiteralDetail::s_RecordHeaderBytes, Candidate.Alignment);
    const uint64_t Stride = llvm::alignTo(PayloadOffset + Candidate.Raw.size(), Candidate.Alignment);
    if(Stride > StringLiteralDetail::s_MaxRecordBytes)
        llvm::report_fatal_error("Literal record stride exceeds the current record contract");

    std::vector<uint8_t> Encoded(Candidate.Raw.size());
    for(size_t Index = 0u; Index < Candidate.Raw.size(); ++Index)
        Encoded[Index] = Candidate.Raw[Index] ^ StringLiteralDetail::ComputeMaskByte(Seed, Index);
    if(Candidate.Width > 1u && HostIsLittleEndian != TargetIsLittleEndian)
        SwapBytesByWidth(Encoded, Candidate.Width);

    llvm::Type *const I8Ty = llvm::Type::getInt8Ty(Ctx);
    llvm::Type *const I32Ty = llvm::Type::getInt32Ty(Ctx);
    llvm::Type *const I64Ty = llvm::Type::getInt64Ty(Ctx);
    llvm::ArrayType *const PrefixTy = llvm::ArrayType::get(I8Ty, PayloadOffset - StringLiteralDetail::s_RecordHeaderBytes);
    llvm::ArrayType *const TailTy = llvm::ArrayType::get(I8Ty, Stride - PayloadOffset - Candidate.Raw.size());

    llvm::StructType *const RecordTy = llvm::StructType::get(
        Ctx,
        { I32Ty, I32Ty, I32Ty, I32Ty, I64Ty, PrefixTy, Candidate.ArrayTy, TailTy },
        true
    );
    if(DL.getTypeAllocSize(RecordTy) != Stride)
        llvm::report_fatal_error("Packed LLVM record layout differs from its declared stride");

    const uint64_t NumElements = Candidate.Raw.size() / Candidate.Width;
    const llvm::StringRef EncodedRef(reinterpret_cast<const char *>(Encoded.data()), Encoded.size());
    llvm::Constant *const EncodedPayload = llvm::ConstantDataArray::getRaw(EncodedRef, NumElements, Candidate.ElementTy);

    llvm::Constant *const InitStruct = llvm::ConstantStruct::get(
        RecordTy,
        {
            llvm::ConstantInt::get(I32Ty, StringLiteralDetail::s_RecordMagic),
            llvm::ConstantInt::get(I32Ty, Candidate.Raw.size()),
            llvm::ConstantInt::get(I32Ty, PayloadOffset),
            llvm::ConstantInt::get(I32Ty, Stride),
            llvm::ConstantInt::get(I64Ty, Seed),
            llvm::Constant::getNullValue(PrefixTy),
            EncodedPayload,
            llvm::Constant::getNullValue(TailTy)
        });

    auto *RecordGV = new llvm::GlobalVariable(
        M,
        RecordTy,
        false,
        llvm::GlobalValue::WeakODRLinkage,
        InitStruct,
        RecordName
    );
    RecordGV->setVisibility(llvm::GlobalValue::HiddenVisibility);
    RecordGV->setAlignment(llvm::Align(Candidate.Alignment));
    RecordGV->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Global);
    RecordGV->setSection(Format.sectionName);
    if(Format.useComdat){
        llvm::Comdat *const ComdatObj = M.getOrInsertComdat(RecordName);
        ComdatObj->setSelectionKind(llvm::Comdat::Any);
        RecordGV->setComdat(ComdatObj);
    }

    llvm::Constant *const Zero32 = llvm::ConstantInt::get(I32Ty, 0u);
    llvm::Constant *const PayloadIdx32 = llvm::ConstantInt::get(I32Ty, StringLiteralDetail::s_RecordPayloadFieldIndex);
    llvm::Constant *const Indices[] = { Zero32, PayloadIdx32 };
    return llvm::ConstantExpr::getInBoundsGetElementPtr(RecordTy, RecordGV, Indices);
}


class StringLiteralObfuscationPass final : public llvm::PassInfoMixin<StringLiteralObfuscationPass>{
public:
    llvm::PreservedAnalyses run(llvm::Module &M, llvm::ModuleAnalysisManager &){
        if(M.getDataLayoutStr().empty())
            llvm::report_fatal_error("Literal transformation requires an explicit target data layout");

        const TargetSectionFormat Format = ResolveTargetSectionFormat(M.getTargetTriple());
        const llvm::DataLayout &DL = M.getDataLayout();
        const bool TargetIsLittleEndian = DL.isLittleEndian();
        const bool HostIsLittleEndian = (llvm::endianness::native == llvm::endianness::little);

        llvm::SmallVector<llvm::GlobalValue *, 16> UsedGlobals;
        llvm::collectUsedGlobalVariables(M, UsedGlobals, false);
        llvm::collectUsedGlobalVariables(M, UsedGlobals, true);
        llvm::SmallPtrSet<const llvm::GlobalValue *, 32> RetainedGlobals(UsedGlobals.begin(), UsedGlobals.end());

        llvm::SmallVector<llvm::GlobalVariable *, 64> GlobalsToVisit;
        for(llvm::GlobalVariable &GV : M.globals())
            GlobalsToVisit.push_back(&GV);

        std::map<LiteralPoolKey, llvm::Constant *> PooledRecords;
        bool Changed = false;
        for(llvm::GlobalVariable *GV : GlobalsToVisit){
            if(RetainedGlobals.contains(GV))
                continue;

            LiteralCandidate Candidate;
            if(!TryBuildLiteralCandidate(GV, DL, TargetIsLittleEndian, HostIsLittleEndian, Candidate))
                continue;

            LiteralPoolKey Key{ Candidate.Raw, Candidate.Width, Candidate.Alignment };
            llvm::Constant *PayloadPtr = nullptr;
            const auto It = PooledRecords.find(Key);
            if(It != PooledRecords.end()){
                PayloadPtr = It->second;
            }
            else{
                PayloadPtr = EmitPooledLiteralRecord(M, DL, Candidate, Format, TargetIsLittleEndian, HostIsLittleEndian);
                PooledRecords.emplace(std::move(Key), PayloadPtr);
            }

            GV->replaceAllUsesWith(PayloadPtr);
            GV->eraseFromParent();
            Changed = true;
        }

        if(!Changed)
            return llvm::PreservedAnalyses::all();

        if(llvm::verifyModule(M, &llvm::errs()))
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
        [](llvm::PassBuilder &PB){
            PB.registerOptimizerLastEPCallback(
                [](llvm::ModulePassManager &MPM, llvm::OptimizationLevel, llvm::ThinOrFullLTOPhase Phase){
                    if(Phase == llvm::ThinOrFullLTOPhase::ThinLTOPreLink || Phase == llvm::ThinOrFullLTOPhase::FullLTOPreLink)
                        return;
                    MPM.addPass(__hidden_string_literal_pass::StringLiteralObfuscationPass());
                });
            PB.registerPipelineParsingCallback(
                [](llvm::StringRef Name, llvm::ModulePassManager &MPM, llvm::ArrayRef<llvm::PassBuilder::PipelineElement>){
                    if(Name == "nwb-obfuscate-string-literals"){
                        MPM.addPass(__hidden_string_literal_pass::StringLiteralObfuscationPass());
                        return true;
                    }
                    return false;
                });
        }
    };
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

