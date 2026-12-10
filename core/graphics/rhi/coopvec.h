// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "command.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace CooperativeVectorDataType{
    enum Enum : u8{
        UInt8,
        SInt8,
        UInt8Packed,
        SInt8Packed,
        UInt16,
        SInt16,
        UInt32,
        SInt32,
        UInt64,
        SInt64,
        FloatE4M3,
        FloatE5M2,
        Float16,
        BFloat16,
        Float32,
        Float64,
    };
};

namespace CooperativeVectorMatrixLayout{
    enum Enum : u8{
        RowMajor,
        ColumnMajor,
        InferencingOptimal,
        TrainingOptimal,
    };
};

struct CooperativeVectorMatMulFormatCombo{
    CooperativeVectorDataType::Enum inputType;
    CooperativeVectorDataType::Enum inputInterpretation;
    CooperativeVectorDataType::Enum matrixInterpretation;
    CooperativeVectorDataType::Enum biasInterpretation;
    CooperativeVectorDataType::Enum outputType;
    b8 transposeSupported;
};

struct CooperativeVectorDeviceFeatures{
    GraphicsVector<CooperativeVectorMatMulFormatCombo> matMulFormats;

    b8 trainingFloat16 = false;

    b8 trainingFloat32 = false;


public:
    explicit CooperativeVectorDeviceFeatures(GraphicsArena& arena)noexcept
        : matMulFormats(arena)
    {}
};

struct CooperativeVectorMatrixLayoutDesc{
    Buffer* buffer = nullptr;

    u64 offset = 0;

    usize size = 0;

    usize stride = 0;

    CooperativeVectorDataType::Enum type = CooperativeVectorDataType::UInt8;

    CooperativeVectorMatrixLayout::Enum layout = CooperativeVectorMatrixLayout::RowMajor;


public:
    constexpr CooperativeVectorMatrixLayoutDesc& setBuffer(Buffer& value)noexcept{ buffer = &value; return *this; }
    constexpr CooperativeVectorMatrixLayoutDesc& setOffset(u64 value)noexcept{ offset = value; return *this; }
    constexpr CooperativeVectorMatrixLayoutDesc& setSize(usize value)noexcept{ size = value; return *this; }
    constexpr CooperativeVectorMatrixLayoutDesc& setStride(usize value)noexcept{ stride = value; return *this; }
    constexpr CooperativeVectorMatrixLayoutDesc& setType(CooperativeVectorDataType::Enum value)noexcept{ type = value; return *this; }
    constexpr CooperativeVectorMatrixLayoutDesc& setLayout(CooperativeVectorMatrixLayout::Enum value)noexcept{ layout = value; return *this; }
};

struct CooperativeVectorConvertMatrixLayoutDesc{
    CooperativeVectorMatrixLayoutDesc src;
    CooperativeVectorMatrixLayoutDesc dst;

    u32 numRows = 0;
    u32 numColumns = 0;
};

usize GetCooperativeVectorDataTypeSize(CooperativeVectorDataType::Enum type)noexcept;

[[nodiscard]] Expected<usize> GetCooperativeVectorOptimalMatrixStride(CooperativeVectorDataType::Enum type, CooperativeVectorMatrixLayout::Enum layout, u32 rows, u32 columns)noexcept;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

