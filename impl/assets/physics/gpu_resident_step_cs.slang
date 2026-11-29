// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "solver_body_helpers.slangi"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#ifndef NWB_PHYSICS_RES_STEP_PROFILE
#define NWB_PHYSICS_RES_STEP_PROFILE 0
#endif

#if NWB_PHYSICS_RES_STEP_PROFILE == 1
#define NWB_PHYSICS_RES_TOI_MAX_PAIRS_PER_BULLET 256u
#define NWB_PHYSICS_RES_TOI_MAX_CACHED_BULLET_SHAPES 16u

groupshared uint s_ToiPairCount;
groupshared uint s_ToiPairBase;
groupshared uint3 s_ToiPairs[NWB_PHYSICS_RES_TOI_MAX_PAIRS_PER_BULLET];
groupshared uint s_BulletShapeIdx[NWB_PHYSICS_RES_TOI_MAX_CACHED_BULLET_SHAPES];
groupshared uint4 s_BulletShapeMeta[NWB_PHYSICS_RES_TOI_MAX_CACHED_BULLET_SHAPES];
groupshared uint4 s_BulletShapeFilter[NWB_PHYSICS_RES_TOI_MAX_CACHED_BULLET_SHAPES];
groupshared uint s_LbvhWorkCount;
groupshared uint s_LbvhWorkNodes[NWB_PHYSICS_WORKGROUP_SIZE];
groupshared float s_ToiRedT[NWB_PHYSICS_WORKGROUP_SIZE / 4u];
groupshared uint s_ToiRedPi[NWB_PHYSICS_WORKGROUP_SIZE / 4u];
groupshared uint s_ToiRedFallback[NWB_PHYSICS_WORKGROUP_SIZE / 4u];
groupshared uint s_ToiRedFbShapeA[NWB_PHYSICS_WORKGROUP_SIZE / 4u];
groupshared uint s_ToiRedFbShapeB[NWB_PHYSICS_WORKGROUP_SIZE / 4u];

bool nwbPhysicsResToiShouldCollide(
    const uint4 metaA,
    const uint4 filterA,
    const uint bodySlotA,
    const uint4 metaB,
    const uint4 filterB,
    const uint bodySlotB,
    const uint nonCollideSlot,
    const uint nonCollideMask
){
    if(bodySlotB == bodySlotA)
        return false;
    if((metaB.w & NWB_PHYSICS_SHAPE_FLAG_SENSOR) != 0u)
        return false;
    if(!nwbPhysicsFiltersMatch(filterA.x, filterA.y, asint(filterA.z), filterB.x, filterB.y, asint(filterB.z)))
        return false;
    if(
        ((metaA.w & metaB.w) & NWB_PHYSICS_SHAPE_FLAG_HAS_NONCOLLIDE_JOINT) != 0u
        && nwbPhysicsIsNonCollidingBodyPair(nonCollideSlot, nonCollideMask, bodySlotA, bodySlotB)
    )
        return false;
    return true;
}

void nwbPhysicsResToiTestCandidateShape(
    const uint shapeIdxB,
    const float3 queryMin,
    const float3 queryMax,
    const uint bodySlotA,
    const uint shStart,
    const uint shCount,
    const uint cachedBulletShapeCount,
    const uint awakeShapeOffset,
    const uint awakeBodyOffset,
    const float speculativeDist,
    const uint shapeSlot,
    const uint shapeAabbSlot,
    const uint toiBodySimSlot,
    const uint bodyMaxRadiusSlot,
    const uint bulletShapeIdxSlot,
    const uint nonCollideSlot,
    const uint nonCollideMask
){
    if(shapeIdxB < awakeShapeOffset){
        if(!nwbPhysicsAabbOverlaps(
            g_NwbPhysicsFloat4Buffers[shapeAabbSlot][shapeIdxB * 2u + 0u].xyz,
            g_NwbPhysicsFloat4Buffers[shapeAabbSlot][shapeIdxB * 2u + 1u].xyz,
            queryMin,
            queryMax
        ))
            return;
    }

    const uint4 metaB = g_NwbPhysicsShapeProxyBuffers[shapeSlot][shapeIdxB].bodyIndexTypeShape;
    const uint bodySlotB = metaB.x;
    if(bodySlotB == bodySlotA || (metaB.w & NWB_PHYSICS_SHAPE_FLAG_SENSOR) != 0u)
        return;

    if(shapeIdxB >= awakeShapeOffset){
        if(bodySlotB >= awakeBodyOffset){
            const float3 c0B = g_NwbPhysicsBodySimBuffers[toiBodySimSlot][bodySlotB].forceLinearDamping.xyz;
            const float3 c1B = g_NwbPhysicsBodySimBuffers[toiBodySimSlot][bodySlotB].positionInvMass.xyz;
            const float extB = g_NwbPhysicsFloat4Buffers[bodyMaxRadiusSlot][bodySlotB - awakeBodyOffset].y + speculativeDist;
            if(!nwbPhysicsAabbOverlaps(c0B, c1B, queryMin, queryMax) && !nwbPhysicsAabbOverlaps(min(c0B, c1B) - float3(extB, extB, extB), max(c0B, c1B) + float3(extB, extB, extB), queryMin, queryMax))
                return;
        }
        else if(!nwbPhysicsAabbOverlaps(
            g_NwbPhysicsFloat4Buffers[shapeAabbSlot][shapeIdxB * 2u + 0u].xyz,
            g_NwbPhysicsFloat4Buffers[shapeAabbSlot][shapeIdxB * 2u + 1u].xyz,
            queryMin,
            queryMax
        )){
            return;
        }
    }

    const uint4 filterB = g_NwbPhysicsShapeProxyBuffers[shapeSlot][shapeIdxB].filterData;
    [loop] for(uint si = 0u; si < shCount; ++si){
        uint shapeIdxA = 0u;
        uint4 metaA = uint4(0u, 0u, 0u, 0u);
        uint4 filterA = uint4(0u, 0u, 0u, 0u);
        if(si < cachedBulletShapeCount){
            shapeIdxA = s_BulletShapeIdx[si];
            metaA = s_BulletShapeMeta[si];
            filterA = s_BulletShapeFilter[si];
        }
        else{
            shapeIdxA = g_NwbPhysicsUintBuffers[bulletShapeIdxSlot][shStart + si];
            metaA = g_NwbPhysicsShapeProxyBuffers[shapeSlot][shapeIdxA].bodyIndexTypeShape;
            filterA = g_NwbPhysicsShapeProxyBuffers[shapeSlot][shapeIdxA].filterData;
        }
        if(!nwbPhysicsResToiShouldCollide(metaA, filterA, bodySlotA, metaB, filterB, bodySlotB, nonCollideSlot, nonCollideMask))
            continue;
        uint loc = 0u;
        InterlockedAdd(s_ToiPairCount, 1u, loc);
        if(loc < NWB_PHYSICS_RES_TOI_MAX_PAIRS_PER_BULLET)
            s_ToiPairs[loc] = uint3(shapeIdxA, shapeIdxB, bodySlotB);
    }
}

uint nwbPhysicsResToiVisitLbvhChild(
    const uint cIdx,
    const uint leafStart,
    const uint lbvhNodeSlot,
    const float3 queryMin,
    const float3 queryMax,
    const uint bodySlotA,
    const uint shStart,
    const uint shCount,
    const uint cachedBulletShapeCount,
    const uint awakeShapeOffset,
    const uint awakeBodyOffset,
    const float speculativeDist,
    const uint shapeSlot,
    const uint shapeAabbSlot,
    const uint toiBodySimSlot,
    const uint bodyMaxRadiusSlot,
    const uint bulletShapeIdxSlot,
    const uint nonCollideSlot,
    const uint nonCollideMask
){
    const NwbPhysicsGpuLbvhNode cNode = g_NwbPhysicsLbvhNodeReadBuffers[lbvhNodeSlot][cIdx];
    if(!all(cNode.minLeft.xyz <= queryMax) || !all(queryMin <= cNode.maxRight.xyz))
        return NWB_PHYSICS_INVALID_INDEX;
    if(cIdx >= leafStart){
        const uint sB = asuint(cNode.minLeft.w);
        if(sB < awakeShapeOffset){
            nwbPhysicsResToiTestCandidateShape(
                sB,
                queryMin,
                queryMax,
                bodySlotA,
                shStart,
                shCount,
                cachedBulletShapeCount,
                awakeShapeOffset,
                awakeBodyOffset,
                speculativeDist,
                shapeSlot,
                shapeAabbSlot,
                toiBodySimSlot,
                bodyMaxRadiusSlot,
                bulletShapeIdxSlot,
                nonCollideSlot,
                nonCollideMask
            );
        }
        return NWB_PHYSICS_INVALID_INDEX;
    }
    return cIdx;
}

void nwbPhysicsResToiVisitNodeChildren(
    const uint nodeIdx,
    const uint leafStart,
    const uint lbvhNodeSlot,
    const float3 queryMin,
    const float3 queryMax,
    const uint bodySlotA,
    const uint shStart,
    const uint shCount,
    const uint cachedBulletShapeCount,
    const uint awakeShapeOffset,
    const uint awakeBodyOffset,
    const float speculativeDist,
    const uint shapeSlot,
    const uint shapeAabbSlot,
    const uint toiBodySimSlot,
    const uint bodyMaxRadiusSlot,
    const uint bulletShapeIdxSlot,
    const uint nonCollideSlot,
    const uint nonCollideMask,
    out uint2 outInternalChildren,
    out uint outCount
){
    const NwbPhysicsGpuLbvhNode node = g_NwbPhysicsLbvhNodeReadBuffers[lbvhNodeSlot][nodeIdx];
    const uint childIndices[2] = { asuint(node.minLeft.w), asuint(node.maxRight.w) };
    outInternalChildren = uint2(NWB_PHYSICS_INVALID_INDEX, NWB_PHYSICS_INVALID_INDEX);
    outCount = 0u;
    [unroll]
    for(uint ci = 0u; ci < 2u; ++ci){
        const uint internalChild = nwbPhysicsResToiVisitLbvhChild(
            childIndices[ci],
            leafStart,
            lbvhNodeSlot,
            queryMin,
            queryMax,
            bodySlotA,
            shStart,
            shCount,
            cachedBulletShapeCount,
            awakeShapeOffset,
            awakeBodyOffset,
            speculativeDist,
            shapeSlot,
            shapeAabbSlot,
            toiBodySimSlot,
            bodyMaxRadiusSlot,
            bulletShapeIdxSlot,
            nonCollideSlot,
            nonCollideMask
        );
        if(internalChild != NWB_PHYSICS_INVALID_INDEX){
            if(outCount == 0u)
                outInternalChildren.x = internalChild;
            else
                outInternalChildren.y = internalChild;
            ++outCount;
        }
    }
}

void nwbPhysicsResLoadPrevPose(
    const uint prevPoseSlot,
    const uint resSlot,
    const float3 c1,
    const float4 q1Raw,
    const float3 linVel,
    const float3 angVel,
    const float dt,
    out float3 outC0,
    out float4 outQ0
){
    outC0 = c1 - linVel * dt;
    outQ0 = nwbPhysicsIntegrateDeltaQuat(q1Raw, -angVel, dt);
    if(prevPoseSlot != NWB_PHYSICS_INVALID_INDEX){
        const float4 prevPosFlag = g_NwbPhysicsFloat4Buffers[prevPoseSlot][resSlot * 2u + 0u];
        if(prevPosFlag.w > 0.5f){
            outC0 = prevPosFlag.xyz;
            outQ0 = nwbPhysicsQuatNormalize(g_NwbPhysicsFloat4Buffers[prevPoseSlot][resSlot * 2u + 1u]);
        }
    }
}

void nwbPhysicsResToiEvalBodyHitState(
    const NwbPhysicsGpuBodyOut bo,
    const NwbPhysicsGpuBodySim sim,
    const uint resSlot,
    const uint prevPoseSlot,
    const float bestT,
    const float dt,
    const bool dynamicOnlyInertia,
    out uint outFlags,
    out float3 outV,
    out float3 outW,
    out float3 outCHit,
    out float4 outQHit,
    out float outInvMass,
    out float4 outMaskedI0,
    out float2 outMaskedI1
){
    outFlags = asuint(bo.linearVelocityFlags.w);
    outV = bo.linearVelocityFlags.xyz;
    outW = bo.angularVelocityPad.xyz;
    const float3 c1 = bo.positionSleepTime.xyz;
    const float4 q1Raw = bo.rotation;
    float3 c0;
    float4 q0;
    nwbPhysicsResLoadPrevPose(prevPoseSlot, resSlot, c1, q1Raw, outV, outW, dt, c0, q0);
    const float4 q1 = (dot(q0, q1Raw) < 0.0f) ? -q1Raw : q1Raw;
    outCHit = lerp(c0, c1, bestT);
    outQHit = nwbPhysicsQuatNormalize(lerp(q0, q1, bestT));
    outInvMass = 0.0f;
    outMaskedI0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    outMaskedI1 = float2(0.0f, 0.0f);
    const bool isDyn = (outFlags & NWB_PHYSICS_BODY_FLAG_DYNAMIC) != 0u;
    if(!dynamicOnlyInertia || isDyn){
        outInvMass = (isDyn && (outFlags & 0x07u) != 0x07u) ? sim.positionInvMass.w : 0.0f;
        float4 rawI0;
        float2 rawI1;
        nwbPhysicsRotateSymMat3(outQHit, sim.invInertiaLocal0, sim.invInertiaLocal1.xy, rawI0, rawI1);
        nwbPhysicsMaskInvInertia(rawI0, rawI1, outFlags, outMaskedI0, outMaskedI1);
    }
}

void nwbPhysicsResToiCommitBodyState(
    const uint resSlot,
    const float3 cHit,
    const float4 qHit,
    const float3 v,
    const float3 w,
    const uint newFlags,
    const bool updateFlags,
    const float remDt,
    const uint bodySimSlot,
    const uint bodyStateSlot,
    const uint bodyOutSlot,
    const NwbPhysicsGpuBodySim sim,
    inout NwbPhysicsGpuBodyOut ioBo,
    out float3 outNewCenter
){
    outNewCenter = cHit + v * remDt;
    const float4 qNew = nwbPhysicsIntegrateDeltaQuat(qHit, w, remDt);
    float4 newWI0;
    float2 newWI1;
    nwbPhysicsRotateSymMat3(qNew, sim.invInertiaLocal0, sim.invInertiaLocal1.xy, newWI0, newWI1);
    ioBo.positionSleepTime = float4(outNewCenter, 0.0f);
    ioBo.rotation = qNew;
    ioBo.linearVelocityFlags = updateFlags ? float4(v, asfloat(newFlags)) : float4(v, ioBo.linearVelocityFlags.w);
    ioBo.angularVelocityPad.xyz = w;
    g_NwbPhysicsBodyOutBuffers[bodyOutSlot][resSlot] = ioBo;
    g_NwbPhysicsBodySimBuffers[bodySimSlot][resSlot].positionInvMass.xyz = outNewCenter;
    g_NwbPhysicsBodySimBuffers[bodySimSlot][resSlot].rotation = qNew;
    g_NwbPhysicsBodySimBuffers[bodySimSlot][resSlot].invInertiaWorld0 = newWI0;
    g_NwbPhysicsBodySimBuffers[bodySimSlot][resSlot].invInertiaWorld1 = float4(newWI1.x, newWI1.y, sim.invInertiaWorld1.z, 0.0f);
    if(updateFlags)
        nwbPhysicsWriteBodyFlags(bodyStateSlot, resSlot, newFlags);
    g_NwbPhysicsBodyStateBuffers[bodyStateSlot][resSlot].linearVelocityPad.xyz = v;
    g_NwbPhysicsBodyStateBuffers[bodyStateSlot][resSlot].angularVelocityPad.xyz = w;
}

[noinline]
void nwbPhysicsResApplySingleBulletToi(
    const uint resSlot,
    const uint defaultShapeA,
    const uint winManifoldIdx,
    const float bestT,
    const uint bodySimSlot,
    const uint bodyStateSlot,
    const uint bodyOutSlot,
    const uint toiManifoldSlot,
    const uint shapeMatSlot,
    const uint toiShapeSlot,
    const uint prepCounterSlot,
    const uint eventRingSlot,
    const uint prevPoseSlot,
    const uint maxEvents,
    const float hitThresh,
    const float restThresh,
    const float dt,
    const uint resBodyCountLimit
){
    const NwbPhysicsGpuNarrowphaseManifold winM = g_NwbPhysicsNarrowphaseManifoldBuffers[toiManifoldSlot][winManifoldIdx];
    const float3 bestN = nwbPhysicsSafeNormal(winM.normalPad.xyz, float3(0.0f, 1.0f, 0.0f));
    const float3 bestPoint = winM.anchorAFeature[0].xyz;
    uint bestShapeA = winM.pairInfo.x;
    uint bestShapeB = winM.pairInfo.y;
    uint shapeAIdx = defaultShapeA;

    if(toiShapeSlot != NWB_PHYSICS_INVALID_INDEX){
        if(bestShapeA != NWB_PHYSICS_INVALID_INDEX)
            shapeAIdx = g_NwbPhysicsShapeProxyBuffers[toiShapeSlot][bestShapeA].bodyIndexTypeShape.z;
        if(bestShapeB != NWB_PHYSICS_INVALID_INDEX)
            bestShapeB = g_NwbPhysicsShapeProxyBuffers[toiShapeSlot][bestShapeB].bodyIndexTypeShape.z;
    }

    NwbPhysicsGpuBodyOut boA = g_NwbPhysicsBodyOutBuffers[bodyOutSlot][resSlot];
    NwbPhysicsGpuBodySim simA = g_NwbPhysicsBodySimBuffers[bodySimSlot][resSlot];

    float restitution = 0.0f;
    float friction = 0.6f;
    float staticFriction = 0.6f;
    float rollingResistance = 0.0f;
    float tangentSpeed = 0.0f;
    uint matFA = 0u;
    uint matFB = 0u;
    uint fricMode = 4u;
    uint worldBodyIdA = NWB_PHYSICS_INVALID_INDEX;
    uint worldBodyIdB = NWB_PHYSICS_INVALID_INDEX;
    uint resSlotB = NWB_PHYSICS_INVALID_INDEX;
    NwbPhysicsGpuShapeMaterial matA = (NwbPhysicsGpuShapeMaterial)0;
    NwbPhysicsGpuShapeMaterial matB = (NwbPhysicsGpuShapeMaterial)0;
    if(shapeMatSlot != NWB_PHYSICS_INVALID_INDEX && shapeAIdx != NWB_PHYSICS_INVALID_INDEX && bestShapeB != NWB_PHYSICS_INVALID_INDEX){
        matA = g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeAIdx];
        matB = g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][bestShapeB];
        matFA = asuint(matA.tanFlagsThreshSlot.y);
        matFB = asuint(matB.tanFlagsThreshSlot.y);
        nwbPhysicsCombineShapeMaterials(matA.fricRestStatRoll, matB.fricRestStatRoll, matFA, matFB, matA.tanFlagsThreshSlot.x, matB.tanFlagsThreshSlot.x, friction, restitution, rollingResistance, tangentSpeed, staticFriction, fricMode);
        worldBodyIdA = asuint(matA.surfVelBodyId.w);
        worldBodyIdB = asuint(matB.surfVelBodyId.w);
        resSlotB = asuint(matB.tanFlagsThreshSlot.w);
    }

    uint flagsA = 0u;
    float3 vA = float3(0.0f, 0.0f, 0.0f);
    float3 wA = float3(0.0f, 0.0f, 0.0f);
    float3 cHitA = float3(0.0f, 0.0f, 0.0f);
    float4 qHitA = float4(0.0f, 0.0f, 0.0f, 1.0f);
    float invMassA = 0.0f;
    float4 maskedIA0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float2 maskedIA1 = float2(0.0f, 0.0f);
    nwbPhysicsResToiEvalBodyHitState(boA, simA, resSlot, prevPoseSlot, bestT, dt, false, flagsA, vA, wA, cHitA, qHitA, invMassA, maskedIA0, maskedIA1);

    bool hasBodyB = false;
    bool hasDynB = false;
    NwbPhysicsGpuBodyOut boB = (NwbPhysicsGpuBodyOut)0;
    NwbPhysicsGpuBodySim simB = (NwbPhysicsGpuBodySim)0;
    uint flagsB = 0u;
    float3 vB = float3(0.0f, 0.0f, 0.0f);
    float3 wB = float3(0.0f, 0.0f, 0.0f);
    float3 cHitB = float3(0.0f, 0.0f, 0.0f);
    float4 qHitB = float4(0.0f, 0.0f, 0.0f, 1.0f);
    float invMassB = 0.0f;
    float4 maskedIB0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float2 maskedIB1 = float2(0.0f, 0.0f);
    if(resSlotB != NWB_PHYSICS_INVALID_INDEX && resSlotB < resBodyCountLimit && resSlotB != resSlot){
        hasBodyB = true;
        boB = g_NwbPhysicsBodyOutBuffers[bodyOutSlot][resSlotB];
        simB = g_NwbPhysicsBodySimBuffers[bodySimSlot][resSlotB];
        nwbPhysicsResToiEvalBodyHitState(boB, simB, resSlotB, prevPoseSlot, bestT, dt, true, flagsB, vB, wB, cHitB, qHitB, invMassB, maskedIB0, maskedIB1);
        hasDynB = (flagsB & NWB_PHYSICS_BODY_FLAG_DYNAMIC) != 0u;
    }

    const float3 rA = bestPoint - cHitA;
    const float3 rB = hasBodyB ? (bestPoint - cHitB) : float3(0.0f, 0.0f, 0.0f);
    const float3 velPtA = vA + cross(wA, rA);
    const float3 velPtB = hasBodyB ? (vB + cross(wB, rB)) : float3(0.0f, 0.0f, 0.0f);
    const float relVelN = dot(velPtA - velPtB, bestN);
    float jn = 0.0f;
    if(relVelN > 0.0f){
        const float3 rnA = cross(rA, bestN);
        const float3 iRnA = nwbPhysicsMulSymmetric3(maskedIA0, maskedIA1, rnA);
        const float3 rnB = cross(rB, bestN);
        const float3 iRnB = hasDynB ? nwbPhysicsMulSymmetric3(maskedIB0, maskedIB1, rnB) : float3(0.0f, 0.0f, 0.0f);
        const float kN = invMassA + (hasDynB ? invMassB : 0.0f) + dot(rnA, iRnA) + dot(rnB, iRnB);
        if(kN > 1.0e-12f){
            const float effRest = (relVelN > restThresh) ? restitution : 0.0f;
            jn = (1.0f + effRest) * relVelN / kN;
        }
        if(jn > 0.0f){
            nwbPhysicsApplyPointImpulse(jn * bestN, rA, rB, invMassA, invMassB, maskedIA0, maskedIA1, maskedIB0, maskedIB1, true, hasDynB, flagsA, flagsB, vA, wA, vB, wB);
            if(friction > 0.0f || staticFriction > 0.0f){
                float3 t1;
                float3 t2;
                nwbPhysicsComputeTangentBasis(bestN, t1, t2);
                float auxScale1 = 1.0f;
                float auxScale2 = 1.0f;
                float tanVel1 = tangentSpeed;
                float tanVel2 = 0.0f;
                nwbPhysicsResolveContactFrictionBasisAndSurfaceVel(matA, matB, matFA, matFB, qHitA, qHitB, fricMode, bestN, tangentSpeed, t1, t2, auxScale1, auxScale2, tanVel1, tanVel2);
                const float3 vRelPost = (hasBodyB ? (vB + cross(wB, rB)) : float3(0.0f, 0.0f, 0.0f)) - (vA + cross(wA, rA));
                const float vt1 = dot(vRelPost, t1) - tanVel1;
                const float vt2 = dot(vRelPost, t2) - tanVel2;
                const float3 rt1A = cross(rA, t1);
                const float3 iRt1A = nwbPhysicsMulSymmetric3(maskedIA0, maskedIA1, rt1A);
                const float3 rt2A = cross(rA, t2);
                const float3 iRt2A = nwbPhysicsMulSymmetric3(maskedIA0, maskedIA1, rt2A);
                const float3 rt1B = cross(rB, t1);
                const float3 iRt1B = hasDynB ? nwbPhysicsMulSymmetric3(maskedIB0, maskedIB1, rt1B) : float3(0.0f, 0.0f, 0.0f);
                const float3 rt2B = cross(rB, t2);
                const float3 iRt2B = hasDynB ? nwbPhysicsMulSymmetric3(maskedIB0, maskedIB1, rt2B) : float3(0.0f, 0.0f, 0.0f);
                const float invMassSum = invMassA + (hasDynB ? invMassB : 0.0f);
                const float k11 = invMassSum + dot(rt1A, iRt1A) + dot(rt1B, iRt1B);
                const float k22 = invMassSum + dot(rt2A, iRt2A) + dot(rt2B, iRt2B);
                const float k12 = dot(rt1A, iRt2A) + dot(rt1B, iRt2B);
                float m00 = 0.0f;
                float m01 = 0.0f;
                float m11 = 0.0f;
                nwbPhysicsInvertSymmetric2(k11, k12, k22, 1.0e-12f, m00, m01, m11);
                float2 newF = float2(m00 * (-vt1) + m01 * (-vt2), m01 * (-vt1) + m11 * (-vt2));
                nwbPhysicsClampAnisoFrictionImpulse(auxScale1, auxScale2, friction, staticFriction, jn, newF);
                if(newF.x != 0.0f || newF.y != 0.0f)
                    nwbPhysicsApplyPointImpulse(newF.x * t1 + newF.y * t2, rA, rB, invMassA, invMassB, maskedIA0, maskedIA1, maskedIB0, maskedIB1, true, hasDynB, flagsA, flagsB, vA, wA, vB, wB);
            }
            if(rollingResistance > 0.0f){
                const float4 sumI0 = maskedIA0 + (hasDynB ? maskedIB0 : float4(0.0f, 0.0f, 0.0f, 0.0f));
                const float2 sumI1 = maskedIA1 + (hasDynB ? maskedIB1 : float2(0.0f, 0.0f));
                float4 rollM0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
                float2 rollM1 = float2(0.0f, 0.0f);
                nwbPhysicsInvertSymmetric3(sumI0, sumI1, rollM0, rollM1);
                const float3 dw = (hasBodyB ? wB : float3(0.0f, 0.0f, 0.0f)) - wA;
                float3 newR = -nwbPhysicsMulSymmetric3(rollM0, rollM1, dw);
                const float maxR = rollingResistance * jn;
                newR = (maxR > 0.0f) ? nwbPhysicsClampVecLen(newR, maxR) : float3(0.0f, 0.0f, 0.0f);
                if(any(newR != float3(0.0f, 0.0f, 0.0f))){
                    wA = nwbPhysicsApplyAngularLocks(wA - nwbPhysicsMulSymmetric3(maskedIA0, maskedIA1, newR), flagsA);
                    if(hasDynB)
                        wB = nwbPhysicsApplyAngularLocks(wB + nwbPhysicsMulSymmetric3(maskedIB0, maskedIB1, newR), flagsB);
                }
            }
        }
    }

    const float remDt = max((1.0f - bestT) * dt, 0.0f);
    float3 cNewA = float3(0.0f, 0.0f, 0.0f);
    nwbPhysicsResToiCommitBodyState(resSlot, cHitA, qHitA, vA, wA, flagsA, false, remDt, bodySimSlot, bodyStateSlot, bodyOutSlot, simA, boA, cNewA);

    if(hasDynB){
        const bool wakeB = (flagsB & NWB_PHYSICS_BODY_FLAG_SLEEPING) != 0u;
        const uint newFlagsB = flagsB & ~NWB_PHYSICS_BODY_FLAG_SLEEPING;
        float3 cNewB = float3(0.0f, 0.0f, 0.0f);
        nwbPhysicsResToiCommitBodyState(resSlotB, cHitB, qHitB, vB, wB, newFlagsB, true, remDt, bodySimSlot, bodyStateSlot, bodyOutSlot, simB, boB, cNewB);
        if(wakeB)
            nwbPhysicsEmitEvent(prepCounterSlot, eventRingSlot, maxEvents, NWB_PHYSICS_GPU_EVENT_BODY_WAKE, resSlotB, 0u, 0u, float4(cNewB, 0.0f), float4(0.0f, 1.0f, 0.0f, 0.0f), uint4(resSlotB, NWB_PHYSICS_INVALID_INDEX, 0u, 0u));
    }
    else if((matFB & NWB_PHYSICS_MAT_FLAG_CPU_SLEEPING) != 0u && worldBodyIdB != NWB_PHYSICS_INVALID_INDEX){
        nwbPhysicsEmitEvent(prepCounterSlot, eventRingSlot, maxEvents, NWB_PHYSICS_GPU_EVENT_BODY_WAKE, worldBodyIdB, worldBodyIdA, NWB_PHYSICS_EVENT_FLAG_CPU_SLEEP_WAKE, float4(bestPoint, 0.0f), float4(-bestN, 0.0f), uint4(worldBodyIdB, worldBodyIdA, resSlot, 0u));
    }

    if((((matFA | matFB) & NWB_PHYSICS_MAT_FLAG_ENABLE_HIT_EVENTS) != 0u) && relVelN >= hitThresh && jn > 0.0f){
        nwbPhysicsEmitEvent(
            prepCounterSlot,
            eventRingSlot,
            maxEvents,
            NWB_PHYSICS_GPU_EVENT_CONTACT_HIT,
            shapeAIdx,
            bestShapeB,
            (resSlot & 0xffffu) | ((resSlotB & 0xffffu) << 16u),
            float4(bestPoint, jn),
            float4(bestN, relVelN),
            uint4(worldBodyIdA, worldBodyIdB, resSlot, resSlotB)
        );
    }
}
#endif

#if NWB_PHYSICS_RES_STEP_PROFILE == 0
void nwbPhysicsWriteResidentBodyPose(
    const uint bodyPoseSlot,
    const uint poseOffset,
    const uint idx,
    const NwbPhysicsGpuBodyOut bo,
    const float3 localCenter,
    const float stepDt
){
    if(bodyPoseSlot == NWB_PHYSICS_INVALID_INDEX)
        return;
    const float3 origin = bo.positionSleepTime.xyz - nwbPhysicsQuatRotate(localCenter, bo.rotation);
    const float existingPoseFlags = g_NwbPhysicsBodyPoseBuffers[bodyPoseSlot][poseOffset + idx].sweepDispFlags.w;
    NwbPhysicsGpuBodyPose pose;
    pose.originPad = float4(origin, bo.positionSleepTime.w);
    pose.rotation = bo.rotation;
    pose.sweepDispFlags = float4(bo.linearVelocityFlags.xyz * stepDt, existingPoseFlags);
    g_NwbPhysicsBodyPoseBuffers[bodyPoseSlot][poseOffset + idx] = pose;
}
#endif

#if NWB_PHYSICS_RES_STEP_PROFILE == 1
[require(spvGroupNonUniform, spvGroupNonUniformBallot, spvGroupNonUniformArithmetic, spvGroupNonUniformVote, spvGroupNonUniformShuffle)]
#endif
[numthreads(NWB_PHYSICS_WORKGROUP_SIZE, 1, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID, uint3 groupID : SV_GroupID, uint3 groupThreadID : SV_GroupThreadID){
    const uint tid = dispatchThreadID.x;
    const uint mode = g_NwbPhysicsPushConstants.modeOrSecondaryCount;

#if NWB_PHYSICS_RES_STEP_PROFILE == 1
    if(mode == NWB_PHYSICS_RESIDENT_MODE_FINALIZE_TOI_INDIRECT){
        if(tid == 0u){
            const uint maxToiPairs = g_NwbPhysicsPushConstants.itemCount;
            const uint toiCounterSlot = g_NwbPhysicsPushConstants.slots0.x;
            const uint toiIndirectSlot = g_NwbPhysicsPushConstants.slots0.y;
            const uint clamped = min(g_NwbPhysicsUintBuffers[toiCounterSlot][0u], maxToiPairs);
            g_NwbPhysicsUintBuffers[toiCounterSlot][0u] = clamped;
            g_NwbPhysicsUintBuffers[toiIndirectSlot][0u] = (clamped > 0u) ? ((clamped + NWB_PHYSICS_WORKGROUP_SIZE - 1u) / NWB_PHYSICS_WORKGROUP_SIZE) : 0u;
            g_NwbPhysicsUintBuffers[toiIndirectSlot][1u] = 1u;
            g_NwbPhysicsUintBuffers[toiIndirectSlot][2u] = 1u;
        }
        return;
    }

    if(mode == NWB_PHYSICS_RESIDENT_MODE_EMIT_BULLET_TOI_PAIRS){
        const uint bulletIdx = groupID.x;
        const uint localTid = groupThreadID.x;
        const uint totalShapeCount = g_NwbPhysicsPushConstants.itemCount;
        const uint awakeShapeOffset = g_NwbPhysicsPushConstants.itemOffset;
        const uint awakeBodyOffset = g_NwbPhysicsPushConstants.flags;
        const uint maxToiPairs = asuint(g_NwbPhysicsPushConstants.deltaTime);
        const float linearSlop = g_NwbPhysicsPushConstants.linearSlop;
        const uint nonCollideMask = asuint(g_NwbPhysicsPushConstants.invDeltaTime);
        const uint nonCollideSlot = asuint(g_NwbPhysicsPushConstants.maxLinearVelocity);
        const uint bodyMaxRadiusSlot = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.x);
        const uint toiBodySimSlot = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.y);
        const uint bulletMetaOutSlot = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.z);
        const float speculativeDist = g_NwbPhysicsPushConstants.gravitySpeculative.w;
        const uint shapeSlot = g_NwbPhysicsPushConstants.slots0.x;
        const uint shapeAabbSlot = g_NwbPhysicsPushConstants.slots0.y;
        const uint lbvhNodeSlot = g_NwbPhysicsPushConstants.slots0.z;
        const uint toiPairSlot = g_NwbPhysicsPushConstants.slots0.w;
        const uint bulletInputSlot = g_NwbPhysicsPushConstants.slots1.x;
        const uint bulletShapeIdxSlot = g_NwbPhysicsPushConstants.slots1.y;
        const uint toiCounterSlot = g_NwbPhysicsPushConstants.slots1.z;

        const uint resSlotA = g_NwbPhysicsUintBuffers[bulletInputSlot][bulletIdx * 4u + 0u];
        const uint shStart = g_NwbPhysicsUintBuffers[bulletInputSlot][bulletIdx * 4u + 1u];
        const uint shCount = g_NwbPhysicsUintBuffers[bulletInputSlot][bulletIdx * 4u + 2u];
        const uint firstShapeIdA = g_NwbPhysicsUintBuffers[bulletInputSlot][bulletIdx * 4u + 3u];
        const uint bodySlotA = awakeBodyOffset + resSlotA;

        if(localTid == 0u){
            s_ToiPairCount = 0u;
            s_ToiPairBase = 0u;
            s_LbvhWorkCount = 0u;
        }
        const uint cachedBulletShapeCount = min(shCount, NWB_PHYSICS_RES_TOI_MAX_CACHED_BULLET_SHAPES);
        if(localTid < cachedBulletShapeCount){
            const uint shapeIdxA = g_NwbPhysicsUintBuffers[bulletShapeIdxSlot][shStart + localTid];
            s_BulletShapeIdx[localTid] = shapeIdxA;
            s_BulletShapeMeta[localTid] = g_NwbPhysicsShapeProxyBuffers[shapeSlot][shapeIdxA].bodyIndexTypeShape;
            s_BulletShapeFilter[localTid] = g_NwbPhysicsShapeProxyBuffers[shapeSlot][shapeIdxA].filterData;
        }
        GroupMemoryBarrierWithGroupSync();

        if(shCount > 0u){
            const NwbPhysicsGpuBodySim simA = g_NwbPhysicsBodySimBuffers[toiBodySimSlot][bodySlotA];
            const float3 c0A = simA.forceLinearDamping.xyz;
            const float3 c1A = simA.positionInvMass.xyz;
            const float4 q0A = simA.torqueAngularDamping;
            const float4 q1A = simA.rotation;
            const float3 dispA = c1A - c0A;
            float4 qDeltaA = nwbPhysicsQuatMul(q1A, nwbPhysicsQuatConj(q0A));
            if(qDeltaA.w < 0.0f)
                qDeltaA = -qDeltaA;
            const float sinHalfA = length(qDeltaA.xyz);
            const float angDispA = 2.0f * atan2(sinHalfA, clamp(qDeltaA.w, -1.0f, 1.0f)) * simA.forceLinearDamping.w;
            const bool moved = (dot(dispA, dispA) > linearSlop * linearSlop) || (angDispA > linearSlop);
            if(moved){
                const float padA = g_NwbPhysicsFloat4Buffers[bodyMaxRadiusSlot][resSlotA].y + speculativeDist;
                const float3 queryMin = min(c0A, c1A) - float3(padA, padA, padA);
                const float3 queryMax = max(c0A, c1A) + float3(padA, padA, padA);
                const bool useStaticLbvh = (lbvhNodeSlot != NWB_PHYSICS_INVALID_INDEX) && (totalShapeCount > 256u) && (awakeShapeOffset > 0u);
                const uint scanStart = useStaticLbvh ? awakeShapeOffset : 0u;
                [loop] for(uint sB = scanStart + localTid; sB < totalShapeCount; sB += NWB_PHYSICS_WORKGROUP_SIZE){
                    nwbPhysicsResToiTestCandidateShape(
                        sB,
                        queryMin,
                        queryMax,
                        bodySlotA,
                        shStart,
                        shCount,
                        cachedBulletShapeCount,
                        awakeShapeOffset,
                        awakeBodyOffset,
                        speculativeDist,
                        shapeSlot,
                        shapeAabbSlot,
                        toiBodySimSlot,
                        bodyMaxRadiusSlot,
                        bulletShapeIdxSlot,
                        nonCollideSlot,
                        nonCollideMask
                    );
                }
                if(useStaticLbvh){
                    const uint leafStart = totalShapeCount - 1u;
                    if(localTid == 0u){
                        const NwbPhysicsGpuLbvhNode root = g_NwbPhysicsLbvhNodeReadBuffers[lbvhNodeSlot][0u];
                        if(all(root.minLeft.xyz <= queryMax) && all(queryMin <= root.maxRight.xyz)){
                            uint wl[NWB_PHYSICS_WORKGROUP_SIZE];
                            uint head = 0u;
                            uint tail = 0u;
                            wl[tail++] = 0u;
                            while(head < tail && (tail - head) < 32u){
                                const uint cur = wl[head & (NWB_PHYSICS_WORKGROUP_SIZE - 1u)];
                                if(cur >= leafStart)
                                    break;
                                ++head;
                                uint2 children = uint2(NWB_PHYSICS_INVALID_INDEX, NWB_PHYSICS_INVALID_INDEX);
                                uint childCount = 0u;
                                nwbPhysicsResToiVisitNodeChildren(cur, leafStart, lbvhNodeSlot, queryMin, queryMax, bodySlotA, shStart, shCount, cachedBulletShapeCount, awakeShapeOffset, awakeBodyOffset, speculativeDist, shapeSlot, shapeAabbSlot, toiBodySimSlot, bodyMaxRadiusSlot, bulletShapeIdxSlot, nonCollideSlot, nonCollideMask, children, childCount);
                                if(childCount > 0u){
                                    wl[tail & (NWB_PHYSICS_WORKGROUP_SIZE - 1u)] = children.x;
                                    ++tail;
                                }
                                if(childCount > 1u){
                                    wl[tail & (NWB_PHYSICS_WORKGROUP_SIZE - 1u)] = children.y;
                                    ++tail;
                                }
                            }
                            uint wc = 0u;
                            while(head < tail && wc < NWB_PHYSICS_WORKGROUP_SIZE){
                                s_LbvhWorkNodes[wc++] = wl[head & (NWB_PHYSICS_WORKGROUP_SIZE - 1u)];
                                ++head;
                            }
                            s_LbvhWorkCount = wc;
                        }
                    }
                    GroupMemoryBarrierWithGroupSync();
                    const uint wc = s_LbvhWorkCount;
                    [loop] for(uint wi = localTid; wi < wc; wi += NWB_PHYSICS_WORKGROUP_SIZE){
                        uint stack[64];
                        stack[0] = s_LbvhWorkNodes[wi];
                        uint sp = 1u;
                        while(sp > 0u){
                            const uint nodeIdx = stack[--sp];
                            uint2 children = uint2(NWB_PHYSICS_INVALID_INDEX, NWB_PHYSICS_INVALID_INDEX);
                            uint childCount = 0u;
                            nwbPhysicsResToiVisitNodeChildren(nodeIdx, leafStart, lbvhNodeSlot, queryMin, queryMax, bodySlotA, shStart, shCount, cachedBulletShapeCount, awakeShapeOffset, awakeBodyOffset, speculativeDist, shapeSlot, shapeAabbSlot, toiBodySimSlot, bodyMaxRadiusSlot, bulletShapeIdxSlot, nonCollideSlot, nonCollideMask, children, childCount);
                            if(childCount > 0u && sp < 64u)
                                stack[sp++] = children.x;
                            if(childCount > 1u && sp < 64u)
                                stack[sp++] = children.y;
                        }
                    }
                }
            }
        }
        GroupMemoryBarrierWithGroupSync();

        if(localTid == 0u){
            const uint rawPairCount = s_ToiPairCount;
            const uint foundCnt = min(rawPairCount, NWB_PHYSICS_RES_TOI_MAX_PAIRS_PER_BULLET);
            uint baseIdx = 0u;
            uint emitCnt = 0u;
            if(foundCnt > 0u){
                InterlockedAdd(g_NwbPhysicsUintBuffers[toiCounterSlot][0u], foundCnt, baseIdx);
                if(baseIdx < maxToiPairs)
                    emitCnt = min(foundCnt, maxToiPairs - baseIdx);
            }
            if(rawPairCount > NWB_PHYSICS_RES_TOI_MAX_PAIRS_PER_BULLET || emitCnt < foundCnt){
                const uint emitPrepCounterSlot = g_NwbPhysicsPushConstants.slots1.w;
                if(emitPrepCounterSlot != NWB_PHYSICS_INVALID_INDEX)
                    InterlockedOr(g_NwbPhysicsUintBuffers[emitPrepCounterSlot][6u], 1u);
            }
            s_ToiPairBase = baseIdx;
            s_ToiPairCount = emitCnt;
            g_NwbPhysicsUintBuffers[bulletMetaOutSlot][bulletIdx * 4u + 0u] = resSlotA;
            g_NwbPhysicsUintBuffers[bulletMetaOutSlot][bulletIdx * 4u + 1u] = baseIdx;
            g_NwbPhysicsUintBuffers[bulletMetaOutSlot][bulletIdx * 4u + 2u] = emitCnt;
            g_NwbPhysicsUintBuffers[bulletMetaOutSlot][bulletIdx * 4u + 3u] = firstShapeIdA;
        }
        GroupMemoryBarrierWithGroupSync();

        const uint emitCnt = s_ToiPairCount;
        const uint dstBase = s_ToiPairBase;
        [loop] for(uint p = localTid; p < emitCnt; p += NWB_PHYSICS_WORKGROUP_SIZE){
            const uint3 tp = s_ToiPairs[p];
            g_NwbPhysicsBroadphasePairBuffers[toiPairSlot][dstBase + p].indices = uint4(tp.x, tp.y, bodySlotA, tp.z);
        }
        return;
    }

    if(mode == NWB_PHYSICS_RESIDENT_MODE_REDUCE_BULLET_TOI){
        const uint bulletCount = g_NwbPhysicsPushConstants.itemCount;
        const uint bIdx = groupID.x;
        if(bIdx >= bulletCount)
            return;

        const uint lane = groupThreadID.x;
        const uint bulletBaseOffset = g_NwbPhysicsPushConstants.itemOffset;
        const uint bodyOutSlot = g_NwbPhysicsPushConstants.slots0.z;
        const uint toiManifoldSlot = g_NwbPhysicsPushConstants.slots0.w;
        const uint bulletMetaSlot = g_NwbPhysicsPushConstants.slots1.x;
        const uint shapeMatSlot = g_NwbPhysicsPushConstants.slots1.y;
        const uint toiShapeSlot = g_NwbPhysicsPushConstants.slots1.z;
        const uint prepCounterSlot = g_NwbPhysicsPushConstants.slots1.w;
        const uint eventRingSlot = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.x);
        const uint maxEvents = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.y);
        const uint resBodyCountLimit = g_NwbPhysicsPushConstants.flags;

        const uint metaIdx = bulletBaseOffset + bIdx;
        const uint resSlot = g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 0u];
        const uint pairStart = g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 1u];
        const uint pairCount = g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 2u];
        const uint defaultShapeA = g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 3u];
        if(pairCount == 0u){
            if(lane == 0u){
                g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 1u] = NWB_PHYSICS_INVALID_INDEX;
                g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 2u] = 0u;
            }
            return;
        }

        float localBestT = 1.0f;
        uint localBestPi = NWB_PHYSICS_INVALID_INDEX;
        uint localHasFb = 0u;
        uint localFbShapeA = NWB_PHYSICS_INVALID_INDEX;
        uint localFbShapeB = NWB_PHYSICS_INVALID_INDEX;
        [loop] for(uint pi = lane; pi < pairCount; pi += NWB_PHYSICS_WORKGROUP_SIZE){
            const NwbPhysicsGpuNarrowphaseManifold candM = g_NwbPhysicsNarrowphaseManifoldBuffers[toiManifoldSlot][pairStart + pi];
            const uint4 pairInfo = candM.pairInfo;
            if(pairInfo.w == 2u || (pairInfo.w == 1u && pairInfo.z == 0u)){
                if(localHasFb == 0u){
                    localHasFb = 1u;
                    localFbShapeA = pairInfo.x;
                    localFbShapeB = pairInfo.y;
                }
            }
            else if(pairInfo.z > 0u && (pairInfo.w == 0u || pairInfo.w == 1u)){
                const float candT = (pairInfo.w == 1u) ? 0.0f : candM.normalPad.w;
                const bool validT = (pairInfo.w == 1u) || (candT > 1.0e-5f);
                if(validT && candT < localBestT){
                    localBestT = candT;
                    localBestPi = pi;
                }
            }
        }
        const uint waveCount = (NWB_PHYSICS_WORKGROUP_SIZE + WaveGetLaneCount() - 1u) / WaveGetLaneCount();
        const uint waveLane = WaveGetLaneIndex();
        const uint waveIdx = lane / WaveGetLaneCount();
        const float wBestT = WaveActiveMin(localBestT);
        const uint matchPi = (localBestPi != NWB_PHYSICS_INVALID_INDEX && localBestT == wBestT) ? localBestPi : NWB_PHYSICS_INVALID_INDEX;
        const uint wBestPi = WaveActiveMin(matchPi);
        const uint wHasFb = WaveActiveAnyTrue(localHasFb != 0u) ? 1u : 0u;
        const uint fbLane = WaveActiveMin((localHasFb != 0u) ? waveLane : NWB_PHYSICS_WORKGROUP_SIZE);
        const uint safeFbLane = min(fbLane, WaveGetLaneCount() - 1u);
        const uint wFbA = WaveReadLaneAt(localFbShapeA, safeFbLane);
        const uint wFbB = WaveReadLaneAt(localFbShapeB, safeFbLane);
        if(waveLane == 0u){
            s_ToiRedT[waveIdx] = wBestT;
            s_ToiRedPi[waveIdx] = wBestPi;
            s_ToiRedFallback[waveIdx] = wHasFb;
            s_ToiRedFbShapeA[waveIdx] = wFbA;
            s_ToiRedFbShapeB[waveIdx] = wFbB;
        }
        GroupMemoryBarrierWithGroupSync();

        if(lane == 0u){
            for(uint wi = 1u; wi < waveCount; ++wi){
                const float otherT = s_ToiRedT[wi];
                const uint otherPi = s_ToiRedPi[wi];
                if(otherPi != NWB_PHYSICS_INVALID_INDEX && (s_ToiRedPi[0] == NWB_PHYSICS_INVALID_INDEX || otherT < s_ToiRedT[0] || (otherT == s_ToiRedT[0] && otherPi < s_ToiRedPi[0]))){
                    s_ToiRedT[0] = otherT;
                    s_ToiRedPi[0] = otherPi;
                }
                if(s_ToiRedFallback[0] == 0u && s_ToiRedFallback[wi] != 0u){
                    s_ToiRedFallback[0] = 1u;
                    s_ToiRedFbShapeA[0] = s_ToiRedFbShapeA[wi];
                    s_ToiRedFbShapeB[0] = s_ToiRedFbShapeB[wi];
                }
            }
        }

        if(lane == 0u){
            if(s_ToiRedFallback[0] != 0u){
                uint fbSA = s_ToiRedFbShapeA[0];
                uint fbSB = s_ToiRedFbShapeB[0];
                if(toiShapeSlot != NWB_PHYSICS_INVALID_INDEX){
                    if(fbSA != NWB_PHYSICS_INVALID_INDEX)
                        fbSA = g_NwbPhysicsShapeProxyBuffers[toiShapeSlot][fbSA].bodyIndexTypeShape.z;
                    if(fbSB != NWB_PHYSICS_INVALID_INDEX)
                        fbSB = g_NwbPhysicsShapeProxyBuffers[toiShapeSlot][fbSB].bodyIndexTypeShape.z;
                }
                if(fbSA == NWB_PHYSICS_INVALID_INDEX)
                    fbSA = defaultShapeA;
                nwbPhysicsEmitEvent(
                    prepCounterSlot,
                    eventRingSlot,
                    maxEvents,
                    NWB_PHYSICS_GPU_EVENT_CPU_FALLBACK,
                    fbSA,
                    fbSB,
                    resSlot,
                    float4(0.0f, 0.0f, 0.0f, 0.0f),
                    float4(0.0f, 1.0f, 0.0f, 0.0f),
                    uint4(resSlot, bIdx, fbSA, fbSB)
                );
            }

            const uint winPi = s_ToiRedPi[0];
            if(winPi == NWB_PHYSICS_INVALID_INDEX){
                g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 1u] = NWB_PHYSICS_INVALID_INDEX;
                g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 2u] = 0u;
            }
            else{
                const uint winManifoldIdx = pairStart + winPi;
                uint bestShapeB = g_NwbPhysicsNarrowphaseManifoldBuffers[toiManifoldSlot][winManifoldIdx].pairInfo.y;
                if(toiShapeSlot != NWB_PHYSICS_INVALID_INDEX && bestShapeB != NWB_PHYSICS_INVALID_INDEX)
                    bestShapeB = g_NwbPhysicsShapeProxyBuffers[toiShapeSlot][bestShapeB].bodyIndexTypeShape.z;
                bool hasDynB = false;
                if(shapeMatSlot != NWB_PHYSICS_INVALID_INDEX && bestShapeB != NWB_PHYSICS_INVALID_INDEX){
                    const uint resSlotB = asuint(g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][bestShapeB].tanFlagsThreshSlot.w);
                    if(resSlotB != NWB_PHYSICS_INVALID_INDEX && resSlotB < resBodyCountLimit && resSlotB != resSlot){
                        const uint flagsB = asuint(g_NwbPhysicsBodyOutBuffers[bodyOutSlot][resSlotB].linearVelocityFlags.w);
                        hasDynB = (flagsB & NWB_PHYSICS_BODY_FLAG_DYNAMIC) != 0u;
                    }
                }
                const uint packedT = asuint(max(s_ToiRedT[0], 0.0f)) & 0x7fffffffu;
                g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 1u] = winManifoldIdx;
                g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 2u] = packedT | (hasDynB ? 0x80000000u : 0u);
            }
        }
        return;
    }

    if(mode == NWB_PHYSICS_RESIDENT_MODE_APPLY_BULLET_TOI){
        const uint bulletCount = g_NwbPhysicsPushConstants.itemCount;
        const uint bulletBaseOffset = g_NwbPhysicsPushConstants.itemOffset;
        const uint bodySimSlot = g_NwbPhysicsPushConstants.slots0.x;
        const uint bodyStateSlot = g_NwbPhysicsPushConstants.slots0.y;
        const uint bodyOutSlot = g_NwbPhysicsPushConstants.slots0.z;
        const uint toiManifoldSlot = g_NwbPhysicsPushConstants.slots0.w;
        const uint bulletMetaSlot = g_NwbPhysicsPushConstants.slots1.x;
        const uint shapeMatSlot = g_NwbPhysicsPushConstants.slots1.y;
        const uint toiShapeSlot = g_NwbPhysicsPushConstants.slots1.z;
        const uint prepCounterSlot = g_NwbPhysicsPushConstants.slots1.w;
        const uint eventRingSlot = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.x);
        const uint maxEvents = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.y);
        const float hitThresh = g_NwbPhysicsPushConstants.gravitySpeculative.z;
        const uint prevPoseSlot = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.w);
        const float restThresh = (g_NwbPhysicsPushConstants.linearSlop >= 0.0f) ? g_NwbPhysicsPushConstants.linearSlop : NWB_PHYSICS_RESTITUTION_THRESHOLD;
        const float dt = g_NwbPhysicsPushConstants.deltaTime;
        const bool serialDynPass = (g_NwbPhysicsPushConstants.flags & 0x80000000u) != 0u;
        const uint resBodyCountLimit = g_NwbPhysicsPushConstants.flags & 0x7fffffffu;

        if(serialDynPass ? (tid != 0u) : (tid >= bulletCount))
            return;
        const uint loopCount = serialDynPass ? bulletCount : 1u;
        [loop] for(uint bIdx = 0u; bIdx < loopCount; ++bIdx){
            const uint metaIdx = bulletBaseOffset + (serialDynPass ? bIdx : tid);
            const uint resSlot = g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 0u];
            const uint winManifoldIdx = g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 1u];
            const uint packedT = g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 2u];
            const uint defaultShapeA = g_NwbPhysicsUintBuffers[bulletMetaSlot][metaIdx * 4u + 3u];
            const bool isSerialMarked = (packedT & 0x80000000u) != 0u;
            if(winManifoldIdx == NWB_PHYSICS_INVALID_INDEX || isSerialMarked != serialDynPass)
                continue;
            nwbPhysicsResApplySingleBulletToi(
                resSlot, defaultShapeA, winManifoldIdx, asfloat(packedT & 0x7fffffffu),
                bodySimSlot, bodyStateSlot, bodyOutSlot, toiManifoldSlot, shapeMatSlot, toiShapeSlot,
                prepCounterSlot, eventRingSlot, prevPoseSlot, maxEvents, hitThresh, restThresh, dt, resBodyCountLimit
            );
        }
        return;
    }

    if(tid >= g_NwbPhysicsPushConstants.itemCount)
        return;

    if(mode == NWB_PHYSICS_RESIDENT_MODE_BUILD_TOI_BODY_SIMS){
        const uint awakeBodyOffset = g_NwbPhysicsPushConstants.itemOffset;
        const uint solverSimSlot = g_NwbPhysicsPushConstants.slots0.x;
        const uint resOutSlot = g_NwbPhysicsPushConstants.slots0.y;
        const uint colPoseSlot = g_NwbPhysicsPushConstants.slots0.z;
        const uint toiBodySimSlot = g_NwbPhysicsPushConstants.slots0.w;
        const uint bodyMaxRadiusSlot = g_NwbPhysicsPushConstants.slots1.x;
        const uint prevPoseSlot = g_NwbPhysicsPushConstants.slots1.y;
        const float dt = g_NwbPhysicsPushConstants.deltaTime;

        NwbPhysicsGpuBodySim gs;
        gs.invInertiaWorld0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
        gs.invInertiaWorld1 = float4(0.0f, 0.0f, 1.0f, 0.0f);
        gs.invInertiaLocal0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
        gs.invInertiaLocal1 = float4(0.0f, 0.0f, 0.0f, 0.0f);
        if(tid < awakeBodyOffset){
            const NwbPhysicsGpuBodyPose p = g_NwbPhysicsBodyPoseBuffers[colPoseSlot][tid];
            gs.positionInvMass = float4(p.originPad.xyz, 0.0f);
            gs.rotation = p.rotation;
            gs.forceLinearDamping = float4(p.originPad.xyz, 0.0f);
            gs.torqueAngularDamping = p.rotation;
            gs.localCenterMinExtent = float4(0.0f, 0.0f, 0.0f, 0.0f);
        }
        else{
            const uint resSlot = tid - awakeBodyOffset;
            const NwbPhysicsGpuBodyOut bo = g_NwbPhysicsBodyOutBuffers[resOutSlot][resSlot];
            const NwbPhysicsGpuBodySim sim = g_NwbPhysicsBodySimBuffers[solverSimSlot][resSlot];
            const float rotMaxR = g_NwbPhysicsFloat4Buffers[bodyMaxRadiusSlot][resSlot].x;
            const float3 c1 = bo.positionSleepTime.xyz;
            const float4 q1 = nwbPhysicsQuatNormalize(bo.rotation);
            const float3 v1 = bo.linearVelocityFlags.xyz;
            const float3 w1 = bo.angularVelocityPad.xyz;
            float3 c0;
            float4 q0;
            nwbPhysicsResLoadPrevPose(prevPoseSlot, resSlot, c1, q1, v1, w1, dt, c0, q0);
            gs.positionInvMass = float4(c1, sim.positionInvMass.w);
            gs.rotation = q1;
            gs.forceLinearDamping = float4(c0, rotMaxR);
            gs.torqueAngularDamping = q0;
            gs.localCenterMinExtent = sim.localCenterMinExtent;
        }
        g_NwbPhysicsBodySimBuffers[toiBodySimSlot][tid] = gs;
        return;
    }
#else
    if(tid >= g_NwbPhysicsPushConstants.itemCount)
        return;

    const uint idx = g_NwbPhysicsPushConstants.itemOffset + tid;
    const uint bodySimSlot = g_NwbPhysicsPushConstants.slots0.x;
    const uint bodyStateSlot = g_NwbPhysicsPushConstants.slots0.y;
    const uint bodyOutSlot = g_NwbPhysicsPushConstants.slots0.z;
    const uint bodyPoseSlot = g_NwbPhysicsPushConstants.slots0.w;
    const uint poseOffset = g_NwbPhysicsPushConstants.slots1.x;

    if(mode == NWB_PHYSICS_RESIDENT_MODE_SYNC_POSES){
        if(bodyPoseSlot != NWB_PHYSICS_INVALID_INDEX){
            const NwbPhysicsGpuBodyOut boSync = g_NwbPhysicsBodyOutBuffers[bodyOutSlot][idx];
            const float3 localCenterSync = g_NwbPhysicsBodySimBuffers[bodySimSlot][idx].localCenterMinExtent.xyz;
            nwbPhysicsWriteResidentBodyPose(bodyPoseSlot, poseOffset, idx, boSync, localCenterSync, max(g_NwbPhysicsPushConstants.deltaTime, 0.0f));
        }
        return;
    }

    NwbPhysicsGpuBodyOut bo;
    NwbPhysicsGpuBodySim sim;
    if(mode == NWB_PHYSICS_RESIDENT_MODE_INTEGRATE_SUBSTEP){
        const uint subStepCount = max(g_NwbPhysicsPushConstants.flags, 1u);
        const float dt = g_NwbPhysicsPushConstants.deltaTime;
        const float h = dt / float(subStepCount);
        bo = nwbPhysicsSolveFreeBodyAndReturnOut(
            bodySimSlot,
            bodyStateSlot,
            bodyOutSlot,
            idx,
            dt,
            subStepCount,
            h,
            g_NwbPhysicsPushConstants.maxLinearVelocity,
            g_NwbPhysicsPushConstants.gravitySpeculative.xyz,
            sim
        );
    }
    else{
        bo = g_NwbPhysicsBodyOutBuffers[bodyOutSlot][idx];
        sim = g_NwbPhysicsBodySimBuffers[bodySimSlot][idx];
        const uint prevPoseSlot = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.z);
        if(prevPoseSlot != NWB_PHYSICS_INVALID_INDEX){
            g_NwbPhysicsFloat4Buffers[prevPoseSlot][idx * 2u + 0u] = float4(sim.positionInvMass.xyz, 1.0f);
            g_NwbPhysicsFloat4Buffers[prevPoseSlot][idx * 2u + 1u] = nwbPhysicsQuatNormalize(sim.rotation);
        }
        const uint preFlags = asuint(bo.linearVelocityFlags.w);
        if((preFlags & NWB_PHYSICS_BODY_FLAG_SLEEPING) != 0u
            && all(bo.linearVelocityFlags.xyz == float3(0.0f, 0.0f, 0.0f))
            && all(bo.angularVelocityPad.xyz == float3(0.0f, 0.0f, 0.0f))
            && all(sim.positionInvMass.xyz == bo.positionSleepTime.xyz)
            && all(sim.rotation == bo.rotation)
            && all(sim.forceLinearDamping.xyz == float3(0.0f, 0.0f, 0.0f))
            && all(sim.torqueAngularDamping.xyz == float3(0.0f, 0.0f, 0.0f))
        ){
            const NwbPhysicsGpuBodyState prevState = g_NwbPhysicsBodyStateBuffers[bodyStateSlot][idx];
            if(asuint(prevState.linearVelocityPad.w) == preFlags
                && asuint(prevState.deltaPositionFlags.w) == preFlags
                && all(prevState.linearVelocityPad.xyz == float3(0.0f, 0.0f, 0.0f))
                && all(prevState.angularVelocityPad.xyz == float3(0.0f, 0.0f, 0.0f))
                && all(prevState.deltaPositionFlags.xyz == float3(0.0f, 0.0f, 0.0f))
                && all(prevState.deltaRotation == float4(0.0f, 0.0f, 0.0f, 1.0f))
            ){
                if(bodyPoseSlot == NWB_PHYSICS_INVALID_INDEX)
                    return;
                const NwbPhysicsGpuBodyPose prevPose = g_NwbPhysicsBodyPoseBuffers[bodyPoseSlot][poseOffset + idx];
                if(all(prevPose.rotation == bo.rotation)
                    && prevPose.originPad.w == sim.invInertiaWorld1.w
                    && all(prevPose.sweepDispFlags.xyz == float3(0.0f, 0.0f, 0.0f))
                ){
                    return;
                }
            }
        }
    }

    uint bodyFlags = asuint(bo.linearVelocityFlags.w);
    const uint bodyMaskWakeSlot = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.x);
    const uint residentBodyCount = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.y);
    if(bodyMaskWakeSlot != NWB_PHYSICS_INVALID_INDEX && idx < residentBodyCount && (bodyFlags & NWB_PHYSICS_BODY_FLAG_DYNAMIC) != 0u && (bodyFlags & NWB_PHYSICS_BODY_FLAG_SLEEPING) == 0u){
        const float coherentSleep = asfloat(g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + idx]);
        if(coherentSleep < bo.positionSleepTime.w){
            bo.positionSleepTime.w = coherentSleep;
            g_NwbPhysicsBodyOutBuffers[bodyOutSlot][idx].positionSleepTime.w = coherentSleep;
        }
    }
    const float timeToSleep = g_NwbPhysicsPushConstants.linearSlop;
    if((bodyFlags & NWB_PHYSICS_BODY_FLAG_SLEEPING) != 0u){
        bo.linearVelocityFlags.xyz = float3(0.0f, 0.0f, 0.0f);
        bo.angularVelocityPad.xyz = float3(0.0f, 0.0f, 0.0f);
        bo.positionSleepTime.w = sim.invInertiaWorld1.w;
    }
    else if((bodyFlags & NWB_PHYSICS_BODY_FLAG_DYNAMIC) != 0u && (bodyFlags & NWB_PHYSICS_BODY_FLAG_ALLOW_SLEEP) != 0u && timeToSleep > 0.0f && bo.positionSleepTime.w >= timeToSleep){
        bodyFlags |= NWB_PHYSICS_BODY_FLAG_SLEEPING;
        bo.linearVelocityFlags = float4(0.0f, 0.0f, 0.0f, asfloat(bodyFlags));
        bo.angularVelocityPad = float4(0.0f, 0.0f, 0.0f, 0.0f);
        g_NwbPhysicsBodyOutBuffers[bodyOutSlot][idx] = bo;
        const uint eventRingSlot = g_NwbPhysicsPushConstants.slots1.y;
        const uint prepCounterSlot = g_NwbPhysicsPushConstants.slots1.z;
        const uint maxEvents = g_NwbPhysicsPushConstants.slots1.w;
        nwbPhysicsEmitEvent(
            prepCounterSlot,
            eventRingSlot,
            maxEvents,
            NWB_PHYSICS_GPU_EVENT_BODY_SLEEP,
            idx,
            0u,
            0u,
            float4(bo.positionSleepTime.xyz, bo.positionSleepTime.w),
            float4(0.0f, 1.0f, 0.0f, 0.0f),
            uint4(idx, NWB_PHYSICS_INVALID_INDEX, 0u, 0u)
        );
    }

    const bool rotChanged = any(bo.rotation != sim.rotation);
    float4 wI0 = sim.invInertiaWorld0;
    float2 wI1 = sim.invInertiaWorld1.xy;
    if(rotChanged)
        nwbPhysicsRotateSymMat3(bo.rotation, sim.invInertiaLocal0, sim.invInertiaLocal1.xy, wI0, wI1);

    g_NwbPhysicsBodySimBuffers[bodySimSlot][idx].positionInvMass = float4(bo.positionSleepTime.xyz, sim.positionInvMass.w);
    g_NwbPhysicsBodySimBuffers[bodySimSlot][idx].rotation = bo.rotation;
    g_NwbPhysicsBodySimBuffers[bodySimSlot][idx].forceLinearDamping = float4(0.0f, 0.0f, 0.0f, sim.forceLinearDamping.w);
    g_NwbPhysicsBodySimBuffers[bodySimSlot][idx].torqueAngularDamping = float4(0.0f, 0.0f, 0.0f, sim.torqueAngularDamping.w);
    if(rotChanged)
        g_NwbPhysicsBodySimBuffers[bodySimSlot][idx].invInertiaWorld0 = wI0;
    g_NwbPhysicsBodySimBuffers[bodySimSlot][idx].invInertiaWorld1 = float4(wI1.x, wI1.y, sim.invInertiaWorld1.z, bo.positionSleepTime.w);

    NwbPhysicsGpuBodyState nextState;
    nextState.linearVelocityPad = float4(bo.linearVelocityFlags.xyz, asfloat(bodyFlags));
    nextState.angularVelocityPad = float4(bo.angularVelocityPad.xyz, 0.0f);
    nextState.deltaPositionFlags = float4(0.0f, 0.0f, 0.0f, asfloat(bodyFlags));
    nextState.deltaRotation = float4(0.0f, 0.0f, 0.0f, 1.0f);
    g_NwbPhysicsBodyStateBuffers[bodyStateSlot][idx] = nextState;

    nwbPhysicsWriteResidentBodyPose(bodyPoseSlot, poseOffset, idx, bo, sim.localCenterMinExtent.xyz, max(g_NwbPhysicsPushConstants.deltaTime, 0.0f));
#endif
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

