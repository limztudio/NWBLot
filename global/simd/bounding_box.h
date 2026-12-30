// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../expected.h"
#include "matrix.h"
#include "collision_detail_ray.h"
#include "collision_detail_volume.h"
#include "collision_plane.h"
#include "collision_sdf.h"
#include "collision_aabb.h"
#include "collision_triangle.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "bounding_sphere_types.h"
#include "bounding_box_types.h"
#include "bounding_oriented_box_types.h"
#include "bounding_frustum_types.h"
#include "bounding_corners.h"
#include "bounding_frustum_tests.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void FOUNDATION_SIMD_CALL BoundingBox::TransformBoxValue(SIMDVectorSingle boxCenter, SIMDVectorSingle boxExtents, const SIMDMatrix& matrix, SIMDVectorSingle& outCenter, SIMDVectorSingle& outExtents)noexcept{
    const SIMDMatrix columns = MatrixTranspose(matrix);
    const SIMDVectorSingle c = VectorAndInt(boxCenter, s_SIMDMask3);
    const SIMDVectorSingle e = VectorAndInt(VectorAbs(boxExtents), s_SIMDMask3);
    outCenter = VectorAndInt(VectorMultiplyAdd(columns.v[0], VectorSplatX(c), VectorMultiplyAdd(columns.v[1], VectorSplatY(c), VectorMultiplyAdd(columns.v[2], VectorSplatZ(c), columns.v[3]))), s_SIMDMask3);
    outExtents = VectorAndInt(VectorMultiplyAdd(VectorAbs(columns.v[0]), VectorSplatX(e), VectorMultiplyAdd(VectorAbs(columns.v[1]), VectorSplatY(e), VectorMultiply(VectorAbs(columns.v[2]), VectorSplatZ(e)))), s_SIMDMask3);
}

inline void FOUNDATION_SIMD_CALL BoundingBox::TransformBoxValue(SIMDVectorSingle boxCenter, SIMDVectorSingle boxExtents, f32 scale, SIMDVectorSingle rotation, SIMDVectorSingle translation, SIMDVectorSingle& outCenter, SIMDVectorSingle& outExtents)noexcept{
    const SIMDVectorSingle scaleVector = VectorReplicate(scale);
    outCenter = VectorAndInt(VectorAdd(Vector3Rotate(VectorMultiply(VectorAndInt(boxCenter, s_SIMDMask3), scaleVector), rotation), translation), s_SIMDMask3);
    const SIMDVectorSingle absExtents = VectorAndInt(VectorAbs(VectorMultiply(boxExtents, scaleVector)), s_SIMDMask3);
    const SIMDVectorSingle axis0 = Vector3Rotate(s_SIMDIdentityR0, rotation);
    const SIMDVectorSingle axis1 = Vector3Rotate(s_SIMDIdentityR1, rotation);
    const SIMDVectorSingle axis2 = Vector3Rotate(s_SIMDIdentityR2, rotation);
    outExtents = VectorAndInt(VectorMultiplyAdd(VectorAbs(axis0), VectorSplatX(absExtents), VectorMultiplyAdd(VectorAbs(axis1), VectorSplatY(absExtents), VectorMultiply(VectorAbs(axis2), VectorSplatZ(absExtents)))), s_SIMDMask3);
}

inline void FOUNDATION_SIMD_CALL BoundingDoubleBox::TransformBoxValue(SIMDVectorDouble boxCenter, SIMDVectorDouble boxExtents, const SIMDMatrixDouble& matrix, SIMDVectorDouble& outCenter, SIMDVectorDouble& outExtents)noexcept{
    const SIMDMatrixDouble columns = MatrixDoubleTranspose(matrix);
    const SIMDVectorDouble c = VectorDoubleAndInt(boxCenter, s_DoubleSIMDMask3);
    const SIMDVectorDouble e = VectorDoubleAndInt(VectorDoubleAbs(boxExtents), s_DoubleSIMDMask3);
    outCenter = VectorDoubleAndInt(VectorDoubleMultiplyAdd(columns.v[0], VectorDoubleSplatX(c), VectorDoubleMultiplyAdd(columns.v[1], VectorDoubleSplatY(c), VectorDoubleMultiplyAdd(columns.v[2], VectorDoubleSplatZ(c), columns.v[3]))), s_DoubleSIMDMask3);
    outExtents = VectorDoubleAndInt(
        VectorDoubleMultiplyAdd(VectorDoubleAbs(columns.v[0]), VectorDoubleSplatX(e), VectorDoubleMultiplyAdd(VectorDoubleAbs(columns.v[1]), VectorDoubleSplatY(e), VectorDoubleMultiply(VectorDoubleAbs(columns.v[2]), VectorDoubleSplatZ(e)))),
        s_DoubleSIMDMask3
    );
}

inline void FOUNDATION_SIMD_CALL BoundingDoubleBox::TransformBoxValue(
    SIMDVectorDouble boxCenter,
    SIMDVectorDouble boxExtents,
    f64 scale,
    SIMDVectorDouble rotation,
    SIMDVectorDouble translation,
    SIMDVectorDouble& outCenter,
    SIMDVectorDouble& outExtents
)noexcept{
    const SIMDVectorDouble scaleVector = VectorDoubleReplicate(scale);
    outCenter = VectorDoubleAndInt(VectorDoubleAdd(VectorDouble3Rotate(VectorDoubleMultiply(VectorDoubleAndInt(boxCenter, s_DoubleSIMDMask3), scaleVector), rotation), translation), s_DoubleSIMDMask3);
    const SIMDVectorDouble absExtents = VectorDoubleAndInt(VectorDoubleAbs(VectorDoubleMultiply(boxExtents, scaleVector)), s_DoubleSIMDMask3);
    const SIMDVectorDouble axis0 = VectorDouble3Rotate(s_DoubleSIMDIdentityR0, rotation);
    const SIMDVectorDouble axis1 = VectorDouble3Rotate(s_DoubleSIMDIdentityR1, rotation);
    const SIMDVectorDouble axis2 = VectorDouble3Rotate(s_DoubleSIMDIdentityR2, rotation);
    outExtents = VectorDoubleAndInt(
        VectorDoubleMultiplyAdd(VectorDoubleAbs(axis0), VectorDoubleSplatX(absExtents), VectorDoubleMultiplyAdd(VectorDoubleAbs(axis1), VectorDoubleSplatY(absExtents), VectorDoubleMultiply(VectorDoubleAbs(axis2), VectorDoubleSplatZ(absExtents)))),
        s_DoubleSIMDMask3
    );
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingBox::ContainsPointValue(SIMDVectorSingle boxCenter, SIMDVectorSingle boxExtents, SIMDVectorSingle point)noexcept{
    SIMDVectorSingle minBounds{};
    SIMDVectorSingle maxBounds{};
    CollisionDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    return Vector3GreaterOrEqual(point, minBounds) && Vector3LessOrEqual(point, maxBounds) ? ContainmentType::Contains : ContainmentType::Disjoint;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleBox::ContainsPointValue(SIMDVectorDouble boxCenter, SIMDVectorDouble boxExtents, SIMDVectorDouble point)noexcept{
    SIMDVectorDouble minBounds{};
    SIMDVectorDouble maxBounds{};
    CollisionDoubleDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    return VectorDouble3GreaterOrEqual(point, minBounds) && VectorDouble3LessOrEqual(point, maxBounds) ? ContainmentType::Contains : ContainmentType::Disjoint;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingBox::ContainsTriangleValue(SIMDVectorSingle boxCenter, SIMDVectorSingle boxExtents, SIMDVectorSingle v0, SIMDVectorSingle v1, SIMDVectorSingle v2)noexcept{
    SIMDVectorSingle minBounds{};
    SIMDVectorSingle maxBounds{};
    CollisionDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    if(
        !CollisionDetail::Vector3AnyTrue(VectorOrInt(VectorLess(v0, minBounds), VectorGreater(v0, maxBounds)))
        && !CollisionDetail::Vector3AnyTrue(VectorOrInt(VectorLess(v1, minBounds), VectorGreater(v1, maxBounds)))
        && !CollisionDetail::Vector3AnyTrue(VectorOrInt(VectorLess(v2, minBounds), VectorGreater(v2, maxBounds)))
    )
        return ContainmentType::Contains;
    return IntersectsTriangleValue(boxCenter, boxExtents, v0, v1, v2) ? ContainmentType::Intersects : ContainmentType::Disjoint;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleBox::ContainsTriangleValue(SIMDVectorDouble boxCenter, SIMDVectorDouble boxExtents, SIMDVectorDouble v0, SIMDVectorDouble v1, SIMDVectorDouble v2)noexcept{
    SIMDVectorDouble minBounds{};
    SIMDVectorDouble maxBounds{};
    CollisionDoubleDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    if(
        !CollisionDoubleDetail::VectorDouble3AnyTrue(VectorDoubleOrInt(VectorDoubleLess(v0, minBounds), VectorDoubleGreater(v0, maxBounds)))
        && !CollisionDoubleDetail::VectorDouble3AnyTrue(VectorDoubleOrInt(VectorDoubleLess(v1, minBounds), VectorDoubleGreater(v1, maxBounds)))
        && !CollisionDoubleDetail::VectorDouble3AnyTrue(VectorDoubleOrInt(VectorDoubleLess(v2, minBounds), VectorDoubleGreater(v2, maxBounds)))
    )
        return ContainmentType::Contains;
    return IntersectsTriangleValue(boxCenter, boxExtents, v0, v1, v2) ? ContainmentType::Intersects : ContainmentType::Disjoint;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingBox::IntersectsTriangleValue(SIMDVectorSingle boxCenter, SIMDVectorSingle boxExtents, SIMDVectorSingle v0, SIMDVectorSingle v1, SIMDVectorSingle v2)noexcept{
    SIMDVectorSingle minBounds{};
    SIMDVectorSingle maxBounds{};
    CollisionDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    return CollisionDetail::TriangleAabbOverlap(v0, v1, v2, minBounds, maxBounds);
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingDoubleBox::IntersectsTriangleValue(SIMDVectorDouble boxCenter, SIMDVectorDouble boxExtents, SIMDVectorDouble v0, SIMDVectorDouble v1, SIMDVectorDouble v2)noexcept{
    SIMDVectorDouble minBounds{};
    SIMDVectorDouble maxBounds{};
    CollisionDoubleDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    return CollisionDoubleDetail::TriangleAabbOverlap(v0, v1, v2, minBounds, maxBounds);
}

[[nodiscard]] inline PlaneIntersectionType::Enum FOUNDATION_SIMD_CALL BoundingBox::IntersectsPlaneValue(SIMDVectorSingle boxCenter, SIMDVectorSingle boxExtents, SIMDVectorSingle plane)noexcept{
    SIMDVectorSingle outside{};
    SIMDVectorSingle inside{};
    CollisionDetail::FastIntersectAxisAlignedBoxPlane(boxCenter, boxExtents, plane, outside, inside);
    if(CollisionDetail::Vector4AllTrue(inside))
        return PlaneIntersectionType::Front;
    if(CollisionDetail::Vector4AllTrue(outside))
        return PlaneIntersectionType::Back;
    return PlaneIntersectionType::Intersecting;
}

[[nodiscard]] inline PlaneIntersectionType::Enum FOUNDATION_SIMD_CALL BoundingDoubleBox::IntersectsPlaneValue(SIMDVectorDouble boxCenter, SIMDVectorDouble boxExtents, SIMDVectorDouble plane)noexcept{
    SIMDVectorDouble outside{};
    SIMDVectorDouble inside{};
    CollisionDoubleDetail::FastIntersectAxisAlignedBoxPlane(boxCenter, boxExtents, plane, outside, inside);
    if(CollisionDoubleDetail::VectorDouble4AllTrue(inside))
        return PlaneIntersectionType::Front;
    if(CollisionDoubleDetail::VectorDouble4AllTrue(outside))
        return PlaneIntersectionType::Back;
    return PlaneIntersectionType::Intersecting;
}

[[nodiscard]] inline Expected<f32> FOUNDATION_SIMD_CALL BoundingBox::IntersectsRayValue(SIMDVectorSingle boxCenter, SIMDVectorSingle boxExtents, SIMDVectorSingle origin, SIMDVectorSingle direction)noexcept{
    SIMDVectorSingle minBounds{};
    SIMDVectorSingle maxBounds{};
    CollisionDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    return CollisionDetail::RayIntersectsMinMax(origin, direction, minBounds, maxBounds);
}

[[nodiscard]] inline Expected<f64> FOUNDATION_SIMD_CALL BoundingDoubleBox::IntersectsRayValue(SIMDVectorDouble boxCenter, SIMDVectorDouble boxExtents, SIMDVectorDouble origin, SIMDVectorDouble direction)noexcept{
    SIMDVectorDouble minBounds{};
    SIMDVectorDouble maxBounds{};
    CollisionDoubleDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    return CollisionDoubleDetail::RayIntersectsMinMax(origin, direction, minBounds, maxBounds);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingBox::ContainedByValue(
    SIMDVectorSingle boxCenter, SIMDVectorSingle boxExtents, SIMDVectorSingle plane0, SIMDVectorSingle plane1, SIMDVectorSingle plane2, SIMDVectorSingle plane3, SIMDVectorSingle plane4, SIMDVectorSingle plane5
)noexcept{
    const auto pointAt = [&](const usize index)noexcept{ return CollisionDetail::AabbCorner(boxCenter, boxExtents, static_cast<u32>(index)); };
    const auto planeAt = [&](const usize index)noexcept{ return CollisionDetail::SelectPlane6(index, plane0, plane1, plane2, plane3, plane4, plane5); };
    return CollisionDetail::ContainmentFromPlaneSeriesTests<s_CornerCount, CollisionDetail::s_FrustumPlaneCount>(pointAt, planeAt);
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleBox::ContainedByValue(
    SIMDVectorDouble boxCenter, SIMDVectorDouble boxExtents, SIMDVectorDouble plane0, SIMDVectorDouble plane1, SIMDVectorDouble plane2, SIMDVectorDouble plane3, SIMDVectorDouble plane4, SIMDVectorDouble plane5
)noexcept{
    const auto pointAt = [&](const usize index)noexcept{ return CollisionDoubleDetail::AabbCorner(boxCenter, boxExtents, index); };
    const auto planeAt = [&](const usize index)noexcept{ return CollisionDoubleDetail::SelectPlane6(index, plane0, plane1, plane2, plane3, plane4, plane5); };
    return CollisionDoubleDetail::ContainmentFromPlaneSeriesTests<s_DoubleCornerCount, CollisionDoubleDetail::s_DoubleFrustumPlaneCount>(pointAt, planeAt);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void FOUNDATION_SIMD_CALL BoundingBox::MergeBoxValues(SIMDVectorSingle boxCenter0, SIMDVectorSingle boxExtents0, SIMDVectorSingle boxCenter1, SIMDVectorSingle boxExtents1, SIMDVectorSingle& outCenter, SIMDVectorSingle& outExtents)noexcept{
    SIMDVectorSingle min0{};
    SIMDVectorSingle max0{};
    SIMDVectorSingle min1{};
    SIMDVectorSingle max1{};
    CollisionDetail::MinMaxFromCenterExtents(boxCenter0, boxExtents0, min0, max0);
    CollisionDetail::MinMaxFromCenterExtents(boxCenter1, boxExtents1, min1, max1);
    CollisionDetail::CenterExtentsFromMinMax(VectorMin(min0, min1), VectorMax(max0, max1), outCenter, outExtents);
}

inline void FOUNDATION_SIMD_CALL BoundingDoubleBox::MergeBoxValues(SIMDVectorDouble boxCenter0, SIMDVectorDouble boxExtents0, SIMDVectorDouble boxCenter1, SIMDVectorDouble boxExtents1, SIMDVectorDouble& outCenter, SIMDVectorDouble& outExtents)noexcept{
    SIMDVectorDouble min0{};
    SIMDVectorDouble max0{};
    SIMDVectorDouble min1{};
    SIMDVectorDouble max1{};
    CollisionDoubleDetail::MinMaxFromCenterExtents(boxCenter0, boxExtents0, min0, max0);
    CollisionDoubleDetail::MinMaxFromCenterExtents(boxCenter1, boxExtents1, min1, max1);
    CollisionDoubleDetail::CenterExtentsFromMinMax(VectorDoubleMin(min0, min1), VectorDoubleMax(max0, max1), outCenter, outExtents);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void BoundingBox::CreateMerged(BoundingBox& outBox, const BoundingBox& box0, const BoundingBox& box1)noexcept{
    SIMDVectorSingle centerVector{};
    SIMDVectorSingle extentsVector{};
    MergeBoxValues(LoadFloat(box0.center), LoadFloat(box0.extents), LoadFloat(box1.center), LoadFloat(box1.extents), centerVector, extentsVector);
    StoreFloat(centerVector, outBox.center);
    StoreFloat(extentsVector, outBox.extents);
}

inline void BoundingDoubleBox::CreateMerged(BoundingDoubleBox& outBox, const BoundingDoubleBox& box0, const BoundingDoubleBox& box1)noexcept{
    SIMDVectorDouble centerVector{};
    SIMDVectorDouble extentsVector{};
    MergeBoxValues(LoadDouble(box0.center), LoadDouble(box0.extents), LoadDouble(box1.center), LoadDouble(box1.extents), centerVector, extentsVector);
    StoreDouble(centerVector, outBox.center);
    StoreDouble(extentsVector, outBox.extents);
}

inline void BoundingBox::CreateFromSphere(BoundingBox& outBox, const BoundingSphere& sphere)noexcept{
    const SIMDVectorSingle sphereValue = LoadFloat(sphere.centerRadius);
    StoreFloat(VectorSetW(CollisionDetail::SphereCenter(sphereValue), 0.0f), outBox.center);
    StoreFloat(VectorSetW(CollisionDetail::SphereRadius(sphereValue), 0.0f), outBox.extents);
}

inline void BoundingDoubleBox::CreateFromSphere(BoundingDoubleBox& outBox, const BoundingDoubleSphere& sphere)noexcept{
    const SIMDVectorDouble sphereValue = LoadDouble(sphere.centerRadius);
    StoreDouble(VectorDoubleSetW(CollisionDoubleDetail::SphereCenter(sphereValue), 0.0), outBox.center);
    StoreDouble(VectorDoubleSetW(CollisionDoubleDetail::SphereRadius(sphereValue), 0.0), outBox.extents);
}

inline void FOUNDATION_SIMD_CALL BoundingBox::CreateFromPoints(BoundingBox& outBox, const SIMDVectorSingle point0, const SIMDVectorSingle point1)noexcept{
    SIMDVectorSingle centerVector{};
    SIMDVectorSingle extentsVector{};
    CollisionDetail::CenterExtentsFromMinMax(VectorMin(point0, point1), VectorMax(point0, point1), centerVector, extentsVector);
    StoreFloat(centerVector, outBox.center);
    StoreFloat(extentsVector, outBox.extents);
}

inline void BoundingBox::CreateFromPoints(BoundingBox& outBox, const usize count, const Float3U& points, const usize stride)noexcept{
    FOUNDATION_ASSERT(count > 0u);
    SIMDVectorSingle minBounds = LoadFloat(*VectorScalarDetail::StridePointer(MakeNotNull(&points), stride, 0u));
    SIMDVectorSingle maxBounds = minBounds;
    for(usize i = 1u; i < count; ++i)
        CollisionDetail::ExpandMinMax(LoadFloat(*VectorScalarDetail::StridePointer(MakeNotNull(&points), stride, i)), minBounds, maxBounds);
    SIMDVectorSingle centerVector{};
    SIMDVectorSingle extentsVector{};
    CollisionDetail::CenterExtentsFromMinMax(minBounds, maxBounds, centerVector, extentsVector);
    StoreFloat(centerVector, outBox.center);
    StoreFloat(extentsVector, outBox.extents);
}

inline void FOUNDATION_SIMD_CALL BoundingDoubleBox::CreateFromPoints(BoundingDoubleBox& outBox, const SIMDVectorDouble point0, const SIMDVectorDouble point1)noexcept{
    SIMDVectorDouble centerVector{};
    SIMDVectorDouble extentsVector{};
    CollisionDoubleDetail::CenterExtentsFromMinMax(VectorDoubleMin(point0, point1), VectorDoubleMax(point0, point1), centerVector, extentsVector);
    StoreDouble(centerVector, outBox.center);
    StoreDouble(extentsVector, outBox.extents);
}

template<typename PointT> requires (IsSame_V<PointT, Double3> || IsSame_V<PointT, Double3U>)
inline void BoundingDoubleBox::CreateFromPoints(BoundingDoubleBox& outBox, const usize count, const PointT& points, const usize stride)noexcept{
    FOUNDATION_ASSERT(count > 0u);
    FOUNDATION_ASSERT(stride >= sizeof(PointT));
    FOUNDATION_ASSERT(stride % alignof(PointT) == 0u);
    SIMDVectorDouble minBounds = LoadDouble(*VectorScalarDetail::StridePointer(MakeNotNull(&points), stride, 0u));
    SIMDVectorDouble maxBounds = minBounds;
    for(usize i = 1u; i < count; ++i)
        CollisionDoubleDetail::ExpandMinMax(LoadDouble(*VectorScalarDetail::StridePointer(MakeNotNull(&points), stride, i)), minBounds, maxBounds);
    SIMDVectorDouble centerVector{};
    SIMDVectorDouble extentsVector{};
    CollisionDoubleDetail::CenterExtentsFromMinMax(minBounds, maxBounds, centerVector, extentsVector);
    StoreDouble(centerVector, outBox.center);
    StoreDouble(extentsVector, outBox.extents);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingBox::containsSphereValues(const SIMDVectorSingle boxCenter, const SIMDVectorSingle boxExtents, const SIMDVectorSingle sphereValue)const noexcept{
    SIMDVectorSingle minBounds{};
    SIMDVectorSingle maxBounds{};
    CollisionDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    const SIMDVectorSingle sphereCenter = CollisionDetail::SphereCenter(sphereValue);
    const SIMDVectorSingle sphereRadius = CollisionDetail::SphereRadius(sphereValue);
    const SIMDVectorSingle closestPoint = CollisionDetail::ClosestPointOnMinMax(sphereCenter, minBounds, maxBounds);
    if(CollisionDetail::Vector4AllTrue(VectorGreater(Vector3LengthSq(VectorSubtract(closestPoint, sphereCenter)), VectorMultiply(sphereRadius, sphereRadius))))
        return ContainmentType::Disjoint;

    if(Vector3GreaterOrEqual(VectorSubtract(sphereCenter, sphereRadius), minBounds) && Vector3LessOrEqual(VectorAdd(sphereCenter, sphereRadius), maxBounds))
        return ContainmentType::Contains;
    return ContainmentType::Intersects;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleBox::containsSphereValues(const SIMDVectorDouble boxCenter, const SIMDVectorDouble boxExtents, const SIMDVectorDouble sphereValue)const noexcept{
    SIMDVectorDouble minBounds{};
    SIMDVectorDouble maxBounds{};
    CollisionDoubleDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    const SIMDVectorDouble sphereCenter = CollisionDoubleDetail::SphereCenter(sphereValue);
    const SIMDVectorDouble sphereRadius = CollisionDoubleDetail::SphereRadius(sphereValue);
    const SIMDVectorDouble closestPoint = CollisionDoubleDetail::ClosestPointOnMinMax(sphereCenter, minBounds, maxBounds);
    if(CollisionDoubleDetail::VectorDouble4AllTrue(VectorDoubleGreater(VectorDouble3LengthSq(VectorDoubleSubtract(closestPoint, sphereCenter)), VectorDoubleMultiply(sphereRadius, sphereRadius))))
        return ContainmentType::Disjoint;

    if(VectorDouble3GreaterOrEqual(VectorDoubleSubtract(sphereCenter, sphereRadius), minBounds) && VectorDouble3LessOrEqual(VectorDoubleAdd(sphereCenter, sphereRadius), maxBounds))
        return ContainmentType::Contains;
    return ContainmentType::Intersects;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingBox::containsBoxValues(const SIMDVectorSingle boxCenter, const SIMDVectorSingle boxExtents, const SIMDVectorSingle otherBoxCenter, const SIMDVectorSingle otherBoxExtents)const noexcept{
    SIMDVectorSingle minBounds{};
    SIMDVectorSingle maxBounds{};
    SIMDVectorSingle otherMin{};
    SIMDVectorSingle otherMax{};
    CollisionDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    CollisionDetail::MinMaxFromCenterExtents(otherBoxCenter, otherBoxExtents, otherMin, otherMax);
    if(!CollisionDetail::MinMaxIntersects(minBounds, maxBounds, otherMin, otherMax))
        return ContainmentType::Disjoint;
    if(Vector3GreaterOrEqual(otherMin, minBounds) && Vector3LessOrEqual(otherMax, maxBounds))
        return ContainmentType::Contains;
    return ContainmentType::Intersects;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleBox::containsBoxValues(
    const SIMDVectorDouble boxCenter,
    const SIMDVectorDouble boxExtents,
    const SIMDVectorDouble otherBoxCenter,
    const SIMDVectorDouble otherBoxExtents
)const noexcept{
    SIMDVectorDouble minBounds{};
    SIMDVectorDouble maxBounds{};
    SIMDVectorDouble otherMin{};
    SIMDVectorDouble otherMax{};
    CollisionDoubleDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    CollisionDoubleDetail::MinMaxFromCenterExtents(otherBoxCenter, otherBoxExtents, otherMin, otherMax);
    if(!CollisionDoubleDetail::MinMaxIntersects(minBounds, maxBounds, otherMin, otherMax))
        return ContainmentType::Disjoint;
    if(VectorDouble3GreaterOrEqual(otherMin, minBounds) && VectorDouble3LessOrEqual(otherMax, maxBounds))
        return ContainmentType::Contains;
    return ContainmentType::Intersects;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingBox::containsOrientedBoxValues(
    const SIMDVectorSingle boxCenter, const SIMDVectorSingle boxExtents, const SIMDVectorSingle otherBoxCenter, const SIMDVectorSingle otherBoxExtents, const SIMDVectorSingle otherBoxOrientation
)const noexcept{
    SIMDVectorSingle axis0{};
    SIMDVectorSingle axis1{};
    SIMDVectorSingle axis2{};
    CollisionDetail::ObbCornerAxes(otherBoxExtents, otherBoxOrientation, axis0, axis1, axis2);
    const auto cornerAt = [&](const usize index)noexcept{ return CollisionDetail::ObbCornerFromAxes(otherBoxCenter, axis0, axis1, axis2, static_cast<u32>(index)); };
    SIMDVectorSingle minBounds{};
    SIMDVectorSingle maxBounds{};
    CollisionDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    if(CollisionDetail::PointSeriesInsideMinMax<BoundingOrientedBox::s_CornerCount>(cornerAt, minBounds, maxBounds))
        return ContainmentType::Contains;
    return intersectsOrientedBoxValues(boxCenter, boxExtents, otherBoxCenter, otherBoxExtents, otherBoxOrientation) ? ContainmentType::Intersects : ContainmentType::Disjoint;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleBox::containsOrientedBoxValues(
    const SIMDVectorDouble boxCenter, const SIMDVectorDouble boxExtents, const SIMDVectorDouble otherBoxCenter, const SIMDVectorDouble otherBoxExtents, const SIMDVectorDouble otherBoxOrientation
)const noexcept{
    SIMDVectorDouble axis0{};
    SIMDVectorDouble axis1{};
    SIMDVectorDouble axis2{};
    CollisionDoubleDetail::ObbCornerAxes(otherBoxExtents, otherBoxOrientation, axis0, axis1, axis2);
    const auto cornerAt = [&](const usize index)noexcept{ return CollisionDoubleDetail::ObbCornerFromAxes(otherBoxCenter, axis0, axis1, axis2, index); };
    SIMDVectorDouble minBounds{};
    SIMDVectorDouble maxBounds{};
    CollisionDoubleDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    if(CollisionDoubleDetail::PointSeriesInsideMinMax<BoundingDoubleOrientedBox::s_DoubleCornerCount>(cornerAt, minBounds, maxBounds))
        return ContainmentType::Contains;
    return intersectsOrientedBoxValues(boxCenter, boxExtents, otherBoxCenter, otherBoxExtents, otherBoxOrientation) ? ContainmentType::Intersects : ContainmentType::Disjoint;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingBox::containsFrustumValues(
    const SIMDVectorSingle boxCenter, const SIMDVectorSingle boxExtents, const SIMDVectorSingle frustumOrigin, const SIMDVectorSingle frustumOrientation, const f32 rightSlopeValue, const f32 leftSlopeValue, const f32 topSlopeValue, const f32 bottomSlopeValue,
    const f32 nearPlaneValue, const f32 farPlaneValue
)const noexcept{
    const SIMDVectorSingle slopes = CollisionDetail::FrustumCornerSlopes(rightSlopeValue, leftSlopeValue, topSlopeValue, bottomSlopeValue);
    const SIMDVectorSingle nearDepth = VectorReplicate(nearPlaneValue);
    const SIMDVectorSingle farDepth = VectorReplicate(farPlaneValue);
    const auto cornerAt = [&](const usize index)noexcept{
        return CollisionDetail::FrustumCornerFromSlopes(frustumOrigin, frustumOrientation, slopes, nearDepth, farDepth, static_cast<u32>(index));
    };
    SIMDVectorSingle minBounds{};
    SIMDVectorSingle maxBounds{};
    CollisionDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    if(CollisionDetail::PointSeriesInsideMinMax<BoundingFrustum::s_CornerCount>(cornerAt, minBounds, maxBounds))
        return ContainmentType::Contains;
    const auto planeAt = [&](const usize index)noexcept{
        return CollisionDetail::FrustumPlane(frustumOrigin, frustumOrientation, rightSlopeValue, leftSlopeValue, topSlopeValue, bottomSlopeValue, nearPlaneValue, farPlaneValue, index);
    };
    return CollisionDetail::FrustumPlaneSeriesIntersectAxisAlignedBox(planeAt, boxCenter, boxExtents) ? ContainmentType::Intersects : ContainmentType::Disjoint;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleBox::containsFrustumValues(
    const SIMDVectorDouble boxCenter, const SIMDVectorDouble boxExtents, const SIMDVectorDouble frustumOrigin, const SIMDVectorDouble frustumOrientation, const f64 rightSlopeValue, const f64 leftSlopeValue, const f64 topSlopeValue, const f64 bottomSlopeValue,
    const f64 nearPlaneValue, const f64 farPlaneValue
)const noexcept{
    const SIMDVectorDouble slopes = CollisionDoubleDetail::FrustumCornerSlopes(rightSlopeValue, leftSlopeValue, topSlopeValue, bottomSlopeValue);
    const SIMDVectorDouble nearDepth = VectorDoubleReplicate(nearPlaneValue);
    const SIMDVectorDouble farDepth = VectorDoubleReplicate(farPlaneValue);
    const auto cornerAt = [&](const usize index)noexcept{
        return CollisionDoubleDetail::FrustumCornerFromSlopes(frustumOrigin, frustumOrientation, slopes, nearDepth, farDepth, index);
    };
    SIMDVectorDouble minBounds{};
    SIMDVectorDouble maxBounds{};
    CollisionDoubleDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    if(CollisionDoubleDetail::PointSeriesInsideMinMax<BoundingDoubleFrustum::s_DoubleCornerCount>(cornerAt, minBounds, maxBounds))
        return ContainmentType::Contains;
    const auto planeAt = [&](const usize index)noexcept{
        return CollisionDoubleDetail::FrustumPlane(frustumOrigin, frustumOrientation, rightSlopeValue, leftSlopeValue, topSlopeValue, bottomSlopeValue, nearPlaneValue, farPlaneValue, index);
    };
    return CollisionDoubleDetail::FrustumPlaneSeriesIntersectAxisAlignedBox(planeAt, boxCenter, boxExtents) ? ContainmentType::Intersects : ContainmentType::Disjoint;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingBox::intersectsBoxValues(const SIMDVectorSingle boxCenter, const SIMDVectorSingle boxExtents, const SIMDVectorSingle otherBoxCenter, const SIMDVectorSingle otherBoxExtents)const noexcept{
    SIMDVectorSingle minBounds{};
    SIMDVectorSingle maxBounds{};
    SIMDVectorSingle otherMin{};
    SIMDVectorSingle otherMax{};
    CollisionDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    CollisionDetail::MinMaxFromCenterExtents(otherBoxCenter, otherBoxExtents, otherMin, otherMax);
    return CollisionDetail::MinMaxIntersects(minBounds, maxBounds, otherMin, otherMax);
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingDoubleBox::intersectsBoxValues(const SIMDVectorDouble boxCenter, const SIMDVectorDouble boxExtents, const SIMDVectorDouble otherBoxCenter, const SIMDVectorDouble otherBoxExtents)const noexcept{
    SIMDVectorDouble minBounds{};
    SIMDVectorDouble maxBounds{};
    SIMDVectorDouble otherMin{};
    SIMDVectorDouble otherMax{};
    CollisionDoubleDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    CollisionDoubleDetail::MinMaxFromCenterExtents(otherBoxCenter, otherBoxExtents, otherMin, otherMax);
    return CollisionDoubleDetail::MinMaxIntersects(minBounds, maxBounds, otherMin, otherMax);
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingBox::intersectsOrientedBoxValues(
    const SIMDVectorSingle boxCenter, const SIMDVectorSingle boxExtents, const SIMDVectorSingle otherBoxCenter, const SIMDVectorSingle otherBoxExtents, const SIMDVectorSingle otherBoxOrientation
)const noexcept{
    return CollisionDetail::ObbIntersectsObb(boxCenter, boxExtents, s_SIMDIdentityR3, otherBoxCenter, otherBoxExtents, otherBoxOrientation);
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingDoubleBox::intersectsOrientedBoxValues(
    const SIMDVectorDouble boxCenter, const SIMDVectorDouble boxExtents, const SIMDVectorDouble otherBoxCenter, const SIMDVectorDouble otherBoxExtents, const SIMDVectorDouble otherBoxOrientation
)const noexcept{
    return CollisionDoubleDetail::ObbIntersectsObb(boxCenter, boxExtents, s_DoubleSIMDIdentityR3, otherBoxCenter, otherBoxExtents, otherBoxOrientation);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void FOUNDATION_SIMD_CALL BoundingBox::transform(BoundingBox& outBox, const SIMDMatrix& matrix)const noexcept{
    SIMDVectorSingle centerVector{};
    SIMDVectorSingle extentsVector{};
    TransformBoxValue(LoadFloat(center), LoadFloat(extents), matrix, centerVector, extentsVector);
    StoreFloat(centerVector, outBox.center);
    StoreFloat(extentsVector, outBox.extents);
}

inline void FOUNDATION_SIMD_CALL BoundingBox::transform(BoundingBox& outBox, const f32 scale, const SIMDVectorSingle rotation, const SIMDVectorSingle translation)const noexcept{
    SIMDVectorSingle centerVector{};
    SIMDVectorSingle extentsVector{};
    TransformBoxValue(LoadFloat(center), LoadFloat(extents), scale, rotation, translation, centerVector, extentsVector);
    StoreFloat(centerVector, outBox.center);
    StoreFloat(extentsVector, outBox.extents);
}

inline void FOUNDATION_SIMD_CALL BoundingDoubleBox::transform(BoundingDoubleBox& outBox, const SIMDMatrixDouble& matrix)const noexcept{
    SIMDVectorDouble centerVector{};
    SIMDVectorDouble extentsVector{};
    TransformBoxValue(LoadDouble(center), LoadDouble(extents), matrix, centerVector, extentsVector);
    StoreDouble(centerVector, outBox.center);
    StoreDouble(extentsVector, outBox.extents);
}

inline void FOUNDATION_SIMD_CALL BoundingDoubleBox::transform(BoundingDoubleBox& outBox, const f64 scale, const SIMDVectorDouble rotation, const SIMDVectorDouble translation)const noexcept{
    SIMDVectorDouble centerVector{};
    SIMDVectorDouble extentsVector{};
    TransformBoxValue(LoadDouble(center), LoadDouble(extents), scale, rotation, translation, centerVector, extentsVector);
    StoreDouble(centerVector, outBox.center);
    StoreDouble(extentsVector, outBox.extents);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void BoundingBox::getCorners(Float3U (&corners)[s_CornerCount])const noexcept{
    const SIMDVectorSingle boxCenter = LoadFloat(center);
    const SIMDVectorSingle boxExtents = LoadFloat(extents);
    for(u32 i = 0u; i < s_CornerCount; ++i)
        StoreFloat(VectorSetW(CollisionDetail::AabbCorner(boxCenter, boxExtents, i), 0.0f), corners[i]);
}

template<typename PointT> requires (IsSame_V<PointT, Double3> || IsSame_V<PointT, Double3U>)
inline void BoundingDoubleBox::getCorners(PointT (&corners)[s_DoubleCornerCount])const noexcept{
    const SIMDVectorDouble boxCenter = LoadDouble(center);
    const SIMDVectorDouble boxExtents = LoadDouble(extents);
    for(u64 i = 0u; i < s_DoubleCornerCount; ++i)
        StoreDouble(VectorDoubleSetW(CollisionDoubleDetail::AabbCorner(boxCenter, boxExtents, i), 0.0), corners[i]);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingBox::contains(const SIMDVectorSingle point)const noexcept{
    return ContainsPointValue(LoadFloat(center), LoadFloat(extents), point);
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingBox::contains(const SIMDVectorSingle v0, const SIMDVectorSingle v1, const SIMDVectorSingle v2)const noexcept{
    return ContainsTriangleValue(LoadFloat(center), LoadFloat(extents), v0, v1, v2);
}

[[nodiscard]] inline ContainmentType::Enum BoundingBox::contains(const BoundingSphere& sphere)const noexcept{
    return containsSphereValues(LoadFloat(center), LoadFloat(extents), LoadFloat(sphere.centerRadius));
}

[[nodiscard]] inline ContainmentType::Enum BoundingBox::contains(const BoundingBox& box)const noexcept{
    return containsBoxValues(LoadFloat(center), LoadFloat(extents), LoadFloat(box.center), LoadFloat(box.extents));
}

[[nodiscard]] inline ContainmentType::Enum BoundingBox::contains(const BoundingOrientedBox& box)const noexcept{
    return containsOrientedBoxValues(LoadFloat(center), LoadFloat(extents), LoadFloat(box.center), LoadFloat(box.extents), LoadFloat(box.orientation));
}

[[nodiscard]] inline ContainmentType::Enum BoundingBox::contains(const BoundingFrustum& frustum)const noexcept{
    return containsFrustumValues(LoadFloat(center), LoadFloat(extents), LoadFloat(frustum.origin), LoadFloat(frustum.orientation), frustum.rightSlope, frustum.leftSlope, frustum.topSlope, frustum.bottomSlope, frustum.nearPlane, frustum.farPlane);
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleBox::contains(const SIMDVectorDouble point)const noexcept{
    return ContainsPointValue(LoadDouble(center), LoadDouble(extents), point);
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleBox::contains(const SIMDVectorDouble v0, const SIMDVectorDouble v1, const SIMDVectorDouble v2)const noexcept{
    return ContainsTriangleValue(LoadDouble(center), LoadDouble(extents), v0, v1, v2);
}

[[nodiscard]] inline ContainmentType::Enum BoundingDoubleBox::contains(const BoundingDoubleSphere& sphere)const noexcept{
    return containsSphereValues(LoadDouble(center), LoadDouble(extents), LoadDouble(sphere.centerRadius));
}

[[nodiscard]] inline ContainmentType::Enum BoundingDoubleBox::contains(const BoundingDoubleBox& box)const noexcept{
    return containsBoxValues(LoadDouble(center), LoadDouble(extents), LoadDouble(box.center), LoadDouble(box.extents));
}

[[nodiscard]] inline ContainmentType::Enum BoundingDoubleBox::contains(const BoundingDoubleOrientedBox& box)const noexcept{
    return containsOrientedBoxValues(LoadDouble(center), LoadDouble(extents), LoadDouble(box.center), LoadDouble(box.extents), LoadDouble(box.orientation));
}

[[nodiscard]] inline ContainmentType::Enum BoundingDoubleBox::contains(const BoundingDoubleFrustum& frustum)const noexcept{
    return containsFrustumValues(LoadDouble(center), LoadDouble(extents), LoadDouble(frustum.origin), LoadDouble(frustum.orientation), frustum.rightSlope, frustum.leftSlope, frustum.topSlope, frustum.bottomSlope, frustum.nearPlane, frustum.farPlane);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 BoundingBox::intersects(const BoundingSphere& sphere)const noexcept{
    return sphere.intersectsBoxValues(LoadFloat(sphere.centerRadius), LoadFloat(center), LoadFloat(extents));
}

[[nodiscard]] inline b8 BoundingBox::intersects(const BoundingBox& box)const noexcept{
    return intersectsBoxValues(LoadFloat(center), LoadFloat(extents), LoadFloat(box.center), LoadFloat(box.extents));
}

[[nodiscard]] inline b8 BoundingBox::intersects(const BoundingOrientedBox& box)const noexcept{
    return intersectsOrientedBoxValues(LoadFloat(center), LoadFloat(extents), LoadFloat(box.center), LoadFloat(box.extents), LoadFloat(box.orientation));
}

[[nodiscard]] inline b8 BoundingBox::intersects(const BoundingFrustum& frustum)const noexcept{
    return FrustumTests::IntersectsBox(LoadFloat(frustum.origin), LoadFloat(frustum.orientation), frustum.rightSlope, frustum.leftSlope, frustum.topSlope, frustum.bottomSlope, frustum.nearPlane, frustum.farPlane, LoadFloat(center), LoadFloat(extents));
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingBox::intersects(const SIMDVectorSingle v0, const SIMDVectorSingle v1, const SIMDVectorSingle v2)const noexcept{
    return IntersectsTriangleValue(LoadFloat(center), LoadFloat(extents), v0, v1, v2);
}

[[nodiscard]] inline PlaneIntersectionType::Enum FOUNDATION_SIMD_CALL BoundingBox::intersects(const SIMDVectorSingle plane)const noexcept{
    return IntersectsPlaneValue(LoadFloat(center), LoadFloat(extents), plane);
}

[[nodiscard]] inline Expected<f32> FOUNDATION_SIMD_CALL BoundingBox::intersects(SIMDVectorSingle origin, SIMDVectorSingle direction)const noexcept{
    return IntersectsRayValue(LoadFloat(center), LoadFloat(extents), origin, direction);
}

[[nodiscard]] inline b8 BoundingDoubleBox::intersects(const BoundingDoubleSphere& sphere)const noexcept{
    return sphere.intersectsBoxValues(LoadDouble(sphere.centerRadius), LoadDouble(center), LoadDouble(extents));
}

[[nodiscard]] inline b8 BoundingDoubleBox::intersects(const BoundingDoubleBox& box)const noexcept{
    return intersectsBoxValues(LoadDouble(center), LoadDouble(extents), LoadDouble(box.center), LoadDouble(box.extents));
}

[[nodiscard]] inline b8 BoundingDoubleBox::intersects(const BoundingDoubleOrientedBox& box)const noexcept{
    return intersectsOrientedBoxValues(LoadDouble(center), LoadDouble(extents), LoadDouble(box.center), LoadDouble(box.extents), LoadDouble(box.orientation));
}

[[nodiscard]] inline b8 BoundingDoubleBox::intersects(const BoundingDoubleFrustum& frustum)const noexcept{
    return FrustumDoubleTests::IntersectsBox(
        LoadDouble(frustum.origin),
        LoadDouble(frustum.orientation),
        frustum.rightSlope,
        frustum.leftSlope,
        frustum.topSlope,
        frustum.bottomSlope,
        frustum.nearPlane,
        frustum.farPlane,
        LoadDouble(center),
        LoadDouble(extents)
    );
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingDoubleBox::intersects(const SIMDVectorDouble v0, const SIMDVectorDouble v1, const SIMDVectorDouble v2)const noexcept{
    return IntersectsTriangleValue(LoadDouble(center), LoadDouble(extents), v0, v1, v2);
}

[[nodiscard]] inline PlaneIntersectionType::Enum FOUNDATION_SIMD_CALL BoundingDoubleBox::intersects(const SIMDVectorDouble plane)const noexcept{
    return IntersectsPlaneValue(LoadDouble(center), LoadDouble(extents), plane);
}

[[nodiscard]] inline Expected<f64> FOUNDATION_SIMD_CALL BoundingDoubleBox::intersects(SIMDVectorDouble origin, SIMDVectorDouble direction)const noexcept{
    return IntersectsRayValue(LoadDouble(center), LoadDouble(extents), origin, direction);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingBox::containedBy(SIMDVectorSingle plane0, SIMDVectorSingle plane1, SIMDVectorSingle plane2, SIMDVectorSingle plane3, SIMDVectorSingle plane4, SIMDVectorSingle plane5)const noexcept{
    return ContainedByValue(LoadFloat(center), LoadFloat(extents), plane0, plane1, plane2, plane3, plane4, plane5);
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleBox::containedBy(SIMDVectorDouble plane0, SIMDVectorDouble plane1, SIMDVectorDouble plane2, SIMDVectorDouble plane3, SIMDVectorDouble plane4, SIMDVectorDouble plane5)const noexcept{
    return ContainedByValue(LoadDouble(center), LoadDouble(extents), plane0, plane1, plane2, plane3, plane4, plane5);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

