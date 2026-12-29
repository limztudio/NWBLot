// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/handles.h>
#include <global/span.h>
#include <global/simplemath.h>
#include <global/simd/convert_load.h>
#include <global/simd/convert_store.h>
#include <global/simd/vector_arithmetic.h>
#include <global/simd/vector_compare.h>
#include <global/simd/vector3.h>

#include <type_traits>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuCpuRayConstants{
    inline constexpr u32 s_RayFlagNone = 0x00u;
    inline constexpr u32 s_RayFlagForceOpaque = 0x01u;
    inline constexpr u32 s_RayFlagForceNonOpaque = 0x02u;
    inline constexpr u32 s_RayFlagAcceptFirstHitAndEndSearch = 0x04u;
    inline constexpr u32 s_RayFlagSkipClosestHitShader = 0x08u;
    inline constexpr u32 s_RayFlagCullBackFacingTriangles = 0x10u;
    inline constexpr u32 s_RayFlagCullFrontFacingTriangles = 0x20u;
    inline constexpr u32 s_RayFlagCullOpaque = 0x40u;
    inline constexpr u32 s_RayFlagCullNonOpaque = 0x80u;
    inline constexpr u32 s_RayFlagSkipTriangles = 0x100u;
    inline constexpr u32 s_RayFlagSkipProceduralPrimitives = 0x200u;

    inline constexpr u32 s_CommittedNothing = 0u;
    inline constexpr u32 s_CommittedTriangleHit = 1u;
    inline constexpr u32 s_CommittedProceduralPrimitiveHit = 2u;
    inline constexpr u32 s_CandidateNonOpaqueTriangle = 0u;
    inline constexpr u32 s_CandidateProceduralPrimitive = 1u;
    inline constexpr u32 s_HitKindTriangleFrontFace = 0xFEu;
    inline constexpr u32 s_HitKindTriangleBackFace = 0xFFu;
};


struct GpuCpuRayDesc{
    Float3U Origin{};
    f32 TMin = 0.0f;
    Float3U Direction{};
    f32 TMax = 0.0f;
};


struct GpuCpuAccelTriangle{
    Float3U v0{};
    Float3U v1{};
    Float3U v2{};
    u32 instanceId = 0u;
    u32 instanceIndex = 0u;
    u32 primitiveIndex = 0u;
    u32 geometryIndex = 0u;
    u32 instanceMask = 0xFFu;
    b8 isOpaque = true;
    Float34U objectToWorld3x4 = []()noexcept{
        Float34U m{};
        m._11 = 1.0f;
        m._22 = 1.0f;
        m._33 = 1.0f;
        return m;
    }();
    Float34U worldToObject3x4 = []()noexcept{
        Float34U m{};
        m._11 = 1.0f;
        m._22 = 1.0f;
        m._33 = 1.0f;
        return m;
    }();
};


struct GpuCpuAccelStruct{
    Span<const GpuCpuAccelTriangle> triangles{};


    constexpr GpuCpuAccelStruct()noexcept = default;
    constexpr GpuCpuAccelStruct(const Span<const GpuCpuAccelTriangle> inTriangles)noexcept
        : triangles(inTriangles)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<const GpuCpuAccelTriangle>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuAccelStruct>)
        && requires(const ContainerT& c){ Span<const GpuCpuAccelTriangle>(c.data(), c.size()); }
    constexpr GpuCpuAccelStruct(const ContainerT& inTriangles)noexcept
        : triangles(inTriangles.data(), inTriangles.size())
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{ return triangles.data() != nullptr; }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return triangles.empty(); }
    [[nodiscard]] constexpr usize size()const noexcept{ return triangles.size(); }
    [[nodiscard]] constexpr const GpuCpuAccelStruct& get()const noexcept{ return *this; }
    [[nodiscard]] constexpr const GpuCpuAccelStruct& getUniform()const noexcept{ return *this; }
};


struct GpuDualAccelStruct{
    GpuAccelStruct gpu{};
    GpuCpuAccelStruct cpu{};


    constexpr GpuDualAccelStruct()noexcept = default;
    constexpr GpuDualAccelStruct(const GpuAccelStruct inGpu, const GpuCpuAccelStruct inCpu)noexcept
        : gpu(inGpu)
        , cpu(inCpu)
    {}
    constexpr GpuDualAccelStruct(const GpuAccelStruct inGpu, const Span<const GpuCpuAccelTriangle> inTriangles)noexcept
        : gpu(inGpu)
        , cpu(inTriangles)
    {}


    [[nodiscard]] constexpr b8 validGpu()const noexcept{ return gpu.valid(); }
    [[nodiscard]] constexpr b8 validCpu()const noexcept{ return cpu.valid(); }
    [[nodiscard]] constexpr b8 canRunCpu()const noexcept{ return validCpu(); }
    [[nodiscard]] constexpr u64 pendingUploadBytes()const noexcept{ return 0u; }
    [[nodiscard]] constexpr b8 valid()const noexcept{ return gpu.valid() || cpu.valid(); }
};


template<u32 StaticFlags = 0u>
struct GpuCpuRayQuery{
    GpuCpuAccelStruct m_accel{};
    GpuCpuRayDesc m_ray{};
    u32 m_rayFlags = StaticFlags;
    u32 m_instanceMask = 0xFFu;
    usize m_cursor = 0u;
    b8 m_done = true;

    u32 m_committedStatus = GpuCpuRayConstants::s_CommittedNothing;
    f32 m_committedT = 0.0f;
    u32 m_committedInstanceId = 0u;
    u32 m_committedInstanceIndex = 0u;
    u32 m_committedPrimitiveIndex = 0u;
    u32 m_committedGeometryIndex = 0u;
    Float2U m_committedBary{};
    b8 m_committedFrontFace = true;
    Float34U m_committedObjectToWorld3x4 = Identity3x4();
    Float34U m_committedWorldToObject3x4 = Identity3x4();

    b8 m_hasCandidate = false;
    u32 m_candidateType = GpuCpuRayConstants::s_CandidateNonOpaqueTriangle;
    f32 m_candidateT = 0.0f;
    u32 m_candidateInstanceId = 0u;
    u32 m_candidateInstanceIndex = 0u;
    u32 m_candidatePrimitiveIndex = 0u;
    u32 m_candidateGeometryIndex = 0u;
    Float2U m_candidateBary{};
    b8 m_candidateFrontFace = true;
    Float34U m_candidateObjectToWorld3x4 = Identity3x4();
    Float34U m_candidateWorldToObject3x4 = Identity3x4();


    [[nodiscard]] static Float34U Identity3x4()noexcept{
        Float34U m{};
        m._11 = 1.0f;
        m._22 = 1.0f;
        m._33 = 1.0f;
        return m;
    }

    void TraceRayInline(
        const GpuCpuAccelStruct& accel,
        const u32 rayFlags,
        const u32 instanceMask,
        const GpuCpuRayDesc& ray
    )noexcept{
        m_accel = accel;
        m_ray = ray;
        m_rayFlags = StaticFlags | rayFlags;
        m_instanceMask = instanceMask;
        m_cursor = 0u;
        m_committedStatus = GpuCpuRayConstants::s_CommittedNothing;
        m_committedT = ray.TMax;
        m_committedObjectToWorld3x4 = Identity3x4();
        m_committedWorldToObject3x4 = Identity3x4();
        m_hasCandidate = false;
        m_candidateType = GpuCpuRayConstants::s_CandidateNonOpaqueTriangle;
        m_candidateObjectToWorld3x4 = Identity3x4();
        m_candidateWorldToObject3x4 = Identity3x4();
        m_done = !accel.valid() || accel.empty() || ray.TMax < ray.TMin;
    }

    [[nodiscard]] b8 Proceed()noexcept{
        m_hasCandidate = false;
        if(m_done)
            return false;
        if((m_rayFlags & GpuCpuRayConstants::s_RayFlagSkipTriangles) != 0u){
            m_done = true;
            return false;
        }
        const SIMDVectorSingle rayOrg = LoadFloat(m_ray.Origin);
        const SIMDVectorSingle rayDir = LoadFloat(m_ray.Direction);
        while(m_cursor < m_accel.triangles.size()){
            const GpuCpuAccelTriangle& tri = m_accel.triangles[m_cursor++];
            if((tri.instanceMask & m_instanceMask) == 0u)
                continue;
            b8 opaque = tri.isOpaque;
            if((m_rayFlags & GpuCpuRayConstants::s_RayFlagForceOpaque) != 0u)
                opaque = true;
            else if((m_rayFlags & GpuCpuRayConstants::s_RayFlagForceNonOpaque) != 0u)
                opaque = false;
            if(opaque && (m_rayFlags & GpuCpuRayConstants::s_RayFlagCullOpaque) != 0u)
                continue;
            if(!opaque && (m_rayFlags & GpuCpuRayConstants::s_RayFlagCullNonOpaque) != 0u)
                continue;

            const SIMDVectorSingle v0 = LoadFloat(tri.v0);
            const SIMDVectorSingle e1 = VectorSubtract(LoadFloat(tri.v1), v0);
            const SIMDVectorSingle e2 = VectorSubtract(LoadFloat(tri.v2), v0);
            const SIMDVectorSingle pvec = Vector3Cross(rayDir, e2);
            const f32 det = VectorGetX(Vector3Dot(e1, pvec));
            if(det > -1e-7f && det < 1e-7f)
                continue;
            const b8 frontFace = (det > 0.0f);
            if(!frontFace && (m_rayFlags & GpuCpuRayConstants::s_RayFlagCullBackFacingTriangles) != 0u)
                continue;
            if(frontFace && (m_rayFlags & GpuCpuRayConstants::s_RayFlagCullFrontFacingTriangles) != 0u)
                continue;

            const f32 invDet = 1.0f / det;
            const SIMDVectorSingle tvec = VectorSubtract(rayOrg, v0);
            const f32 u = VectorGetX(Vector3Dot(tvec, pvec)) * invDet;
            if(u < 0.0f || u > 1.0f)
                continue;
            const SIMDVectorSingle qvec = Vector3Cross(tvec, e1);
            const f32 v = VectorGetX(Vector3Dot(rayDir, qvec)) * invDet;
            if(v < 0.0f || (u + v) > 1.0f)
                continue;
            const f32 t = VectorGetX(Vector3Dot(e2, qvec)) * invDet;
            if(t < m_ray.TMin || t > m_committedT)
                continue;

            if(opaque){
                m_committedStatus = GpuCpuRayConstants::s_CommittedTriangleHit;
                m_committedT = t;
                m_committedInstanceId = tri.instanceId;
                m_committedInstanceIndex = tri.instanceIndex;
                m_committedPrimitiveIndex = tri.primitiveIndex;
                m_committedGeometryIndex = tri.geometryIndex;
                m_committedBary = Float2U(u, v);
                m_committedFrontFace = frontFace;
                m_committedObjectToWorld3x4 = tri.objectToWorld3x4;
                m_committedWorldToObject3x4 = tri.worldToObject3x4;
                if((m_rayFlags & GpuCpuRayConstants::s_RayFlagAcceptFirstHitAndEndSearch) != 0u){
                    m_done = true;
                    return false;
                }
            }
            else{
                m_hasCandidate = true;
                m_candidateType = GpuCpuRayConstants::s_CandidateNonOpaqueTriangle;
                m_candidateT = t;
                m_candidateInstanceId = tri.instanceId;
                m_candidateInstanceIndex = tri.instanceIndex;
                m_candidatePrimitiveIndex = tri.primitiveIndex;
                m_candidateGeometryIndex = tri.geometryIndex;
                m_candidateBary = Float2U(u, v);
                m_candidateFrontFace = frontFace;
                m_candidateObjectToWorld3x4 = tri.objectToWorld3x4;
                m_candidateWorldToObject3x4 = tri.worldToObject3x4;
                return true;
            }
        }
        m_done = true;
        return false;
    }

    void CommitNonOpaqueTriangleHit()noexcept{
        if(!m_hasCandidate)
            return;
        m_committedStatus = GpuCpuRayConstants::s_CommittedTriangleHit;
        m_committedT = m_candidateT;
        m_committedInstanceId = m_candidateInstanceId;
        m_committedInstanceIndex = m_candidateInstanceIndex;
        m_committedPrimitiveIndex = m_candidatePrimitiveIndex;
        m_committedGeometryIndex = m_candidateGeometryIndex;
        m_committedBary = m_candidateBary;
        m_committedFrontFace = m_candidateFrontFace;
        m_committedObjectToWorld3x4 = m_candidateObjectToWorld3x4;
        m_committedWorldToObject3x4 = m_candidateWorldToObject3x4;
        if((m_rayFlags & GpuCpuRayConstants::s_RayFlagAcceptFirstHitAndEndSearch) != 0u)
            m_done = true;
    }

    void Abort()noexcept{
        m_hasCandidate = false;
        m_done = true;
    }

    [[nodiscard]] constexpr u32 CommittedStatus()const noexcept{ return m_committedStatus; }
    [[nodiscard]] constexpr f32 CommittedRayT()const noexcept{ return m_committedT; }
    [[nodiscard]] constexpr u32 CommittedInstanceID()const noexcept{ return m_committedInstanceId; }
    [[nodiscard]] constexpr u32 CommittedInstanceIndex()const noexcept{ return m_committedInstanceIndex; }
    [[nodiscard]] constexpr u32 CommittedPrimitiveIndex()const noexcept{ return m_committedPrimitiveIndex; }
    [[nodiscard]] constexpr u32 CommittedGeometryIndex()const noexcept{ return m_committedGeometryIndex; }
    [[nodiscard]] constexpr Float2U CommittedTriangleBarycentrics()const noexcept{ return m_committedBary; }
    [[nodiscard]] constexpr b8 CommittedTriangleFrontFace()const noexcept{ return m_committedFrontFace; }
    [[nodiscard]] Float34U CommittedWorldToObject3x4()const noexcept{ return m_committedWorldToObject3x4; }
    [[nodiscard]] Float34U CommittedObjectToWorld3x4()const noexcept{ return m_committedObjectToWorld3x4; }

    [[nodiscard]] constexpr u32 CandidateType()const noexcept{ return m_candidateType; }
    [[nodiscard]] constexpr u32 CandidateInstanceID()const noexcept{ return m_candidateInstanceId; }
    [[nodiscard]] constexpr u32 CandidateInstanceIndex()const noexcept{ return m_candidateInstanceIndex; }
    [[nodiscard]] constexpr u32 CandidatePrimitiveIndex()const noexcept{ return m_candidatePrimitiveIndex; }
    [[nodiscard]] constexpr u32 CandidateGeometryIndex()const noexcept{ return m_candidateGeometryIndex; }
    [[nodiscard]] constexpr Float2U CandidateTriangleBarycentrics()const noexcept{ return m_candidateBary; }
    [[nodiscard]] constexpr f32 CandidateTriangleRayT()const noexcept{ return m_candidateT; }
    [[nodiscard]] constexpr b8 CandidateTriangleFrontFace()const noexcept{ return m_candidateFrontFace; }
    [[nodiscard]] Float34U CandidateWorldToObject3x4()const noexcept{ return m_candidateWorldToObject3x4; }
    [[nodiscard]] Float34U CandidateObjectToWorld3x4()const noexcept{ return m_candidateObjectToWorld3x4; }

    [[nodiscard]] constexpr Float3U WorldRayOrigin()const noexcept{ return m_ray.Origin; }
    [[nodiscard]] constexpr Float3U WorldRayDirection()const noexcept{ return m_ray.Direction; }
    [[nodiscard]] constexpr f32 RayTMin()const noexcept{ return m_ray.TMin; }
    [[nodiscard]] constexpr u32 RayFlags()const noexcept{ return m_rayFlags; }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

