// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../expected.h"
#include "../span.h"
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


[[nodiscard]] inline SIMDVectorSingle FOUNDATION_SIMD_CALL BoundingSphere::TransformSphereValue(SIMDVectorSingle sphereValue, const SIMDMatrix& matrix)noexcept{
    const SIMDVectorSingle centerVector = CollisionDetail::SphereCenter(sphereValue);
    const SIMDVectorSingle sphereRadius = VectorSplatW(sphereValue);
    const SIMDMatrix transposed = MatrixTranspose(matrix);
    const SIMDVectorSingle diagonal = VectorMergeX(Vector3LengthSq(transposed.v[0]), Vector3LengthSq(transposed.v[1]), Vector3LengthSq(transposed.v[2]), VectorZero());
    const SIMDVectorSingle dot01 = VectorAbs(Vector3Dot(transposed.v[0], transposed.v[1]));
    const SIMDVectorSingle dot02 = VectorAbs(Vector3Dot(transposed.v[0], transposed.v[2]));
    const SIMDVectorSingle dot12 = VectorAbs(Vector3Dot(transposed.v[1], transposed.v[2]));
    const SIMDVectorSingle offDiagonal = VectorMergeX(VectorAdd(dot01, dot02), VectorAdd(dot01, dot12), VectorAdd(dot02, dot12), VectorZero());
    const SIMDVectorSingle radiusScale = VectorSqrt(Vector3MaxComponent(VectorAdd(diagonal, offDiagonal)));
    return CollisionDetail::SphereCenterRadius(Vector3Transform(centerVector, matrix), VectorMultiply(sphereRadius, radiusScale));
}

[[nodiscard]] inline SIMDVectorSingle FOUNDATION_SIMD_CALL BoundingSphere::TransformSphereValue(SIMDVectorSingle sphereValue, const f32 scale, const SIMDVectorSingle rotation, const SIMDVectorSingle translation)noexcept{
    const SIMDVectorSingle transformedCenter = VectorAdd(Vector3Rotate(VectorScale(CollisionDetail::SphereCenter(sphereValue), scale), rotation), translation);
    return CollisionDetail::SphereCenterRadius(transformedCenter, VectorMultiply(VectorSplatW(sphereValue), scale < 0.0f ? VectorNegate(VectorReplicate(scale)) : VectorReplicate(scale)));
}

[[nodiscard]] inline SIMDVectorDouble FOUNDATION_SIMD_CALL BoundingDoubleSphere::TransformSphereValue(SIMDVectorDouble sphereValue, const SIMDMatrixDouble& matrix)noexcept{
    const SIMDVectorDouble centerVector = CollisionDoubleDetail::SphereCenter(sphereValue);
    const SIMDVectorDouble sphereRadius = VectorDoubleSplatW(sphereValue);
    const SIMDMatrixDouble transposed = MatrixDoubleTranspose(matrix);
    const SIMDVectorDouble diagonal = VectorDoubleMergeX(VectorDouble3LengthSq(transposed.v[0]), VectorDouble3LengthSq(transposed.v[1]), VectorDouble3LengthSq(transposed.v[2]), VectorDoubleZero());
    const SIMDVectorDouble dot01 = VectorDoubleAbs(VectorDouble3Dot(transposed.v[0], transposed.v[1]));
    const SIMDVectorDouble dot02 = VectorDoubleAbs(VectorDouble3Dot(transposed.v[0], transposed.v[2]));
    const SIMDVectorDouble dot12 = VectorDoubleAbs(VectorDouble3Dot(transposed.v[1], transposed.v[2]));
    const SIMDVectorDouble offDiagonal = VectorDoubleMergeX(VectorDoubleAdd(dot01, dot02), VectorDoubleAdd(dot01, dot12), VectorDoubleAdd(dot02, dot12), VectorDoubleZero());
    const SIMDVectorDouble radiusScale = VectorDoubleSqrt(VectorDouble3MaxComponent(VectorDoubleAdd(diagonal, offDiagonal)));
    return CollisionDoubleDetail::SphereCenterRadius(VectorDouble3Transform(centerVector, matrix), VectorDoubleMultiply(sphereRadius, radiusScale));
}

[[nodiscard]] inline SIMDVectorDouble FOUNDATION_SIMD_CALL BoundingDoubleSphere::TransformSphereValue(SIMDVectorDouble sphereValue, const f64 scale, const SIMDVectorDouble rotation, const SIMDVectorDouble translation)noexcept{
    const SIMDVectorDouble transformedCenter = VectorDoubleAdd(VectorDouble3Rotate(VectorDoubleScale(CollisionDoubleDetail::SphereCenter(sphereValue), scale), rotation), translation);
    return CollisionDoubleDetail::SphereCenterRadius(transformedCenter, VectorDoubleMultiply(VectorDoubleSplatW(sphereValue), scale < 0.0 ? VectorDoubleNegate(VectorDoubleReplicate(scale)) : VectorDoubleReplicate(scale)));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingSphere::ContainsPointValue(SIMDVectorSingle sphereValue, SIMDVectorSingle point)noexcept{
    const SIMDVectorSingle delta = VectorSubtract(point, CollisionDetail::SphereCenter(sphereValue));
    const SIMDVectorSingle sphereRadius = CollisionDetail::SphereRadius(sphereValue);
    return CollisionDetail::Vector4AllTrue(VectorLessOrEqual(Vector3LengthSq(delta), VectorMultiply(sphereRadius, sphereRadius))) ? ContainmentType::Contains : ContainmentType::Disjoint;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleSphere::ContainsPointValue(SIMDVectorDouble sphereValue, SIMDVectorDouble point)noexcept{
    const SIMDVectorDouble delta = VectorDoubleSubtract(point, CollisionDoubleDetail::SphereCenter(sphereValue));
    const SIMDVectorDouble sphereRadius = CollisionDoubleDetail::SphereRadius(sphereValue);
    return CollisionDoubleDetail::VectorDouble4AllTrue(VectorDoubleLessOrEqual(VectorDouble3LengthSq(delta), VectorDoubleMultiply(sphereRadius, sphereRadius))) ? ContainmentType::Contains : ContainmentType::Disjoint;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingSphere::ContainsTriangleValue(SIMDVectorSingle sphereValue, SIMDVectorSingle v0, SIMDVectorSingle v1, SIMDVectorSingle v2)noexcept{
    if(
        !CollisionDetail::Vector4AnyTrue(VectorGreater(Vector3LengthSq(VectorSubtract(v0, CollisionDetail::SphereCenter(sphereValue))), VectorMultiply(CollisionDetail::SphereRadius(sphereValue), CollisionDetail::SphereRadius(sphereValue))))
        && !CollisionDetail::Vector4AnyTrue(VectorGreater(Vector3LengthSq(VectorSubtract(v1, CollisionDetail::SphereCenter(sphereValue))), VectorMultiply(CollisionDetail::SphereRadius(sphereValue), CollisionDetail::SphereRadius(sphereValue))))
        && !CollisionDetail::Vector4AnyTrue(VectorGreater(Vector3LengthSq(VectorSubtract(v2, CollisionDetail::SphereCenter(sphereValue))), VectorMultiply(CollisionDetail::SphereRadius(sphereValue), CollisionDetail::SphereRadius(sphereValue))))
    )
        return ContainmentType::Contains;
    return IntersectsTriangleValue(sphereValue, v0, v1, v2) ? ContainmentType::Intersects : ContainmentType::Disjoint;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleSphere::ContainsTriangleValue(SIMDVectorDouble sphereValue, SIMDVectorDouble v0, SIMDVectorDouble v1, SIMDVectorDouble v2)noexcept{
    if(
        !CollisionDoubleDetail::VectorDouble4AnyTrue(VectorDoubleGreater(VectorDouble3LengthSq(VectorDoubleSubtract(v0, CollisionDoubleDetail::SphereCenter(sphereValue))), VectorDoubleMultiply(CollisionDoubleDetail::SphereRadius(sphereValue), CollisionDoubleDetail::SphereRadius(sphereValue))))
        && !CollisionDoubleDetail::VectorDouble4AnyTrue(VectorDoubleGreater(VectorDouble3LengthSq(VectorDoubleSubtract(v1, CollisionDoubleDetail::SphereCenter(sphereValue))), VectorDoubleMultiply(CollisionDoubleDetail::SphereRadius(sphereValue), CollisionDoubleDetail::SphereRadius(sphereValue))))
        && !CollisionDoubleDetail::VectorDouble4AnyTrue(VectorDoubleGreater(VectorDouble3LengthSq(VectorDoubleSubtract(v2, CollisionDoubleDetail::SphereCenter(sphereValue))), VectorDoubleMultiply(CollisionDoubleDetail::SphereRadius(sphereValue), CollisionDoubleDetail::SphereRadius(sphereValue))))
    )
        return ContainmentType::Contains;
    return IntersectsTriangleValue(sphereValue, v0, v1, v2) ? ContainmentType::Intersects : ContainmentType::Disjoint;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingSphere::IntersectsTriangleValue(SIMDVectorSingle sphereValue, SIMDVectorSingle v0, SIMDVectorSingle v1, SIMDVectorSingle v2)noexcept{
    const SIMDVectorSingle centerVector = CollisionDetail::SphereCenter(sphereValue);
    const SIMDVectorSingle sphereRadius = CollisionDetail::SphereRadius(sphereValue);
    const SIMDVectorSingle closestPoint = CollisionDetail::ClosestPointOnTriangle(centerVector, v0, v1, v2);
    return CollisionDetail::Vector4AllTrue(VectorLessOrEqual(Vector3LengthSq(VectorSubtract(closestPoint, centerVector)), VectorMultiply(sphereRadius, sphereRadius)));
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingDoubleSphere::IntersectsTriangleValue(SIMDVectorDouble sphereValue, SIMDVectorDouble v0, SIMDVectorDouble v1, SIMDVectorDouble v2)noexcept{
    const SIMDVectorDouble centerVector = CollisionDoubleDetail::SphereCenter(sphereValue);
    const SIMDVectorDouble sphereRadius = CollisionDoubleDetail::SphereRadius(sphereValue);
    const SIMDVectorDouble closestPoint = CollisionDoubleDetail::ClosestPointOnTriangle(centerVector, v0, v1, v2);
    return CollisionDoubleDetail::VectorDouble4AllTrue(VectorDoubleLessOrEqual(VectorDouble3LengthSq(VectorDoubleSubtract(closestPoint, centerVector)), VectorDoubleMultiply(sphereRadius, sphereRadius)));
}

[[nodiscard]] inline PlaneIntersectionType::Enum FOUNDATION_SIMD_CALL BoundingSphere::IntersectsPlaneValue(SIMDVectorSingle sphereValue, SIMDVectorSingle plane)noexcept{
    const SIMDVectorSingle distance = CollisionDetail::PlaneDistance(plane, CollisionDetail::SphereCenter(sphereValue));
    const SIMDVectorSingle sphereRadius = CollisionDetail::SphereRadius(sphereValue);
    if(CollisionDetail::Vector4AllTrue(VectorGreater(distance, sphereRadius)))
        return PlaneIntersectionType::Front;
    if(CollisionDetail::Vector4AllTrue(VectorLess(distance, VectorNegate(sphereRadius))))
        return PlaneIntersectionType::Back;
    return PlaneIntersectionType::Intersecting;
}

[[nodiscard]] inline PlaneIntersectionType::Enum FOUNDATION_SIMD_CALL BoundingDoubleSphere::IntersectsPlaneValue(SIMDVectorDouble sphereValue, SIMDVectorDouble plane)noexcept{
    const SIMDVectorDouble distance = CollisionDoubleDetail::PlaneDoubleDistance(plane, CollisionDoubleDetail::SphereCenter(sphereValue));
    const SIMDVectorDouble sphereRadius = CollisionDoubleDetail::SphereRadius(sphereValue);
    if(CollisionDoubleDetail::VectorDouble4AllTrue(VectorDoubleGreater(distance, sphereRadius)))
        return PlaneIntersectionType::Front;
    if(CollisionDoubleDetail::VectorDouble4AllTrue(VectorDoubleLess(distance, VectorDoubleNegate(sphereRadius))))
        return PlaneIntersectionType::Back;
    return PlaneIntersectionType::Intersecting;
}

[[nodiscard]] inline Expected<f32> FOUNDATION_SIMD_CALL BoundingSphere::IntersectsRayValue(SIMDVectorSingle sphereValue, SIMDVectorSingle origin, SIMDVectorSingle direction)noexcept{
    const SIMDVectorSingle sphereRadius = CollisionDetail::SphereRadius(sphereValue);
    const SIMDVectorSingle localOrigin = VectorSubtract(origin, CollisionDetail::SphereCenter(sphereValue));
    const SIMDVectorSingle bVector = Vector3Dot(localOrigin, direction);
    const SIMDVectorSingle cVector = VectorSubtract(Vector3LengthSq(localOrigin), VectorMultiply(sphereRadius, sphereRadius));
    if(Vector4Greater(cVector, VectorZero()) && Vector4Greater(bVector, VectorZero()))
        return MakeUnexpected(Failure{});

    const SIMDVectorSingle discriminantVector = VectorSubtract(VectorMultiply(bVector, bVector), cVector);
    if(Vector4Less(discriminantVector, VectorZero()))
        return MakeUnexpected(Failure{});

    const SIMDVectorSingle distance = VectorSubtract(VectorNegate(bVector), VectorSqrt(discriminantVector));
    return VectorGetX(VectorMax(VectorZero(), distance));
}

[[nodiscard]] inline Expected<f64> FOUNDATION_SIMD_CALL BoundingDoubleSphere::IntersectsRayValue(SIMDVectorDouble sphereValue, SIMDVectorDouble origin, SIMDVectorDouble direction)noexcept{
    const SIMDVectorDouble sphereRadius = CollisionDoubleDetail::SphereRadius(sphereValue);
    const SIMDVectorDouble localOrigin = VectorDoubleSubtract(origin, CollisionDoubleDetail::SphereCenter(sphereValue));
    const SIMDVectorDouble bVector = VectorDouble3Dot(localOrigin, direction);
    const SIMDVectorDouble cVector = VectorDoubleSubtract(VectorDouble3LengthSq(localOrigin), VectorDoubleMultiply(sphereRadius, sphereRadius));
    if(VectorDouble4Greater(cVector, VectorDoubleZero()) && VectorDouble4Greater(bVector, VectorDoubleZero()))
        return MakeUnexpected(Failure{});

    const SIMDVectorDouble discriminantVector = VectorDoubleSubtract(VectorDoubleMultiply(bVector, bVector), cVector);
    if(VectorDouble4Less(discriminantVector, VectorDoubleZero()))
        return MakeUnexpected(Failure{});

    const SIMDVectorDouble distance = VectorDoubleSubtract(VectorDoubleNegate(bVector), VectorDoubleSqrt(discriminantVector));
    return VectorDoubleGetX(VectorDoubleMax(VectorDoubleZero(), distance));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingSphere::ContainedByValue(
    SIMDVectorSingle sphereValue, SIMDVectorSingle plane0, SIMDVectorSingle plane1, SIMDVectorSingle plane2, SIMDVectorSingle plane3, SIMDVectorSingle plane4, SIMDVectorSingle plane5
)noexcept{
    const auto planeAt = [&](const usize index)noexcept{ return CollisionDetail::SelectPlane6(index, plane0, plane1, plane2, plane3, plane4, plane5); };
    return CollisionDetail::ContainmentFromSpherePlaneSeries(sphereValue, planeAt);
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleSphere::ContainedByValue(
    SIMDVectorDouble sphereValue, SIMDVectorDouble plane0, SIMDVectorDouble plane1, SIMDVectorDouble plane2, SIMDVectorDouble plane3, SIMDVectorDouble plane4, SIMDVectorDouble plane5
)noexcept{
    const auto planeAt = [&](const usize index)noexcept{ return CollisionDoubleDetail::SelectPlane6(index, plane0, plane1, plane2, plane3, plane4, plane5); };
    return CollisionDoubleDetail::ContainmentFromSpherePlaneSeries(sphereValue, planeAt);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline SIMDVectorSingle FOUNDATION_SIMD_CALL BoundingSphere::MergeSphereValues(SIMDVectorSingle sphereValue0, SIMDVectorSingle sphereValue1, b8& outDirectCopy, b8& outCopyFirst)noexcept{
    outDirectCopy = false;
    outCopyFirst = true;
    const SIMDVectorSingle center0 = CollisionDetail::SphereCenter(sphereValue0);
    const SIMDVectorSingle center1 = CollisionDetail::SphereCenter(sphereValue1);
    const SIMDVectorSingle radius0 = VectorSplatW(sphereValue0);
    const SIMDVectorSingle radius1 = VectorSplatW(sphereValue1);
    const SIMDVectorSingle delta = VectorSubtract(center1, center0);
    const SIMDVectorSingle distanceSquared = Vector3LengthSq(delta);
    const SIMDVectorSingle radiusDelta = VectorSubtract(radius0, radius1);

    if(Vector4GreaterOrEqual(VectorMultiply(radiusDelta, radiusDelta), distanceSquared)){
        outDirectCopy = true;
        outCopyFirst = Vector4GreaterOrEqual(radius0, radius1);
        return outCopyFirst ? sphereValue0 : sphereValue1;
    }

    const SIMDVectorSingle distance = VectorSqrt(distanceSquared);
    const SIMDVectorSingle newRadius = VectorMultiply(VectorAdd(distance, VectorAdd(radius0, radius1)), s_SIMDOneHalf);
    SIMDVectorSingle newCenter = center0;
    if(Vector4Greater(distance, VectorReplicate(CollisionDetail::s_RayEpsilon)))
        newCenter = VectorMultiplyAdd(delta, VectorDivide(VectorSubtract(newRadius, radius0), distance), center0);

    return CollisionDetail::SphereCenterRadius(newCenter, newRadius);
}

[[nodiscard]] inline SIMDVectorDouble FOUNDATION_SIMD_CALL BoundingDoubleSphere::MergeSphereValues(SIMDVectorDouble sphereValue0, SIMDVectorDouble sphereValue1, b8& outDirectCopy, b8& outCopyFirst)noexcept{
    outDirectCopy = false;
    outCopyFirst = true;
    const SIMDVectorDouble center0 = CollisionDoubleDetail::SphereCenter(sphereValue0);
    const SIMDVectorDouble center1 = CollisionDoubleDetail::SphereCenter(sphereValue1);
    const SIMDVectorDouble radius0 = VectorDoubleSplatW(sphereValue0);
    const SIMDVectorDouble radius1 = VectorDoubleSplatW(sphereValue1);
    const SIMDVectorDouble delta = VectorDoubleSubtract(center1, center0);
    const SIMDVectorDouble distanceSquared = VectorDouble3LengthSq(delta);
    const SIMDVectorDouble radiusDelta = VectorDoubleSubtract(radius0, radius1);

    if(VectorDouble4GreaterOrEqual(VectorDoubleMultiply(radiusDelta, radiusDelta), distanceSquared)){
        outDirectCopy = true;
        outCopyFirst = VectorDouble4GreaterOrEqual(radius0, radius1);
        return outCopyFirst ? sphereValue0 : sphereValue1;
    }

    const SIMDVectorDouble distance = VectorDoubleSqrt(distanceSquared);
    const SIMDVectorDouble newRadius = VectorDoubleMultiply(VectorDoubleAdd(distance, VectorDoubleAdd(radius0, radius1)), s_DoubleSIMDOneHalf);
    SIMDVectorDouble newCenter = center0;
    if(VectorDouble4Greater(distance, VectorDoubleReplicate(CollisionDoubleDetail::s_DoubleRayEpsilon)))
        newCenter = VectorDoubleMultiplyAdd(delta, VectorDoubleDivide(VectorDoubleSubtract(newRadius, radius0), distance), center0);

    return CollisionDoubleDetail::SphereCenterRadius(newCenter, newRadius);
}

[[nodiscard]] inline SIMDVectorSingle FOUNDATION_SIMD_CALL BoundingSphere::FromCenterExtentsValue(SIMDVectorSingle centerValue, SIMDVectorSingle extentsValue)noexcept{
    return CollisionDetail::SphereCenterRadius(centerValue, Vector3Length(extentsValue));
}

[[nodiscard]] inline SIMDVectorDouble FOUNDATION_SIMD_CALL BoundingDoubleSphere::FromCenterExtentsValue(SIMDVectorDouble centerValue, SIMDVectorDouble extentsValue)noexcept{
    return CollisionDoubleDetail::SphereCenterRadius(centerValue, VectorDouble3Length(extentsValue));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void BoundingSphere::CreateMerged(BoundingSphere& outSphere, const BoundingSphere& sphere0, const BoundingSphere& sphere1)noexcept{
    b8 directCopy = false;
    b8 copyFirst = true;
    const SIMDVectorSingle mergedValue = MergeSphereValues(LoadFloat(sphere0.centerRadius), LoadFloat(sphere1.centerRadius), directCopy, copyFirst);
    if(directCopy){
        outSphere = copyFirst ? sphere0 : sphere1;
        return;
    }

    StoreFloat(mergedValue, outSphere.centerRadius);
}

inline void BoundingDoubleSphere::CreateMerged(BoundingDoubleSphere& outSphere, const BoundingDoubleSphere& sphere0, const BoundingDoubleSphere& sphere1)noexcept{
    b8 directCopy = false;
    b8 copyFirst = true;
    const SIMDVectorDouble mergedValue = MergeSphereValues(LoadDouble(sphere0.centerRadius), LoadDouble(sphere1.centerRadius), directCopy, copyFirst);
    if(directCopy){
        outSphere = copyFirst ? sphere0 : sphere1;
        return;
    }

    StoreDouble(mergedValue, outSphere.centerRadius);
}

inline void BoundingSphere::CreateFromBoundingBox(BoundingSphere& outSphere, const BoundingBox& box)noexcept{
    StoreFloat(FromCenterExtentsValue(LoadFloat(box.center), LoadFloat(box.extents)), outSphere.centerRadius);
}

inline void BoundingSphere::CreateFromBoundingBox(BoundingSphere& outSphere, const BoundingOrientedBox& box)noexcept{
    StoreFloat(FromCenterExtentsValue(LoadFloat(box.center), LoadFloat(box.extents)), outSphere.centerRadius);
}

inline void BoundingDoubleSphere::CreateFromBoundingBox(BoundingDoubleSphere& outSphere, const BoundingDoubleBox& box)noexcept{
    StoreDouble(FromCenterExtentsValue(LoadDouble(box.center), LoadDouble(box.extents)), outSphere.centerRadius);
}

inline void BoundingDoubleSphere::CreateFromBoundingBox(BoundingDoubleSphere& outSphere, const BoundingDoubleOrientedBox& box)noexcept{
    StoreDouble(FromCenterExtentsValue(LoadDouble(box.center), LoadDouble(box.extents)), outSphere.centerRadius);
}

inline void BoundingSphere::CreateFromPoints(BoundingSphere& outSphere, const usize count, const Float3U& points, const usize stride)noexcept{
    FOUNDATION_ASSERT(count > 0u);
    SIMDVectorSingle centerVector = VectorZero();
    for(usize i = 0u; i < count; ++i)
        centerVector = VectorAdd(centerVector, LoadFloat(*VectorScalarDetail::StridePointer(MakeNotNull(&points), stride, i)));
    centerVector = VectorDivide(centerVector, VectorReplicate(static_cast<f32>(count)));

    SIMDVectorSingle radiusSq = VectorZero();
    for(usize i = 0u; i < count; ++i){
        const SIMDVectorSingle delta = VectorSubtract(LoadFloat(*VectorScalarDetail::StridePointer(MakeNotNull(&points), stride, i)), centerVector);
        radiusSq = VectorMax(radiusSq, Vector3LengthSq(delta));
    }

    StoreFloat(CollisionDetail::SphereCenterRadius(centerVector, VectorSqrt(radiusSq)), outSphere.centerRadius);
}

template<typename PointT> requires (IsSame_V<PointT, Double3> || IsSame_V<PointT, Double3U>)
inline void BoundingDoubleSphere::CreateFromPoints(BoundingDoubleSphere& outSphere, const usize count, const PointT& points, const usize stride)noexcept{
    FOUNDATION_ASSERT(count > 0u);
    FOUNDATION_ASSERT(stride >= sizeof(PointT));
    FOUNDATION_ASSERT(stride % alignof(PointT) == 0u);
    SIMDVectorDouble centerVector = VectorDoubleZero();
    for(usize i = 0u; i < count; ++i)
        centerVector = VectorDoubleAdd(centerVector, LoadDouble(*VectorScalarDetail::StridePointer(MakeNotNull(&points), stride, i)));
    centerVector = VectorDoubleDivide(centerVector, VectorDoubleReplicate(static_cast<f64>(count)));

    SIMDVectorDouble radiusSq = VectorDoubleZero();
    for(usize i = 0u; i < count; ++i){
        const SIMDVectorDouble delta = VectorDoubleSubtract(LoadDouble(*VectorScalarDetail::StridePointer(MakeNotNull(&points), stride, i)), centerVector);
        radiusSq = VectorDoubleMax(radiusSq, VectorDouble3LengthSq(delta));
    }

    StoreDouble(CollisionDoubleDetail::SphereCenterRadius(centerVector, VectorDoubleSqrt(radiusSq)), outSphere.centerRadius);
}

inline void BoundingSphere::CreateFromFrustum(BoundingSphere& outSphere, const BoundingFrustum& frustum)noexcept{
    const SIMDVectorSingle frustumOrigin = LoadFloat(frustum.origin);
    const SIMDVectorSingle frustumOrientation = LoadFloat(frustum.orientation);
    const SIMDVectorSingle slopes = CollisionDetail::FrustumCornerSlopes(frustum.rightSlope, frustum.leftSlope, frustum.topSlope, frustum.bottomSlope);
    const SIMDVectorSingle nearDepth = VectorReplicate(frustum.nearPlane);
    const SIMDVectorSingle farDepth = VectorReplicate(frustum.farPlane);
    const auto cornerAt = [&](const usize index)noexcept{
        return CollisionDetail::FrustumCornerFromSlopes(frustumOrigin, frustumOrientation, slopes, nearDepth, farDepth, static_cast<u32>(index));
    };
    StoreFloat(CollisionDetail::CreateSphereFromPointSeries<BoundingFrustum::s_CornerCount>(cornerAt), outSphere.centerRadius);
}

inline void BoundingDoubleSphere::CreateFromFrustum(BoundingDoubleSphere& outSphere, const BoundingDoubleFrustum& frustum)noexcept{
    const SIMDVectorDouble frustumOrigin = LoadDouble(frustum.origin);
    const SIMDVectorDouble frustumOrientation = LoadDouble(frustum.orientation);
    const SIMDVectorDouble slopes = CollisionDoubleDetail::FrustumCornerSlopes(frustum.rightSlope, frustum.leftSlope, frustum.topSlope, frustum.bottomSlope);
    const SIMDVectorDouble nearDepth = VectorDoubleReplicate(frustum.nearPlane);
    const SIMDVectorDouble farDepth = VectorDoubleReplicate(frustum.farPlane);
    const auto cornerAt = [&](const usize index)noexcept{
        return CollisionDoubleDetail::FrustumCornerFromSlopes(frustumOrigin, frustumOrientation, slopes, nearDepth, farDepth, index);
    };
    StoreDouble(CollisionDoubleDetail::CreateSphereFromPointSeries<BoundingDoubleFrustum::s_DoubleCornerCount>(cornerAt), outSphere.centerRadius);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingSphere::containsSphereValue(const SIMDVectorSingle sphereValue, const SIMDVectorSingle otherSphereValue)const noexcept{
    const SIMDVectorSingle sphereRadius = VectorSplatW(sphereValue);
    const SIMDVectorSingle otherRadius = VectorSplatW(otherSphereValue);
    const SIMDVectorSingle delta = VectorSubtract(CollisionDetail::SphereCenter(otherSphereValue), CollisionDetail::SphereCenter(sphereValue));
    const SIMDVectorSingle distanceSq = Vector3LengthSq(delta);
    if(Vector4GreaterOrEqual(sphereRadius, otherRadius)){
        const SIMDVectorSingle radiusDelta = VectorSubtract(sphereRadius, otherRadius);
        if(Vector4LessOrEqual(distanceSq, VectorMultiply(radiusDelta, radiusDelta)))
            return ContainmentType::Contains;
    }

    const SIMDVectorSingle radiusSum = VectorAdd(sphereRadius, otherRadius);
    if(Vector4Greater(distanceSq, VectorMultiply(radiusSum, radiusSum)))
        return ContainmentType::Disjoint;
    return ContainmentType::Intersects;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleSphere::containsSphereValue(const SIMDVectorDouble sphereValue, const SIMDVectorDouble otherSphereValue)const noexcept{
    const SIMDVectorDouble sphereRadius = VectorDoubleSplatW(sphereValue);
    const SIMDVectorDouble otherRadius = VectorDoubleSplatW(otherSphereValue);
    const SIMDVectorDouble delta = VectorDoubleSubtract(CollisionDoubleDetail::SphereCenter(otherSphereValue), CollisionDoubleDetail::SphereCenter(sphereValue));
    const SIMDVectorDouble distanceSq = VectorDouble3LengthSq(delta);
    if(VectorDouble4GreaterOrEqual(sphereRadius, otherRadius)){
        const SIMDVectorDouble radiusDelta = VectorDoubleSubtract(sphereRadius, otherRadius);
        if(VectorDouble4LessOrEqual(distanceSq, VectorDoubleMultiply(radiusDelta, radiusDelta)))
            return ContainmentType::Contains;
    }

    const SIMDVectorDouble radiusSum = VectorDoubleAdd(sphereRadius, otherRadius);
    if(VectorDouble4Greater(distanceSq, VectorDoubleMultiply(radiusSum, radiusSum)))
        return ContainmentType::Disjoint;
    return ContainmentType::Intersects;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingSphere::containsBoxValues(const SIMDVectorSingle sphereValue, const SIMDVectorSingle boxCenter, const SIMDVectorSingle boxExtents)const noexcept{
    if(!intersectsBoxValues(sphereValue, boxCenter, boxExtents))
        return ContainmentType::Disjoint;

    const auto cornerAt = [&](const usize index)noexcept{ return CollisionDetail::AabbCorner(boxCenter, boxExtents, static_cast<u32>(index)); };
    if(CollisionDetail::PointSeriesInsideSphere<BoundingBox::s_CornerCount>(cornerAt, CollisionDetail::SphereCenter(sphereValue), CollisionDetail::SphereRadius(sphereValue)))
        return ContainmentType::Contains;
    return ContainmentType::Intersects;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleSphere::containsBoxValues(const SIMDVectorDouble sphereValue, const SIMDVectorDouble boxCenter, const SIMDVectorDouble boxExtents)const noexcept{
    if(!intersectsBoxValues(sphereValue, boxCenter, boxExtents))
        return ContainmentType::Disjoint;

    const auto cornerAt = [&](const usize index)noexcept{ return CollisionDoubleDetail::AabbCorner(boxCenter, boxExtents, index); };
    if(CollisionDoubleDetail::PointSeriesInsideSphere<BoundingDoubleBox::s_DoubleCornerCount>(cornerAt, CollisionDoubleDetail::SphereCenter(sphereValue), CollisionDoubleDetail::SphereRadius(sphereValue)))
        return ContainmentType::Contains;
    return ContainmentType::Intersects;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingSphere::containsOrientedBoxValues(
    const SIMDVectorSingle sphereValue,
    const SIMDVectorSingle boxCenter,
    const SIMDVectorSingle boxExtents,
    const SIMDVectorSingle boxOrientation
)const noexcept{
    if(!intersectsOrientedBoxValues(sphereValue, boxCenter, boxExtents, boxOrientation))
        return ContainmentType::Disjoint;

    SIMDVectorSingle axis0{};
    SIMDVectorSingle axis1{};
    SIMDVectorSingle axis2{};
    CollisionDetail::ObbCornerAxes(boxExtents, boxOrientation, axis0, axis1, axis2);
    const auto cornerAt = [&](const usize index)noexcept{ return CollisionDetail::ObbCornerFromAxes(boxCenter, axis0, axis1, axis2, static_cast<u32>(index)); };
    if(CollisionDetail::PointSeriesInsideSphere<BoundingOrientedBox::s_CornerCount>(cornerAt, CollisionDetail::SphereCenter(sphereValue), CollisionDetail::SphereRadius(sphereValue)))
        return ContainmentType::Contains;
    return ContainmentType::Intersects;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleSphere::containsOrientedBoxValues(
    const SIMDVectorDouble sphereValue, const SIMDVectorDouble boxCenter, const SIMDVectorDouble boxExtents, const SIMDVectorDouble boxOrientation
)const noexcept{
    if(!intersectsOrientedBoxValues(sphereValue, boxCenter, boxExtents, boxOrientation))
        return ContainmentType::Disjoint;

    SIMDVectorDouble axis0{};
    SIMDVectorDouble axis1{};
    SIMDVectorDouble axis2{};
    CollisionDoubleDetail::ObbCornerAxes(boxExtents, boxOrientation, axis0, axis1, axis2);
    const auto cornerAt = [&](const usize index)noexcept{ return CollisionDoubleDetail::ObbCornerFromAxes(boxCenter, axis0, axis1, axis2, index); };
    if(CollisionDoubleDetail::PointSeriesInsideSphere<BoundingDoubleOrientedBox::s_DoubleCornerCount>(cornerAt, CollisionDoubleDetail::SphereCenter(sphereValue), CollisionDoubleDetail::SphereRadius(sphereValue)))
        return ContainmentType::Contains;
    return ContainmentType::Intersects;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingSphere::containsFrustumValues(
    const SIMDVectorSingle sphereValue, const SIMDVectorSingle frustumOrigin, const SIMDVectorSingle frustumOrientation, const f32 rightSlopeValue, const f32 leftSlopeValue, const f32 topSlopeValue, const f32 bottomSlopeValue, const f32 nearPlaneValue,
    const f32 farPlaneValue
)const noexcept{
    const SIMDVectorSingle slopes = CollisionDetail::FrustumCornerSlopes(rightSlopeValue, leftSlopeValue, topSlopeValue, bottomSlopeValue);
    const SIMDVectorSingle nearDepth = VectorReplicate(nearPlaneValue);
    const SIMDVectorSingle farDepth = VectorReplicate(farPlaneValue);
    const auto cornerAt = [&](const usize index)noexcept{
        return CollisionDetail::FrustumCornerFromSlopes(frustumOrigin, frustumOrientation, slopes, nearDepth, farDepth, static_cast<u32>(index));
    };
    if(CollisionDetail::PointSeriesInsideSphere<BoundingFrustum::s_CornerCount>(cornerAt, CollisionDetail::SphereCenter(sphereValue), CollisionDetail::SphereRadius(sphereValue)))
        return ContainmentType::Contains;
    return ContainmentType::Intersects;
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleSphere::containsFrustumValues(
    const SIMDVectorDouble sphereValue, const SIMDVectorDouble frustumOrigin, const SIMDVectorDouble frustumOrientation, const f64 rightSlopeValue, const f64 leftSlopeValue, const f64 topSlopeValue, const f64 bottomSlopeValue, const f64 nearPlaneValue,
    const f64 farPlaneValue
)const noexcept{
    const SIMDVectorDouble slopes = CollisionDoubleDetail::FrustumCornerSlopes(rightSlopeValue, leftSlopeValue, topSlopeValue, bottomSlopeValue);
    const SIMDVectorDouble nearDepth = VectorDoubleReplicate(nearPlaneValue);
    const SIMDVectorDouble farDepth = VectorDoubleReplicate(farPlaneValue);
    const auto cornerAt = [&](const usize index)noexcept{
        return CollisionDoubleDetail::FrustumCornerFromSlopes(frustumOrigin, frustumOrientation, slopes, nearDepth, farDepth, index);
    };
    if(CollisionDoubleDetail::PointSeriesInsideSphere<BoundingDoubleFrustum::s_DoubleCornerCount>(cornerAt, CollisionDoubleDetail::SphereCenter(sphereValue), CollisionDoubleDetail::SphereRadius(sphereValue)))
        return ContainmentType::Contains;
    return ContainmentType::Intersects;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingSphere::intersectsSphereValue(const SIMDVectorSingle sphereValue, const SIMDVectorSingle otherSphereValue)const noexcept{
    const SIMDVectorSingle radiusSum = VectorAdd(CollisionDetail::SphereRadius(sphereValue), CollisionDetail::SphereRadius(otherSphereValue));
    const SIMDVectorSingle delta = VectorSubtract(CollisionDetail::SphereCenter(otherSphereValue), CollisionDetail::SphereCenter(sphereValue));
    return CollisionDetail::Vector4AllTrue(VectorLessOrEqual(Vector3LengthSq(delta), VectorMultiply(radiusSum, radiusSum)));
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingDoubleSphere::intersectsSphereValue(const SIMDVectorDouble sphereValue, const SIMDVectorDouble otherSphereValue)const noexcept{
    const SIMDVectorDouble radiusSum = VectorDoubleAdd(CollisionDoubleDetail::SphereRadius(sphereValue), CollisionDoubleDetail::SphereRadius(otherSphereValue));
    const SIMDVectorDouble delta = VectorDoubleSubtract(CollisionDoubleDetail::SphereCenter(otherSphereValue), CollisionDoubleDetail::SphereCenter(sphereValue));
    return CollisionDoubleDetail::VectorDouble4AllTrue(VectorDoubleLessOrEqual(VectorDouble3LengthSq(delta), VectorDoubleMultiply(radiusSum, radiusSum)));
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingSphere::intersectsBoxValues(const SIMDVectorSingle sphereValue, const SIMDVectorSingle boxCenter, const SIMDVectorSingle boxExtents)const noexcept{
    SIMDVectorSingle minBounds{};
    SIMDVectorSingle maxBounds{};
    CollisionDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    const SIMDVectorSingle centerVector = CollisionDetail::SphereCenter(sphereValue);
    const SIMDVectorSingle sphereRadius = CollisionDetail::SphereRadius(sphereValue);
    const SIMDVectorSingle closestPoint = CollisionDetail::ClosestPointOnMinMax(centerVector, minBounds, maxBounds);
    return CollisionDetail::Vector4AllTrue(VectorLessOrEqual(Vector3LengthSq(VectorSubtract(closestPoint, centerVector)), VectorMultiply(sphereRadius, sphereRadius)));
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingDoubleSphere::intersectsBoxValues(const SIMDVectorDouble sphereValue, const SIMDVectorDouble boxCenter, const SIMDVectorDouble boxExtents)const noexcept{
    SIMDVectorDouble minBounds{};
    SIMDVectorDouble maxBounds{};
    CollisionDoubleDetail::MinMaxFromCenterExtents(boxCenter, boxExtents, minBounds, maxBounds);
    const SIMDVectorDouble centerVector = CollisionDoubleDetail::SphereCenter(sphereValue);
    const SIMDVectorDouble sphereRadius = CollisionDoubleDetail::SphereRadius(sphereValue);
    const SIMDVectorDouble closestPoint = CollisionDoubleDetail::ClosestPointOnMinMax(centerVector, minBounds, maxBounds);
    return CollisionDoubleDetail::VectorDouble4AllTrue(VectorDoubleLessOrEqual(VectorDouble3LengthSq(VectorDoubleSubtract(closestPoint, centerVector)), VectorDoubleMultiply(sphereRadius, sphereRadius)));
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingSphere::intersectsOrientedBoxValues(const SIMDVectorSingle sphereValue, const SIMDVectorSingle boxCenter, const SIMDVectorSingle boxExtents, const SIMDVectorSingle boxOrientation)const noexcept{
    const SIMDVectorSingle sphereRadius = CollisionDetail::SphereRadius(sphereValue);
    const SIMDVectorSingle localCenter = CollisionDetail::PointToObbLocal(CollisionDetail::SphereCenter(sphereValue), boxCenter, boxOrientation);
    const SIMDVectorSingle closestPoint = CollisionDetail::ClosestPointOnMinMax(localCenter, VectorNegate(boxExtents), boxExtents);
    return CollisionDetail::Vector4AllTrue(VectorLessOrEqual(Vector3LengthSq(VectorSubtract(closestPoint, localCenter)), VectorMultiply(sphereRadius, sphereRadius)));
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingDoubleSphere::intersectsOrientedBoxValues(const SIMDVectorDouble sphereValue, const SIMDVectorDouble boxCenter, const SIMDVectorDouble boxExtents, const SIMDVectorDouble boxOrientation)const noexcept{
    const SIMDVectorDouble sphereRadius = CollisionDoubleDetail::SphereRadius(sphereValue);
    const SIMDVectorDouble localCenter = CollisionDoubleDetail::PointToObbLocal(CollisionDoubleDetail::SphereCenter(sphereValue), boxCenter, boxOrientation);
    const SIMDVectorDouble closestPoint = CollisionDoubleDetail::ClosestPointOnMinMax(localCenter, VectorDoubleNegate(boxExtents), boxExtents);
    return CollisionDoubleDetail::VectorDouble4AllTrue(VectorDoubleLessOrEqual(VectorDouble3LengthSq(VectorDoubleSubtract(closestPoint, localCenter)), VectorDoubleMultiply(sphereRadius, sphereRadius)));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void FOUNDATION_SIMD_CALL BoundingSphere::transform(BoundingSphere& outSphere, const SIMDMatrix& matrix)const noexcept{
    StoreFloat(TransformSphereValue(LoadFloat(centerRadius), matrix), outSphere.centerRadius);
}

inline void FOUNDATION_SIMD_CALL BoundingSphere::transform(BoundingSphere& outSphere, const f32 scale, const SIMDVectorSingle rotation, const SIMDVectorSingle translation)const noexcept{
    StoreFloat(TransformSphereValue(LoadFloat(centerRadius), scale, rotation, translation), outSphere.centerRadius);
}

inline void FOUNDATION_SIMD_CALL BoundingDoubleSphere::transform(BoundingDoubleSphere& outSphere, const SIMDMatrixDouble& matrix)const noexcept{
    StoreDouble(TransformSphereValue(LoadDouble(centerRadius), matrix), outSphere.centerRadius);
}

inline void FOUNDATION_SIMD_CALL BoundingDoubleSphere::transform(BoundingDoubleSphere& outSphere, const f64 scale, const SIMDVectorDouble rotation, const SIMDVectorDouble translation)const noexcept{
    StoreDouble(TransformSphereValue(LoadDouble(centerRadius), scale, rotation, translation), outSphere.centerRadius);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingSphere::contains(const SIMDVectorSingle point)const noexcept{
    return ContainsPointValue(LoadFloat(centerRadius), point);
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingSphere::contains(const SIMDVectorSingle v0, const SIMDVectorSingle v1, const SIMDVectorSingle v2)const noexcept{
    return ContainsTriangleValue(LoadFloat(centerRadius), v0, v1, v2);
}

[[nodiscard]] inline ContainmentType::Enum BoundingSphere::contains(const BoundingSphere& sphere)const noexcept{
    return containsSphereValue(LoadFloat(centerRadius), LoadFloat(sphere.centerRadius));
}

[[nodiscard]] inline ContainmentType::Enum BoundingSphere::contains(const BoundingBox& box)const noexcept{
    return containsBoxValues(LoadFloat(centerRadius), LoadFloat(box.center), LoadFloat(box.extents));
}

[[nodiscard]] inline ContainmentType::Enum BoundingSphere::contains(const BoundingOrientedBox& box)const noexcept{
    return containsOrientedBoxValues(LoadFloat(centerRadius), LoadFloat(box.center), LoadFloat(box.extents), LoadFloat(box.orientation));
}

[[nodiscard]] inline ContainmentType::Enum BoundingSphere::contains(const BoundingFrustum& frustum)const noexcept{
    if(!intersects(frustum))
        return ContainmentType::Disjoint;
    return containsFrustumValues(LoadFloat(centerRadius), LoadFloat(frustum.origin), LoadFloat(frustum.orientation), frustum.rightSlope, frustum.leftSlope, frustum.topSlope, frustum.bottomSlope, frustum.nearPlane, frustum.farPlane);
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleSphere::contains(const SIMDVectorDouble point)const noexcept{
    return ContainsPointValue(LoadDouble(centerRadius), point);
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleSphere::contains(const SIMDVectorDouble v0, const SIMDVectorDouble v1, const SIMDVectorDouble v2)const noexcept{
    return ContainsTriangleValue(LoadDouble(centerRadius), v0, v1, v2);
}

[[nodiscard]] inline ContainmentType::Enum BoundingDoubleSphere::contains(const BoundingDoubleSphere& sphere)const noexcept{
    return containsSphereValue(LoadDouble(centerRadius), LoadDouble(sphere.centerRadius));
}

[[nodiscard]] inline ContainmentType::Enum BoundingDoubleSphere::contains(const BoundingDoubleBox& box)const noexcept{
    return containsBoxValues(LoadDouble(centerRadius), LoadDouble(box.center), LoadDouble(box.extents));
}

[[nodiscard]] inline ContainmentType::Enum BoundingDoubleSphere::contains(const BoundingDoubleOrientedBox& box)const noexcept{
    return containsOrientedBoxValues(LoadDouble(centerRadius), LoadDouble(box.center), LoadDouble(box.extents), LoadDouble(box.orientation));
}

[[nodiscard]] inline ContainmentType::Enum BoundingDoubleSphere::contains(const BoundingDoubleFrustum& frustum)const noexcept{
    if(!intersects(frustum))
        return ContainmentType::Disjoint;
    return containsFrustumValues(LoadDouble(centerRadius), LoadDouble(frustum.origin), LoadDouble(frustum.orientation), frustum.rightSlope, frustum.leftSlope, frustum.topSlope, frustum.bottomSlope, frustum.nearPlane, frustum.farPlane);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 BoundingSphere::intersects(const BoundingSphere& sphere)const noexcept{
    return intersectsSphereValue(LoadFloat(centerRadius), LoadFloat(sphere.centerRadius));
}

[[nodiscard]] inline b8 BoundingSphere::intersects(const BoundingBox& box)const noexcept{
    return intersectsBoxValues(LoadFloat(centerRadius), LoadFloat(box.center), LoadFloat(box.extents));
}

[[nodiscard]] inline b8 BoundingSphere::intersects(const BoundingOrientedBox& box)const noexcept{
    return intersectsOrientedBoxValues(LoadFloat(centerRadius), LoadFloat(box.center), LoadFloat(box.extents), LoadFloat(box.orientation));
}

[[nodiscard]] inline b8 BoundingSphere::intersects(const BoundingFrustum& frustum)const noexcept{
    return FrustumTests::IntersectsSphere(LoadFloat(frustum.origin), LoadFloat(frustum.orientation), frustum.rightSlope, frustum.leftSlope, frustum.topSlope, frustum.bottomSlope, frustum.nearPlane, frustum.farPlane, LoadFloat(centerRadius));
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingSphere::intersects(const SIMDVectorSingle v0, const SIMDVectorSingle v1, const SIMDVectorSingle v2)const noexcept{
    return IntersectsTriangleValue(LoadFloat(centerRadius), v0, v1, v2);
}

[[nodiscard]] inline PlaneIntersectionType::Enum FOUNDATION_SIMD_CALL BoundingSphere::intersects(const SIMDVectorSingle plane)const noexcept{
    return IntersectsPlaneValue(LoadFloat(centerRadius), plane);
}

[[nodiscard]] inline Expected<f32> FOUNDATION_SIMD_CALL BoundingSphere::intersects(SIMDVectorSingle origin, SIMDVectorSingle direction)const noexcept{
    return IntersectsRayValue(LoadFloat(centerRadius), origin, direction);
}

[[nodiscard]] inline b8 BoundingDoubleSphere::intersects(const BoundingDoubleSphere& sphere)const noexcept{
    return intersectsSphereValue(LoadDouble(centerRadius), LoadDouble(sphere.centerRadius));
}

[[nodiscard]] inline b8 BoundingDoubleSphere::intersects(const BoundingDoubleBox& box)const noexcept{
    return intersectsBoxValues(LoadDouble(centerRadius), LoadDouble(box.center), LoadDouble(box.extents));
}

[[nodiscard]] inline b8 BoundingDoubleSphere::intersects(const BoundingDoubleOrientedBox& box)const noexcept{
    return intersectsOrientedBoxValues(LoadDouble(centerRadius), LoadDouble(box.center), LoadDouble(box.extents), LoadDouble(box.orientation));
}

[[nodiscard]] inline b8 BoundingDoubleSphere::intersects(const BoundingDoubleFrustum& frustum)const noexcept{
    return FrustumDoubleTests::IntersectsSphere(LoadDouble(frustum.origin), LoadDouble(frustum.orientation), frustum.rightSlope, frustum.leftSlope, frustum.topSlope, frustum.bottomSlope, frustum.nearPlane, frustum.farPlane, LoadDouble(centerRadius));
}

[[nodiscard]] inline b8 FOUNDATION_SIMD_CALL BoundingDoubleSphere::intersects(const SIMDVectorDouble v0, const SIMDVectorDouble v1, const SIMDVectorDouble v2)const noexcept{
    return IntersectsTriangleValue(LoadDouble(centerRadius), v0, v1, v2);
}

[[nodiscard]] inline PlaneIntersectionType::Enum FOUNDATION_SIMD_CALL BoundingDoubleSphere::intersects(const SIMDVectorDouble plane)const noexcept{
    return IntersectsPlaneValue(LoadDouble(centerRadius), plane);
}

[[nodiscard]] inline Expected<f64> FOUNDATION_SIMD_CALL BoundingDoubleSphere::intersects(SIMDVectorDouble origin, SIMDVectorDouble direction)const noexcept{
    return IntersectsRayValue(LoadDouble(centerRadius), origin, direction);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingSphere::containedBy(SIMDVectorSingle plane0, SIMDVectorSingle plane1, SIMDVectorSingle plane2, SIMDVectorSingle plane3, SIMDVectorSingle plane4, SIMDVectorSingle plane5)const noexcept{
    return ContainedByValue(LoadFloat(centerRadius), plane0, plane1, plane2, plane3, plane4, plane5);
}

[[nodiscard]] inline ContainmentType::Enum FOUNDATION_SIMD_CALL BoundingDoubleSphere::containedBy(
    SIMDVectorDouble plane0,
    SIMDVectorDouble plane1,
    SIMDVectorDouble plane2,
    SIMDVectorDouble plane3,
    SIMDVectorDouble plane4,
    SIMDVectorDouble plane5
)const noexcept{
    return ContainedByValue(LoadDouble(centerRadius), plane0, plane1, plane2, plane3, plane4, plane5);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

