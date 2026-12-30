// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace BuiltinTableDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Array<BuiltinObjectTypeInfo, 33> s_BuiltinObjectTypes = {{
        { .adhdName = "String", .cppExportName = "AString", .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isStringLike = true, .isStringSwitch = true, .isNonThreadSafeContainer = true, .isNwbMapKey = true, .isCopyMoveConstructible = true, .isAssignable = true, .formatArgWrapKind = 1u },
        { .adhdName = "StringView", .cppExportName = "AStringView", .byteSize = 16u, .byteAlign = 8u, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isBorrowView = true, .isSingleValueCtor = true, .emitsBraceFieldInit = true, .isStringLike = true, .isStringSwitch = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "PlatformStringView", .cppExportName = "::TStringView", .requiredHeader = "<global/basic_string.h>", .byteSize = 16u, .byteAlign = 8u, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isBorrowView = true, .emitsBraceFieldInit = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "CompactString", .cppExportName = "ACompactString", .byteSize = 256u, .byteAlign = 1u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isBinarySerializable = true, .isStringLike = true, .isStringSwitch = true, .isNwbMapKey = true, .isCopyMoveConstructible = true, .isAssignable = true, .formatArgWrapKind = 1u },
        { .adhdName = "GpuVariantString", .cppExportName = "::GpuVariantString", .requiredHeader = "<global/gpu_span.h>", .byteSize = 512u, .byteAlign = 2u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isStringLike = true, .isStringSwitch = true, .isCopyMoveConstructible = true, .isAssignable = true, .formatArgWrapKind = 1u },
        { .adhdName = "Name", .byteSize = 8u, .byteAlign = 8u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isBinarySerializable = true, .isSingleValueCtor = true, .isStringSwitch = true, .isNwbMapKey = true, .isCopyMoveConstructible = true, .isAssignable = true, .formatArgWrapKind = 3u },
        { .adhdName = "Path", .cppExportName = "::Path", .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSingleValueCtor = true, .isStringSwitch = true, .isNonThreadSafeContainer = true, .isNwbMapKey = true, .arenaCtorMode = ArenaCtorMode::First, .isCopyMoveConstructible = true, .isAssignable = true, .formatArgWrapKind = 2u },
        { .adhdName = "TimerDelta", .cppExportName = "::TimerDelta", .byteSize = 8u, .byteAlign = 8u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isSingleValueCtor = true, .isStringSwitch = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "GpuSampler", .cppExportName = "::GpuSampler", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isSingleValueCtor = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "GpuSamplerComparison", .cppExportName = "::GpuSamplerComparison", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isSingleValueCtor = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "GpuCpuSampler", .cppExportName = "::GpuCpuSampler", .requiredHeader = "<global/gpu_span.h>", .byteSize = 32u, .byteAlign = 4u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "GpuCpuSamplerComparison", .cppExportName = "::GpuCpuSamplerComparison", .requiredHeader = "<global/gpu_span.h>", .byteSize = 32u, .byteAlign = 4u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "GpuRawBuffer", .cppExportName = "::GpuRawBuffer", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isSingleValueCtor = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "GpuRWRawBuffer", .cppExportName = "::GpuRWRawBuffer", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isSingleValueCtor = true, .isNonThreadSafeContainer = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "GpuDualRawBuffer", .cppExportName = "::GpuDualRawBuffer", .requiredHeader = "<global/gpu_span.h>", .byteSize = 40u, .byteAlign = 8u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isNonThreadSafeContainer = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "GpuDualCoherenceState", .cppExportName = "::GpuDualCoherenceState", .requiredHeader = "<global/gpu_span.h>", .byteSize = 1u, .byteAlign = 1u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "GpuAccelStruct", .cppExportName = "::GpuAccelStruct", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isSingleValueCtor = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "GpuCpuAccelTriangle", .cppExportName = "::GpuCpuAccelTriangle", .requiredHeader = "<global/gpu_span.h>", .byteSize = 156u, .byteAlign = 4u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "GpuCpuAccelStruct", .cppExportName = "::GpuCpuAccelStruct", .requiredHeader = "<global/gpu_span.h>", .byteSize = 16u, .byteAlign = 8u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isNonThreadSafeContainer = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "GpuDualAccelStruct", .cppExportName = "::GpuDualAccelStruct", .requiredHeader = "<global/gpu_span.h>", .byteSize = 24u, .byteAlign = 8u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isSmallValue = true, .isNonThreadSafeContainer = true, .isCopyMoveConstructible = true, .isAssignable = true },
        { .adhdName = "GpuCpuBindlessTable", .cppExportName = "::GpuCpuBindlessTable", .requiredHeader = "<global/gpu_span.h>", .byteSize = 0u, .byteAlign = 8u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .isNonThreadSafeContainer = true },
        { .adhdName = "GpuCpuBindlessScope", .cppExportName = "::GpuCpuBindlessScope", .requiredHeader = "<global/gpu_span.h>", .byteSize = 8u, .byteAlign = 8u, .isSingleValueCtor = true },
        { .adhdName = "ByteAddressBuffer", .cppExportName = "ByteAddressBuffer", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isAssignable = true, .isShaderOnly = true },
        { .adhdName = "RWByteAddressBuffer", .cppExportName = "RWByteAddressBuffer", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isAssignable = true, .isShaderOnly = true },
        { .adhdName = "SamplerState", .cppExportName = "SamplerState", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isAssignable = true, .isShaderOnly = true },
        { .adhdName = "SamplerComparisonState", .cppExportName = "SamplerComparisonState", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isAssignable = true, .isShaderOnly = true },
        { .adhdName = "RaytracingAccelerationStructure", .cppExportName = "RaytracingAccelerationStructure", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isAssignable = true, .isShaderOnly = true },
        { .adhdName = "RayDesc", .cppExportName = "::GpuCpuRayDesc", .slangExportName = "RayDesc", .requiredHeader = "<global/gpu_span.h>", .byteSize = 32u, .byteAlign = 4u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .emitsBraceFieldInit = true, .isCopyMoveConstructible = true, .isAssignable = true, .isShaderOnly = true },
        { .adhdName = "BuiltInTriangleIntersectionAttributes", .cppExportName = "BuiltInTriangleIntersectionAttributes", .byteSize = 8u, .byteAlign = 4u, .isSelfDefaulted = true, .isNothrowDefaultConstructible = true, .emitsBraceFieldInit = true, .isCopyMoveConstructible = true, .isAssignable = true, .isShaderOnly = true },
        { .adhdName = "HitObject", .cppExportName = "HitObject", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isAssignable = true, .isShaderOnly = true },
        { .adhdName = "Std430DataLayout", .cppExportName = "Std430DataLayout", .byteSize = 1u, .byteAlign = 1u, .isCopyMoveConstructible = true, .isAssignable = true, .isShaderOnly = true },
        { .adhdName = "Std140DataLayout", .cppExportName = "Std140DataLayout", .byteSize = 1u, .byteAlign = 1u, .isCopyMoveConstructible = true, .isAssignable = true, .isShaderOnly = true },
        { .adhdName = "ScalarDataLayout", .cppExportName = "ScalarDataLayout", .byteSize = 1u, .byteAlign = 1u, .isCopyMoveConstructible = true, .isAssignable = true, .isShaderOnly = true },
}};

inline constexpr Array<BuiltinEnumInfo, 2> s_BuiltinShaderEnums = {{
        { .adhdName = "CoopVecMatrixLayout", .cppTypeName = "CoopVecMatrixLayout", .cppScopeName = "CoopVecMatrixLayout", .byteSize = 4u, .byteAlign = 4u, .isShaderOnly = true },
        { .adhdName = "CoopVecComponentType", .cppTypeName = "CoopVecComponentType", .cppScopeName = "CoopVecComponentType", .byteSize = 4u, .byteAlign = 4u, .isShaderOnly = true },
}};

inline constexpr Array<BuiltinEnumEntryInfo, 19> s_BuiltinShaderEnumEntries = {{
        { .adhdEnumName = "CoopVecMatrixLayout", .entryName = "RowMajor" },
        { .adhdEnumName = "CoopVecMatrixLayout", .entryName = "ColumnMajor" },
        { .adhdEnumName = "CoopVecMatrixLayout", .entryName = "InferencingOptimal" },
        { .adhdEnumName = "CoopVecMatrixLayout", .entryName = "TrainingOptimal" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "FloatE4M3" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "FloatE5M2" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "Float16" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "Float32" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "Float64" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "SignedInt8" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "SignedInt16" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "SignedInt32" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "SignedInt64" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "SignedInt8Packed" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "UnsignedInt8" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "UnsignedInt16" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "UnsignedInt32" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "UnsignedInt64" },
        { .adhdEnumName = "CoopVecComponentType", .entryName = "UnsignedInt8Packed" },
}};

inline constexpr Array<BuiltinGenericTypeInfo, 81> s_BuiltinGenericTypes = {{
        { .adhdName = "Vector", .reflectedLinearKind = ReflectedLinearKind::DynamicBack, .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNonThreadSafeContainer = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "ParallelVector", .reflectedLinearKind = ReflectedLinearKind::DynamicBack, .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "ForwardList", .reflectedLinearKind = ReflectedLinearKind::ForwardList, .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNonThreadSafeContainer = true, .isNonRandomAccessContainer = true, .isCopyMoveConstructible = true },
        { .adhdName = "List", .reflectedLinearKind = ReflectedLinearKind::DynamicBack, .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNonThreadSafeContainer = true, .isNonRandomAccessContainer = true, .isCopyMoveConstructible = true },
        { .adhdName = "Deque", .reflectedLinearKind = ReflectedLinearKind::DynamicBack, .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNonThreadSafeContainer = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "Set", .reflectedLinearKind = ReflectedLinearKind::Set, .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNonThreadSafeContainer = true, .isNonRandomAccessContainer = true, .isCopyMoveConstructible = true },
        { .adhdName = "HashSet", .reflectedLinearKind = ReflectedLinearKind::Set, .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNonThreadSafeContainer = true, .isNonRandomAccessContainer = true, .isCopyMoveConstructible = true },
        { .adhdName = "ParallelHashSet", .reflectedLinearKind = ReflectedLinearKind::Set, .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNonRandomAccessContainer = true, .isCopyMoveConstructible = true },
        { .adhdName = "Map", .paramKind = GenericParamKind::TwoType, .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNonThreadSafeContainer = true, .isNonRandomAccessContainer = true, .isReflectedMap = true, .isCopyMoveConstructible = true },
        { .adhdName = "HashMap", .cppExportName = "::AdhdHashMap", .paramKind = GenericParamKind::TwoType, .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNonThreadSafeContainer = true, .isNonRandomAccessContainer = true, .isReflectedMap = true, .isCopyMoveConstructible = true },
        { .adhdName = "ParallelHashMap", .paramKind = GenericParamKind::TwoType, .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNonRandomAccessContainer = true, .isReflectedMap = true, .isCopyMoveConstructible = true },
        { .adhdName = "Queue", .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNonThreadSafeContainer = true, .isNonRandomAccessContainer = true, .isCopyMoveConstructible = true },
        { .adhdName = "ParallelQueue", .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNonRandomAccessContainer = true },
        { .adhdName = "ParallelBlockQueue", .paramKind = GenericParamKind::TypeAndCount, .byteSize = 32u, .byteAlign = 8u, .isArenaBacked = true, .isSelfDefaulted = true, .isNonRandomAccessContainer = true, .emitsFirstTypeArgOnlyInCpp = true },
        { .adhdName = "Array", .paramKind = GenericParamKind::TypeAndCount, .inlineLayoutKind = InlineLayoutKind::Array, .reflectedLinearKind = ReflectedLinearKind::FixedArray, .isSelfDefaulted = true, .isBinarySerializable = true, .emitsBraceFieldInit = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "FixedVector", .paramKind = GenericParamKind::TypeAndCount, .inlineLayoutKind = InlineLayoutKind::FixedVector, .reflectedLinearKind = ReflectedLinearKind::FixedVector, .isSelfDefaulted = true, .isBinarySerializable = true, .isNonThreadSafeContainer = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "Span", .byteSize = 16u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isBorrowView = true, .emitsBraceFieldInit = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuSpan", .cppExportName = "::GpuSpan", .requiredHeader = "<global/gpu_span.h>", .byteSize = 12u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isNonThreadSafeContainer = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuDualSpan", .cppExportName = "::GpuDualSpan", .requiredHeader = "<global/gpu_span.h>", .byteSize = 48u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isNonThreadSafeContainer = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuDualBuffer", .cppExportName = "::GpuDualBuffer", .requiredHeader = "<global/gpu_span.h>", .byteSize = 40u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isNonThreadSafeContainer = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuDualTextureCube", .cppExportName = "::GpuDualTextureCube", .requiredHeader = "<global/gpu_span.h>", .byteSize = 56u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isNonThreadSafeContainer = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuCpuTexture2D", .cppExportName = "::GpuCpuTexture2D", .requiredHeader = "<global/gpu_span.h>", .byteSize = 48u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuCpuTexture3D", .cppExportName = "::GpuCpuTexture3D", .requiredHeader = "<global/gpu_span.h>", .byteSize = 56u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuCpuTexture2DArray", .cppExportName = "::GpuCpuTexture2DArray", .requiredHeader = "<global/gpu_span.h>", .byteSize = 56u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuCpuTextureCube", .cppExportName = "::GpuCpuTextureCube", .requiredHeader = "<global/gpu_span.h>", .byteSize = 48u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuCpuTexture1D", .cppExportName = "::GpuCpuTexture1D", .requiredHeader = "<global/gpu_span.h>", .byteSize = 40u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuCpuTexture2DMS", .cppExportName = "::GpuCpuTexture2DMS", .requiredHeader = "<global/gpu_span.h>", .byteSize = 32u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuCpuTextureCubeArray", .cppExportName = "::GpuCpuTextureCubeArray", .requiredHeader = "<global/gpu_span.h>", .byteSize = 48u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuCpuPtr", .cppExportName = "::GpuCpuPtr", .requiredHeader = "<global/gpu_span.h>", .byteSize = 32u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuBuffer", .cppExportName = "::GpuBuffer", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isNonThreadSafeContainer = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "Ptr", .cppExportName = "::GpuPtr", .requiredHeader = "<global/gpu_span.h>", .byteSize = 8u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuConstant", .cppExportName = "::GpuConstant", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuTexture2D", .cppExportName = "::GpuTexture2D", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuRWTexture2D", .cppExportName = "::GpuRWTexture2D", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isNonThreadSafeContainer = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuTexture3D", .cppExportName = "::GpuTexture3D", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuRWTexture3D", .cppExportName = "::GpuRWTexture3D", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isNonThreadSafeContainer = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuTexture2DArray", .cppExportName = "::GpuTexture2DArray", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuRWTexture2DArray", .cppExportName = "::GpuRWTexture2DArray", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isNonThreadSafeContainer = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuTextureCube", .cppExportName = "::GpuTextureCube", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuTexture1D", .cppExportName = "::GpuTexture1D", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuRWTexture1D", .cppExportName = "::GpuRWTexture1D", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isNonThreadSafeContainer = true, .isIndexableSequence = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuTexture2DMS", .cppExportName = "::GpuTexture2DMS", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isCopyMoveConstructible = true },
        { .adhdName = "GpuTextureCubeArray", .cppExportName = "::GpuTextureCubeArray", .requiredHeader = "<global/gpu_span.h>", .byteSize = 4u, .byteAlign = 4u, .isSelfDefaulted = true, .isSmallValue = true, .isSingleValueCtor = true, .isCopyMoveConstructible = true },
        { .adhdName = "Optional", .inlineLayoutKind = InlineLayoutKind::Optional, .isSelfDefaulted = true, .isBinarySerializable = true, .isSingleValueCtor = true, .isCopyMoveConstructible = true },
        { .adhdName = "Atomic", .inlineLayoutKind = InlineLayoutKind::Atomic },
        { .adhdName = "Expected", .paramKind = GenericParamKind::OneOrTwoType, .inlineLayoutKind = InlineLayoutKind::Expected, .isBinarySerializable = true, .isCopyMoveConstructible = true },
        { .adhdName = "PlanReservation", .cppExportName = "::PlanReservationBase", .requiredHeader = "<global/plan_reservation.h>", .paramKind = GenericParamKind::TwoType, .isSelfDefaulted = true, .isCopyMoveConstructible = true, .isMoveOnly = true },
        { .adhdName = "CompressedPair", .cppExportName = "::CompressedPair", .paramKind = GenericParamKind::TwoType, .isSelfDefaulted = true, .isCopyMoveConstructible = true },
        { .adhdName = "FixedIndexMap", .cppExportName = "::FixedIndexMap", .requiredHeader = "<global/fixed_index_map.h>", .byteSize = 40u, .byteAlign = 8u, .isArenaBacked = true, .isNonThreadSafeContainer = true, .isNonRandomAccessContainer = true, .arenaFirstInCtor = true },
        { .adhdName = "RefCountPtr", .cppExportName = "::RefCountPtr", .byteSize = 8u, .byteAlign = 8u, .isSelfDefaulted = true, .isSmallValue = true, .isCopyMoveConstructible = true },
        { .adhdName = "UniquePtr", .cppExportName = "::UniquePtr", .byteSize = 8u, .byteAlign = 8u, .isSelfDefaulted = true, .isCopyMoveConstructible = true, .isMoveOnly = true },
        { .adhdName = "NotNullUniquePtr", .cppExportName = "::NotNullUniquePtr", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isMoveOnly = true },
        { .adhdName = "Shared", .cppExportName = "::NWB::Core::Alloc::Shared", .requiredHeader = "<core/alloc/shared.h>", .byteSize = 16u, .byteAlign = 8u, .isSelfDefaulted = true, .isCopyMoveConstructible = true },
        { .adhdName = "AssetRef", .cppExportName = "::NWB::Core::Assets::AssetRef", .byteSize = 8u, .byteAlign = 8u, .isSelfDefaulted = true, .isBinarySerializable = true, .isAssetHandle = true, .isCopyMoveConstructible = true },
        { .adhdName = "ComponentPool", .cppExportName = "::NWB::Core::ECS::ComponentPool", .requiredHeader = "<core/ecs/component.h>", .byteAlign = 8u, .isNonThreadSafeContainer = true, .isNonRandomAccessContainer = true },
        { .adhdName = "TypedAsset", .cppExportName = "::NWB::Core::Assets::TypedAsset", .requiredHeader = "<core/assets/module.h>", .byteAlign = 8u },
        { .adhdName = "AssetCodec", .cppExportName = "::NWB::Core::Assets::AssetCodec", .requiredHeader = "<core/assets/module.h>", .byteSize = 8u, .byteAlign = 8u, .isSelfDefaulted = true },
        { .adhdName = "ConstantBuffer", .cppExportName = "ConstantBuffer", .paramKind = GenericParamKind::OneOrTwoType, .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "StructuredBuffer", .cppExportName = "StructuredBuffer", .paramKind = GenericParamKind::OneOrTwoType, .byteSize = 8u, .byteAlign = 8u, .isIndexableSequence = true, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "RWStructuredBuffer", .cppExportName = "RWStructuredBuffer", .paramKind = GenericParamKind::OneOrTwoType, .byteSize = 8u, .byteAlign = 8u, .isIndexableSequence = true, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "Texture2D", .cppExportName = "Texture2D", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "Texture2DArray", .cppExportName = "Texture2DArray", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "Texture3D", .cppExportName = "Texture3D", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "TextureCube", .cppExportName = "TextureCube", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "Texture1D", .cppExportName = "Texture1D", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "Texture2DMS", .cppExportName = "Texture2DMS", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "TextureCubeArray", .cppExportName = "TextureCubeArray", .byteSize = 8u, .byteAlign = 8u, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "RWTexture2D", .cppExportName = "RWTexture2D", .byteSize = 8u, .byteAlign = 8u, .isIndexableSequence = true, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "RWTexture2DArray", .cppExportName = "RWTexture2DArray", .byteSize = 8u, .byteAlign = 8u, .isIndexableSequence = true, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "RWTexture3D", .cppExportName = "RWTexture3D", .byteSize = 8u, .byteAlign = 8u, .isIndexableSequence = true, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "RWTexture1D", .cppExportName = "RWTexture1D", .byteSize = 8u, .byteAlign = 8u, .isIndexableSequence = true, .isCopyMoveConstructible = true, .isShaderOnly = true },
        { .adhdName = "RayQuery", .cppExportName = "::GpuCpuRayQuery", .slangExportName = "RayQuery", .requiredHeader = "<global/gpu_span.h>", .paramKind = GenericParamKind::SingleConst, .byteSize = 8u, .byteAlign = 8u, .isSelfDefaulted = true, .isShaderOnly = true },
        { .adhdName = "OutputVertices", .cppExportName = "OutputVertices", .paramKind = GenericParamKind::TypeAndCount, .byteSize = 8u, .byteAlign = 8u, .isIndexableSequence = true, .isShaderOnly = true },
        { .adhdName = "OutputIndices", .cppExportName = "OutputIndices", .paramKind = GenericParamKind::TypeAndCount, .byteSize = 8u, .byteAlign = 8u, .isIndexableSequence = true, .isShaderOnly = true },
        { .adhdName = "OutputPrimitives", .cppExportName = "OutputPrimitives", .paramKind = GenericParamKind::TypeAndCount, .byteSize = 8u, .byteAlign = 8u, .isIndexableSequence = true, .isShaderOnly = true },
        { .adhdName = "InputPatch", .cppExportName = "InputPatch", .paramKind = GenericParamKind::TypeAndCount, .byteSize = 8u, .byteAlign = 8u, .isIndexableSequence = true, .isShaderOnly = true },
        { .adhdName = "OutputPatch", .cppExportName = "OutputPatch", .paramKind = GenericParamKind::TypeAndCount, .byteSize = 8u, .byteAlign = 8u, .isIndexableSequence = true, .isShaderOnly = true },
        { .adhdName = "PointStream", .cppExportName = "PointStream", .byteSize = 8u, .byteAlign = 8u, .isShaderOnly = true },
        { .adhdName = "LineStream", .cppExportName = "LineStream", .byteSize = 8u, .byteAlign = 8u, .isShaderOnly = true },
        { .adhdName = "TriangleStream", .cppExportName = "TriangleStream", .byteSize = 8u, .byteAlign = 8u, .isShaderOnly = true },
        { .adhdName = "CoopVec", .cppExportName = "CoopVec", .paramKind = GenericParamKind::TypeAndCount, .byteSize = 8u, .byteAlign = 8u, .isSelfDefaulted = true, .isIndexableSequence = true, .isCopyMoveConstructible = true, .isShaderOnly = true },
}};

inline constexpr Array<BuiltinNonCopyableBaseInterfaceInfo, 3> s_NonCopyableBaseInterfaces = {{
        { .ifaceName = "NoCopy", .cppExportName = "::NoCopy" },
        { .ifaceName = "MoveOnly", .cppExportName = "::MoveOnly", .allowsMove = true },
        { .ifaceName = "Core::Assets::IAsset", .cppExportName = "Core::Assets::IAsset" },
}};

inline constexpr Array<PointerLikeGenericTypeEntry, 11> s_PointerLikeGenericTypes = {{
        { .adhdName = "UniquePtr", .allowsInterfaceArg = true, .isSmartPtrDeref = true },
        { .adhdName = "NotNullUniquePtr", .allowsInterfaceArg = true, .isSmartPtrDeref = true },
        { .adhdName = "RefCountPtr", .allowsInterfaceArg = true, .isSmartPtrDeref = true },
        { .adhdName = "Shared", .allowsInterfaceArg = true, .isSmartPtrDeref = true },
        { .adhdName = "AssetRef", .allowsInterfaceArg = true },
        { .adhdName = "TypedAsset", .allowsInterfaceArg = true },
        { .adhdName = "AssetCodec", .allowsInterfaceArg = true },
        { .adhdName = "AssetFamilyTypes", .allowsInterfaceArg = true },
        { .adhdName = "TypedAssetRegistration", .allowsInterfaceArg = true },
        { .adhdName = "FamilyAssetCodec", .allowsInterfaceArg = true },
        { .adhdName = "FamilyMemberAssetCodec", .allowsInterfaceArg = true },
}};

inline constexpr Array<MStringView, 1> s_LiteralConstObjectTypeNames = {{
        "Name",
}};

inline constexpr Array<BuiltinFormatArgWrapInfo, 3> s_FormatArgWraps = {{
        { .wrapKindId = static_cast<u8>(1u), .cppPrefix = "::AStringView(", .cppSuffix = ")" },
        { .wrapKindId = static_cast<u8>(2u), .wrapInDiagnosticFormat = true, .cppPrefix = "::PathToString<char>(", .cppSuffix = ")" },
        { .wrapKindId = static_cast<u8>(3u), .cppPrefix = "(", .cppSuffix = ").resolvedText()" },
}};

inline constexpr Array<BuiltinBinaryHashTypeInfo, 2> s_BuiltinBinaryHashTypes = {{
        { .adhdName = "Name" },
        { .adhdName = "AssetRef", .memberSuffix = ".virtualPath" },
}};

inline constexpr Array<BuiltinNwbValueTypeInfo, 7> s_BuiltinNwbValueTypes = {{
        { .adhdName = "b8", .nwbCheckMethod = ".isInteger()", .nwbAccessorMethod = ".asInteger()", .valuePrefix = "(", .valueSuffix = " != 0)", .directFieldPrefix = "__f->isInteger()) this->", .directFieldSuffix = " = (__f->asInteger() != 0);\r\n", .optionalFieldPrefix = "__f->isInteger()) this->", .optionalFieldSuffix = " = (__f->asInteger() != 0);\r\n" },
        { .adhdName = "String", .nwbCheckMethod = ".isString()", .nwbAccessorMethod = ".asString()", .valuePrefix = "AString<::ArenaBase>(", .valueSuffix = ", __adhd_nwb_arena)", .directFieldPrefix = "__f->isString()) this->", .directFieldSuffix = ".assign(__f->asString());\r\n", .optionalFieldPrefix = "__f->isString()) this->", .optionalFieldSuffix = " = AString<::ArenaBase>(__f->asString(), __adhd_nwb_arena);\r\n" },
        { .adhdName = "CompactString", .nwbCheckMethod = ".isString()", .nwbAccessorMethod = ".asString()", .valuePrefix = "ACompactString(", .valueSuffix = ")", .directFieldPrefix = "__f->isString()) this->", .directFieldSuffix = ".assign(__f->asString());\r\n", .optionalFieldPrefix = "__f->isString()) this->", .optionalFieldSuffix = " = ACompactString(__f->asString());\r\n" },
        { .adhdName = "Path", .nwbCheckMethod = ".isString()", .nwbAccessorMethod = ".asString()", .valuePrefix = "::Path<::ArenaBase>(__adhd_nwb_arena, ", .valueSuffix = ")", .directFieldPrefix = "__f->isString()) this->", .directFieldSuffix = " = __f->asString();\r\n", .optionalFieldPrefix = "__f->isString()) this->", .optionalFieldSuffix = " = ::Path<::ArenaBase>(__adhd_nwb_arena, __f->asString());\r\n" },
        { .adhdName = "Name", .nwbCheckMethod = ".isString()", .nwbAccessorMethod = ".asString()", .valuePrefix = "::Name::FromText(", .valueSuffix = ").value_or(::Name{})", .directFieldPrefix = "__f->isString()){ if(const auto __name = ::Name::FromText(__f->asString())) this->", .directFieldSuffix = " = *__name; }\r\n", .optionalFieldPrefix = "__f->isString()){ if(const auto __name = ::Name::FromText(__f->asString())) this->", .optionalFieldSuffix = " = *__name; }\r\n", .requiresNameAdmission = true },
        { .adhdName = "EntityID", .nwbCheckMethod = ".isInteger()", .nwbAccessorMethod = ".asInteger()", .valuePrefix = "::NWB::Core::ECS::EntityID(static_cast<u32>(", .valueSuffix = "))", .directFieldPrefix = "__f->isInteger()) this->", .directFieldSuffix = " = ::NWB::Core::ECS::EntityID(static_cast<u32>(__f->asInteger()));\r\n", .optionalFieldPrefix = "__f->isInteger()) this->", .optionalFieldSuffix = " = ::NWB::Core::ECS::EntityID(static_cast<u32>(__f->asInteger()));\r\n" },
        { .adhdName = "AssetRef", .nwbCheckMethod = ".isString()", .nwbAccessorMethod = ".asString()", .valuePrefix = "{::Name::FromText(", .valueSuffix = ").value_or(::Name{})}", .directFieldPrefix = "__f->isString()){ if(const auto __name = ::Name::FromText(__f->asString())) this->", .directFieldSuffix = ".virtualPath = *__name; }\r\n", .optionalFieldPrefix = "__f->isString()){ if(const auto __name = ::Name::FromText(__f->asString())) this->", .optionalFieldSuffix = " = {*__name}; }\r\n", .requiresNameAdmission = true },
}};

inline constexpr Array<BuiltinImplicitConversionInfo, 6> s_BuiltinImplicitConversions = {{
        { .fromTypeName = "String", .toTypeName = "StringView" },
        { .fromTypeName = "CompactString", .toTypeName = "StringView" },
        { .fromTypeName = "GpuVariantString", .toTypeName = "StringView" },
        { .fromTypeName = "Vector", .toTypeName = "Span", .propagatesFirstTypeArg = true },
        { .fromTypeName = "Array", .toTypeName = "Span", .propagatesFirstTypeArg = true },
        { .fromTypeName = "FixedVector", .toTypeName = "Span", .propagatesFirstTypeArg = true },
}};

inline constexpr Array<BuiltinUnalignedVectorInfo, 38> s_BuiltinUnalignedVectorTypes = {{
        { .adhdName = "f16x2", .cppExportName = "Half2", .laneScalarType = "f16", .lanes = 2u, .byteSize = 4u, .byteAlign = 2u, .isHalfFloat = true },
        { .adhdName = "f16x3", .cppExportName = "Half3", .laneScalarType = "f16", .lanes = 3u, .byteSize = 6u, .byteAlign = 2u, .isHalfFloat = true },
        { .adhdName = "f16x4", .cppExportName = "Half4", .laneScalarType = "f16", .lanes = 4u, .altCtorArity = 2u, .byteSize = 8u, .byteAlign = 2u, .isHalfFloat = true },
        { .adhdName = "i8x2", .cppExportName = "Char2", .laneScalarType = "i8", .lanes = 2u, .byteSize = 2u, .byteAlign = 1u },
        { .adhdName = "i8x3", .cppExportName = "Char3", .laneScalarType = "i8", .lanes = 3u, .byteSize = 3u, .byteAlign = 1u },
        { .adhdName = "i8x4", .cppExportName = "Char4", .laneScalarType = "i8", .lanes = 4u, .altCtorArity = 2u, .byteSize = 4u, .byteAlign = 1u },
        { .adhdName = "u8x2", .cppExportName = "UChar2", .laneScalarType = "u8", .lanes = 2u, .byteSize = 2u, .byteAlign = 1u },
        { .adhdName = "u8x3", .cppExportName = "UChar3", .laneScalarType = "u8", .lanes = 3u, .byteSize = 3u, .byteAlign = 1u },
        { .adhdName = "u8x4", .cppExportName = "UChar4", .laneScalarType = "u8", .lanes = 4u, .altCtorArity = 2u, .byteSize = 4u, .byteAlign = 1u },
        { .adhdName = "i16x2", .cppExportName = "Short2", .laneScalarType = "i16", .lanes = 2u, .byteSize = 4u, .byteAlign = 2u },
        { .adhdName = "i16x3", .cppExportName = "Short3", .laneScalarType = "i16", .lanes = 3u, .byteSize = 6u, .byteAlign = 2u },
        { .adhdName = "i16x4", .cppExportName = "Short4", .laneScalarType = "i16", .lanes = 4u, .altCtorArity = 2u, .byteSize = 8u, .byteAlign = 2u },
        { .adhdName = "u16x2", .cppExportName = "UShort2", .laneScalarType = "u16", .lanes = 2u, .byteSize = 4u, .byteAlign = 2u },
        { .adhdName = "u16x3", .cppExportName = "UShort3", .laneScalarType = "u16", .lanes = 3u, .byteSize = 6u, .byteAlign = 2u },
        { .adhdName = "u16x4", .cppExportName = "UShort4", .laneScalarType = "u16", .lanes = 4u, .altCtorArity = 2u, .byteSize = 8u, .byteAlign = 2u },
        { .adhdName = "b8x2", .cppExportName = "Bool2", .laneScalarType = "b8", .lanes = 2u, .byteSize = 2u, .byteAlign = 1u },
        { .adhdName = "b8x3", .cppExportName = "Bool3", .laneScalarType = "b8", .lanes = 3u, .byteSize = 3u, .byteAlign = 1u },
        { .adhdName = "b8x4", .cppExportName = "Bool4", .laneScalarType = "b8", .lanes = 4u, .altCtorArity = 2u, .byteSize = 4u, .byteAlign = 1u },
        { .adhdName = "f16x2u", .cppExportName = "Half2U", .laneScalarType = "u16", .lanes = 2u, .byteSize = 4u, .byteAlign = 4u, .isHalfFloat = true },
        { .adhdName = "f16x4u", .cppExportName = "Half4U", .laneScalarType = "u16", .lanes = 4u, .altCtorArity = 2u, .byteSize = 8u, .byteAlign = 4u, .isHalfFloat = true },
        { .adhdName = "f32x2u", .cppExportName = "Float2U", .laneScalarType = "f32", .lanes = 2u, .byteSize = 8u, .byteAlign = 4u },
        { .adhdName = "f32x3u", .cppExportName = "Float3U", .laneScalarType = "f32", .lanes = 3u, .byteSize = 12u, .byteAlign = 4u },
        { .adhdName = "f32x4u", .cppExportName = "Float4U", .laneScalarType = "f32", .lanes = 4u, .byteSize = 16u, .byteAlign = 4u },
        { .adhdName = "i32x2u", .cppExportName = "Int2U", .laneScalarType = "i32", .lanes = 2u, .byteSize = 8u, .byteAlign = 4u },
        { .adhdName = "i32x3u", .cppExportName = "Int3U", .laneScalarType = "i32", .lanes = 3u, .byteSize = 12u, .byteAlign = 4u },
        { .adhdName = "i32x4u", .cppExportName = "Int4U", .laneScalarType = "i32", .lanes = 4u, .byteSize = 16u, .byteAlign = 4u },
        { .adhdName = "u32x2u", .cppExportName = "UInt2U", .laneScalarType = "u32", .lanes = 2u, .byteSize = 8u, .byteAlign = 4u },
        { .adhdName = "u32x3u", .cppExportName = "UInt3U", .laneScalarType = "u32", .lanes = 3u, .byteSize = 12u, .byteAlign = 4u },
        { .adhdName = "u32x4u", .cppExportName = "UInt4U", .laneScalarType = "u32", .lanes = 4u, .byteSize = 16u, .byteAlign = 4u },
        { .adhdName = "f64x2u", .cppExportName = "Double2U", .laneScalarType = "f64", .lanes = 2u, .byteSize = 16u, .byteAlign = 8u },
        { .adhdName = "f64x3u", .cppExportName = "Double3U", .laneScalarType = "f64", .lanes = 3u, .byteSize = 24u, .byteAlign = 8u },
        { .adhdName = "f64x4u", .cppExportName = "Double4U", .laneScalarType = "f64", .lanes = 4u, .byteSize = 32u, .byteAlign = 8u },
        { .adhdName = "i64x2u", .cppExportName = "Int64x2U", .laneScalarType = "i64", .lanes = 2u, .byteSize = 16u, .byteAlign = 8u },
        { .adhdName = "i64x3u", .cppExportName = "Int64x3U", .laneScalarType = "i64", .lanes = 3u, .byteSize = 24u, .byteAlign = 8u },
        { .adhdName = "i64x4u", .cppExportName = "Int64x4U", .laneScalarType = "i64", .lanes = 4u, .byteSize = 32u, .byteAlign = 8u },
        { .adhdName = "u64x2u", .cppExportName = "UInt64x2U", .laneScalarType = "u64", .lanes = 2u, .byteSize = 16u, .byteAlign = 8u },
        { .adhdName = "u64x3u", .cppExportName = "UInt64x3U", .laneScalarType = "u64", .lanes = 3u, .byteSize = 24u, .byteAlign = 8u },
        { .adhdName = "u64x4u", .cppExportName = "UInt64x4U", .laneScalarType = "u64", .lanes = 4u, .byteSize = 32u, .byteAlign = 8u },
}};

inline constexpr Array<BuiltinSimdVectorInfo, 15> s_BuiltinSimdVectorTypes = {{
        { .adhdName = "VectorSingle", .cppExportName = "::SIMDVectorSingle", .xyzScalarType = "f32", .wScalarType = "f32", .regCppType = "::SIMDVectorSingle", .loadCppFunc = "::LoadFloat", .storeCppFunc = "::StoreFloat", .lanes = 4u, .altCtorArity = 3u, .byteSize = 16u, .byteAlign = 16u, .isFloatReg = true },
        { .adhdName = "VectorDouble", .cppExportName = "::SIMDVectorDouble", .xyzScalarType = "f64", .wScalarType = "f64", .regCppType = "::SIMDVectorDouble", .loadCppFunc = "::LoadDouble", .storeCppFunc = "::StoreDouble", .lanes = 4u, .altCtorArity = 3u, .byteSize = 32u, .byteAlign = 32u, .isFloatReg = true, .isDoubleReg = true },
        { .adhdName = "f32x4", .cppExportName = "Float4", .xyzScalarType = "f32", .wScalarType = "f32", .regCppType = "::SIMDVectorSingle", .loadCppFunc = "::LoadFloat", .storeCppFunc = "::StoreFloat", .lanes = 4u, .altCtorArity = 3u, .byteSize = 16u, .byteAlign = 16u, .isFloatReg = true },
        { .adhdName = "i32x4", .cppExportName = "Int4", .xyzScalarType = "i32", .wScalarType = "i32", .regCppType = "::SIMDVectorSingle", .loadCppFunc = "::LoadInt", .storeCppFunc = "::StoreInt", .lanes = 4u, .byteSize = 16u, .byteAlign = 16u, .isIntReg = true, .isSignedInt = true },
        { .adhdName = "u32x4", .cppExportName = "UInt4", .xyzScalarType = "u32", .wScalarType = "u32", .regCppType = "::SIMDVectorSingle", .loadCppFunc = "::LoadInt", .storeCppFunc = "::StoreInt", .lanes = 4u, .byteSize = 16u, .byteAlign = 16u, .isIntReg = true },
        { .adhdName = "f32x3_i32", .cppExportName = "Float3Int", .xyzScalarType = "f32", .wScalarType = "i32", .lanes = 4u, .byteSize = 16u, .byteAlign = 16u, .isMixed = true },
        { .adhdName = "f32x3_u32", .cppExportName = "Float3UInt", .xyzScalarType = "f32", .wScalarType = "u32", .lanes = 4u, .byteSize = 16u, .byteAlign = 16u, .isMixed = true },
        { .adhdName = "f64x2", .cppExportName = "Double2", .xyzScalarType = "f64", .wScalarType = "f64", .regCppType = "::SIMDVectorDouble", .loadCppFunc = "::LoadDouble", .storeCppFunc = "::StoreDouble", .lanes = 2u, .byteSize = 32u, .byteAlign = 32u, .isFloatReg = true, .isDoubleReg = true },
        { .adhdName = "f64x3", .cppExportName = "Double3", .xyzScalarType = "f64", .wScalarType = "f64", .regCppType = "::SIMDVectorDouble", .loadCppFunc = "::LoadDouble", .storeCppFunc = "::StoreDouble", .lanes = 3u, .byteSize = 32u, .byteAlign = 32u, .isFloatReg = true, .isDoubleReg = true },
        { .adhdName = "f64x4", .cppExportName = "Double4", .xyzScalarType = "f64", .wScalarType = "f64", .regCppType = "::SIMDVectorDouble", .loadCppFunc = "::LoadDouble", .storeCppFunc = "::StoreDouble", .lanes = 4u, .altCtorArity = 3u, .byteSize = 32u, .byteAlign = 32u, .isFloatReg = true, .isDoubleReg = true },
        { .adhdName = "i64x4", .cppExportName = "Int64x4", .xyzScalarType = "i64", .wScalarType = "i64", .regCppType = "::SIMDVectorDouble", .loadCppFunc = "::LoadDoubleInt", .storeCppFunc = "::StoreDoubleInt", .lanes = 4u, .byteSize = 32u, .byteAlign = 32u, .isDoubleReg = true, .isIntReg = true, .isSignedInt = true },
        { .adhdName = "u64x4", .cppExportName = "UInt64x4", .xyzScalarType = "u64", .wScalarType = "u64", .regCppType = "::SIMDVectorDouble", .loadCppFunc = "::LoadDoubleInt", .storeCppFunc = "::StoreDoubleInt", .lanes = 4u, .byteSize = 32u, .byteAlign = 32u, .isDoubleReg = true, .isIntReg = true },
        { .adhdName = "f64x3_i64", .cppExportName = "Double3Int", .xyzScalarType = "f64", .wScalarType = "i64", .lanes = 4u, .byteSize = 32u, .byteAlign = 32u, .isDoubleReg = true, .isMixed = true },
        { .adhdName = "f64x3_u64", .cppExportName = "Double3UInt", .xyzScalarType = "f64", .wScalarType = "u64", .lanes = 4u, .byteSize = 32u, .byteAlign = 32u, .isDoubleReg = true, .isMixed = true },
        { .adhdName = "VectorHalf", .cppExportName = "::SIMDVectorHalf", .xyzScalarType = "f16", .wScalarType = "f16", .regCppType = "::SIMDVectorHalf", .lanes = 4u, .altCtorArity = 3u, .byteSize = 8u, .byteAlign = 8u, .isFloatReg = true },
}};

inline constexpr Array<BuiltinSimdMatrixInfo, 13> s_BuiltinSimdMatrixTypes = {{
        { .adhdName = "MatrixSingle", .cppExportName = "::SIMDMatrix", .elemScalarType = "f32", .rowVectorType = "VectorSingle", .regCppType = "::SIMDMatrix", .loadCppFunc = "::LoadFloat", .storeCppFunc = "::StoreFloat", .elemCount = 16u, .byteSize = 64u, .byteAlign = 16u },
        { .adhdName = "MatrixDouble", .cppExportName = "::SIMDMatrixDouble", .elemScalarType = "f64", .rowVectorType = "VectorDouble", .regCppType = "::SIMDMatrixDouble", .loadCppFunc = "::LoadDouble", .storeCppFunc = "::StoreDouble", .elemCount = 16u, .byteSize = 128u, .byteAlign = 32u, .isDoubleReg = true },
        { .adhdName = "f32x3x4", .cppExportName = "Float34", .elemScalarType = "f32", .rowVectorType = "f32x4", .regCppType = "::SIMDMatrix", .loadCppFunc = "::LoadFloat", .storeCppFunc = "::StoreFloat", .elemCount = 12u, .byteSize = 48u, .byteAlign = 16u },
        { .adhdName = "f32x4x4", .cppExportName = "Float44", .elemScalarType = "f32", .rowVectorType = "f32x4", .regCppType = "::SIMDMatrix", .loadCppFunc = "::LoadFloat", .storeCppFunc = "::StoreFloat", .elemCount = 16u, .byteSize = 64u, .byteAlign = 16u },
        { .adhdName = "f64x3x3", .cppExportName = "Double33", .elemScalarType = "f64", .rowVectorType = "f64x3u", .regCppType = "::SIMDMatrixDouble", .loadCppFunc = "::LoadDouble", .storeCppFunc = "::StoreDouble", .elemCount = 9u, .byteSize = 96u, .byteAlign = 32u, .isDoubleReg = true },
        { .adhdName = "f64x3x4", .cppExportName = "Double34", .elemScalarType = "f64", .rowVectorType = "f64x4", .regCppType = "::SIMDMatrixDouble", .loadCppFunc = "::LoadDouble", .storeCppFunc = "::StoreDouble", .elemCount = 12u, .byteSize = 96u, .byteAlign = 32u, .isDoubleReg = true },
        { .adhdName = "f64x4x4", .cppExportName = "Double44", .elemScalarType = "f64", .rowVectorType = "f64x4", .regCppType = "::SIMDMatrixDouble", .loadCppFunc = "::LoadDouble", .storeCppFunc = "::StoreDouble", .elemCount = 16u, .byteSize = 128u, .byteAlign = 32u, .isDoubleReg = true },
        { .adhdName = "f32x3x3u", .cppExportName = "Float33U", .elemScalarType = "f32", .rowVectorType = "f32x3u", .regCppType = "::SIMDMatrix", .loadCppFunc = "::LoadFloat", .storeCppFunc = "::StoreFloat", .elemCount = 9u, .byteSize = 36u, .byteAlign = 4u },
        { .adhdName = "f32x3x4u", .cppExportName = "Float34U", .elemScalarType = "f32", .rowVectorType = "f32x4u", .regCppType = "::SIMDMatrix", .loadCppFunc = "::LoadFloat", .storeCppFunc = "::StoreFloat", .elemCount = 12u, .byteSize = 48u, .byteAlign = 4u },
        { .adhdName = "f32x4x4u", .cppExportName = "Float44U", .elemScalarType = "f32", .rowVectorType = "f32x4u", .regCppType = "::SIMDMatrix", .loadCppFunc = "::LoadFloat", .storeCppFunc = "::StoreFloat", .elemCount = 16u, .byteSize = 64u, .byteAlign = 4u },
        { .adhdName = "f64x3x3u", .cppExportName = "Double33U", .elemScalarType = "f64", .rowVectorType = "f64x3u", .regCppType = "::SIMDMatrixDouble", .loadCppFunc = "::LoadDouble", .storeCppFunc = "::StoreDouble", .elemCount = 9u, .byteSize = 72u, .byteAlign = 8u, .isDoubleReg = true },
        { .adhdName = "f64x3x4u", .cppExportName = "Double34U", .elemScalarType = "f64", .rowVectorType = "f64x4u", .regCppType = "::SIMDMatrixDouble", .loadCppFunc = "::LoadDouble", .storeCppFunc = "::StoreDouble", .elemCount = 12u, .byteSize = 96u, .byteAlign = 8u, .isDoubleReg = true },
        { .adhdName = "f64x4x4u", .cppExportName = "Double44U", .elemScalarType = "f64", .rowVectorType = "f64x4u", .regCppType = "::SIMDMatrixDouble", .loadCppFunc = "::LoadDouble", .storeCppFunc = "::StoreDouble", .elemCount = 16u, .byteSize = 128u, .byteAlign = 8u, .isDoubleReg = true },
}};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename EntryT, usize N>
[[nodiscard]] consteval b8 AreAdhdNamesUnique(const Array<EntryT, N>& table)noexcept{
    for(usize i = 0u; i < N; ++i){
        if(table[i].adhdName.empty())
            return false;
        for(usize j = i + 1u; j < N; ++j){
            if(table[i].adhdName == table[j].adhdName)
                return false;
        }
    }
    return true;
}

template<usize N>
[[nodiscard]] consteval b8 AreObjectTypesValid(const Array<BuiltinObjectTypeInfo, N>& objs)noexcept{
    for(const BuiltinObjectTypeInfo& obj : objs){
        if(obj.byteSize > 0u && obj.byteAlign == 0u)
            return false;
        if(obj.formatArgWrapKind != 0u){
            b8 foundWrap = false;
            for(const BuiltinFormatArgWrapInfo& wrap : s_FormatArgWraps){
                if(wrap.wrapKindId == obj.formatArgWrapKind){
                    foundWrap = true;
                    break;
                }
            }
            if(!foundWrap)
                return false;
        }
        if(obj.isNothrowDefaultConstructible != (!obj.isAbstract && (obj.isSelfDefaulted || obj.isBorrowView)))
            return false;
    }
    return true;
}

static_assert(AreAdhdNamesUnique(s_BuiltinObjectTypes));
static_assert(AreObjectTypesValid(s_BuiltinObjectTypes));
static_assert(AreAdhdNamesUnique(s_BuiltinShaderEnums));
static_assert(AreAdhdNamesUnique(s_BuiltinGenericTypes));
static_assert(AreAdhdNamesUnique(s_BuiltinUnalignedVectorTypes));
static_assert(AreAdhdNamesUnique(s_BuiltinSimdVectorTypes));
static_assert(AreAdhdNamesUnique(s_BuiltinSimdMatrixTypes));


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

