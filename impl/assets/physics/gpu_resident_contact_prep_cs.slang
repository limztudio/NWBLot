// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "solver_body_helpers.slangi"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void nwbPhysicsResMakeSoftness(const float hertz, const float zeta, const float h, out float outBiasRate, out float outMassScale, out float outImpulseScale){
    if(hertz <= 0.0f){
        outBiasRate = 0.0f;
        outMassScale = 0.0f;
        outImpulseScale = 0.0f;
        return;
    }
    const float omega = 2.0f * 3.1415926535897932f * hertz;
    const float a1 = 2.0f * zeta + h * omega;
    const float a2 = h * omega * a1;
    const float a3 = 1.0f / (1.0f + a2);
    outBiasRate = omega / a1;
    outMassScale = a2 * a3;
    outImpulseScale = a3;
}

uint nwbPhysicsResHashShapePair(const uint shapeA, const uint shapeB, const uint manifoldSubKey, const uint mask){
    const uint lo = min(shapeA, shapeB);
    const uint hi = max(shapeA, shapeB);
    return ((lo * 73856093u) ^ (hi * 19349663u) ^ (manifoldSubKey * 83492791u)) & mask;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


groupshared uint s_GroupRawCount;
groupshared uint s_GroupRawBase;
groupshared uint s_ColorCounts[NWB_PHYSICS_GRAPH_COLOR_COUNT];
groupshared uint s_ColorBases[NWB_PHYSICS_GRAPH_COLOR_COUNT];
groupshared uint s_WakeSleepHopChanged;


[numthreads(NWB_PHYSICS_WORKGROUP_SIZE, 1, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID, uint3 groupThreadID : SV_GroupThreadID){
    const uint tid = dispatchThreadID.x;
    const uint localTid = groupThreadID.x;
    const uint mode = g_NwbPhysicsPushConstants.modeOrSecondaryCount;
    const uint flags = g_NwbPhysicsPushConstants.flags;

    if(mode == NWB_PHYSICS_RES_PREP_MODE_CLEAR){
        const uint itemCount = g_NwbPhysicsPushConstants.itemCount;
        const uint residentBodyCount = g_NwbPhysicsPushConstants.itemOffset;
        const uint warmCap = flags;
        const uint prepCountersSlot = g_NwbPhysicsPushConstants.slots0.x;
        const uint colorMetaSlot = g_NwbPhysicsPushConstants.slots0.y;
        const uint colorIndirectSlot = g_NwbPhysicsPushConstants.slots0.z;
        const uint bodyMaskWakeSlot = g_NwbPhysicsPushConstants.slots0.w;
        const uint warmNextSlot = g_NwbPhysicsPushConstants.slots1.x;
        const uint counterSlot = g_NwbPhysicsPushConstants.slots1.y;
        const uint maxPairs = g_NwbPhysicsPushConstants.slots1.z;

        if(tid == 0u){
            [loop] for(uint k = 0u; k < 32u; ++k)
                g_NwbPhysicsUintBuffers[prepCountersSlot][k] = 0u;
            g_NwbPhysicsUintBuffers[prepCountersSlot][34u] = 0u;
            g_NwbPhysicsUintBuffers[prepCountersSlot][35u] = 0u;
            g_NwbPhysicsUintBuffers[prepCountersSlot][36u] = 0u;
            g_NwbPhysicsUintBuffers[prepCountersSlot][37u] = 0u;
            [loop] for(uint k = 0u; k < NWB_PHYSICS_RES_COLOR_META_UINT_COUNT; ++k)
                g_NwbPhysicsUintBuffers[colorMetaSlot][k] = 0u;
            [loop] for(uint c = 0u; c <= NWB_PHYSICS_RES_INDIRECT_SLEEP_HOP_SLOT; ++c){
                const uint base = c * 3u;
                g_NwbPhysicsUintBuffers[colorIndirectSlot][base + 0u] = 0u;
                g_NwbPhysicsUintBuffers[colorIndirectSlot][base + 1u] = 1u;
                g_NwbPhysicsUintBuffers[colorIndirectSlot][base + 2u] = 1u;
            }
            const uint clearJointCount = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.z);
            const uint rawManifolds = (counterSlot != NWB_PHYSICS_INVALID_INDEX) ? g_NwbPhysicsUintBuffers[counterSlot][2u] : maxPairs;
            const uint activeManifolds = (maxPairs > 0u) ? min(rawManifolds, maxPairs) : rawManifolds;
            if(counterSlot != NWB_PHYSICS_INVALID_INDEX && maxPairs > 0u){
                const uint rawPrim = g_NwbPhysicsUintBuffers[counterSlot][0u];
                const uint rawComplex = g_NwbPhysicsUintBuffers[counterSlot][1u];
                const uint rawMesh = g_NwbPhysicsUintBuffers[counterSlot][5u];
                const uint rawTerrain = g_NwbPhysicsUintBuffers[counterSlot][6u];
                g_NwbPhysicsUintBuffers[prepCountersSlot][4u] = (rawManifolds > maxPairs) ? (rawManifolds - maxPairs) : 0u;
                g_NwbPhysicsUintBuffers[prepCountersSlot][6u] = (
                    (rawPrim > maxPairs)
                    || (rawComplex > (maxPairs - rawPrim))
                    || (rawMesh > maxPairs)
                    || (rawTerrain > (maxPairs - rawMesh))
                ) ? 1u : 0u;
                g_NwbPhysicsUintBuffers[prepCountersSlot][7u] = g_NwbPhysicsUintBuffers[counterSlot][4u];
            }
            g_NwbPhysicsUintBuffers[prepCountersSlot][32u] = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.x);
            g_NwbPhysicsUintBuffers[prepCountersSlot][33u] = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.y);
            const uint buildGroups = (activeManifolds > 0u)
                ? ((activeManifolds + NWB_PHYSICS_WORKGROUP_SIZE - 1u) / NWB_PHYSICS_WORKGROUP_SIZE)
                : 0u;
            g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_BUILD_SLOT * 3u + 0u] = buildGroups;
            if(maxPairs == 0u && clearJointCount > 0u){
                const uint jointWakeGroups = (clearJointCount <= 512u) ? 1u : ((clearJointCount + NWB_PHYSICS_WORKGROUP_SIZE - 1u) / NWB_PHYSICS_WORKGROUP_SIZE);
                g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_WAKE_HOP_SLOT * 3u + 0u] = jointWakeGroups;
            }
        }
        if(tid >= itemCount)
            return;
        if(tid < residentBodyCount && bodyMaskWakeSlot != NWB_PHYSICS_INVALID_INDEX){
            g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][tid] = 0u;
            g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + tid] = 0u;
        }
        if(tid < warmCap && warmNextSlot != NWB_PHYSICS_INVALID_INDEX){
            g_NwbPhysicsWarmCacheBuffers[warmNextSlot][tid].keyMeta = uint4(NWB_PHYSICS_INVALID_INDEX, NWB_PHYSICS_INVALID_INDEX, 0u, 0u);
        }
        return;
    }

    if(mode == NWB_PHYSICS_RES_PREP_MODE_PREFIX_COLORS){
        if(tid != 0u)
            return;
        const uint residentBodyCount = g_NwbPhysicsPushConstants.itemOffset;
        const uint prepCountersSlot = g_NwbPhysicsPushConstants.slots0.x;
        const uint colorMetaSlot = g_NwbPhysicsPushConstants.slots0.y;
        const uint colorIndirectSlot = g_NwbPhysicsPushConstants.slots0.z;
        const uint maxConstraints = flags;
        const uint restColorMask = g_NwbPhysicsUintBuffers[prepCountersSlot][34u];

        uint runningOffset = 0u;
        [loop] for(uint c = 0u; c < NWB_PHYSICS_GRAPH_COLOR_COUNT; ++c){
            const uint rawCnt = g_NwbPhysicsUintBuffers[prepCountersSlot][8u + c];
            const uint avail = (maxConstraints > runningOffset) ? (maxConstraints - runningOffset) : 0u;
            const uint cnt = min(rawCnt, avail);
            g_NwbPhysicsUintBuffers[colorMetaSlot][c * 2u + 0u] = runningOffset;
            g_NwbPhysicsUintBuffers[colorMetaSlot][c * 2u + 1u] = cnt;
            runningOffset += cnt;
        }

        const uint fusedStartColor = (runningOffset <= NWB_PHYSICS_RES_FUSED_ALL_MAX_CONTACTS) ? 0u : NWB_PHYSICS_RES_WIDE_COLOR_COUNT;
        g_NwbPhysicsUintBuffers[colorMetaSlot][NWB_PHYSICS_GRAPH_COLOR_COUNT * 2u + 0u] = 0u;
        g_NwbPhysicsUintBuffers[colorMetaSlot][NWB_PHYSICS_GRAPH_COLOR_COUNT * 2u + 1u] = runningOffset;
        g_NwbPhysicsUintBuffers[colorMetaSlot][NWB_PHYSICS_GRAPH_COLOR_COUNT * 2u + 2u] = fusedStartColor;

        bool fusedHasWork = false;
        bool fusedHasRest = false;
        [loop] for(uint c = 0u; c < NWB_PHYSICS_GRAPH_COLOR_COUNT; ++c){
            const uint cnt = g_NwbPhysicsUintBuffers[colorMetaSlot][c * 2u + 1u];
            const bool colorHasRest = (restColorMask & (1u << c)) != 0u;
            if(c < fusedStartColor){
                const uint groups = (cnt > 0u) ? ((cnt + NWB_PHYSICS_WORKGROUP_SIZE - 1u) / NWB_PHYSICS_WORKGROUP_SIZE) : 0u;
                g_NwbPhysicsUintBuffers[colorIndirectSlot][c * 3u + 0u] = groups;
                g_NwbPhysicsUintBuffers[colorIndirectSlot][c * 3u + 1u] = 1u;
                g_NwbPhysicsUintBuffers[colorIndirectSlot][c * 3u + 2u] = 1u;
                const uint restIndSlot = NWB_PHYSICS_RES_INDIRECT_REST_WIDE_BASE_SLOT + c;
                g_NwbPhysicsUintBuffers[colorIndirectSlot][restIndSlot * 3u + 0u] = colorHasRest ? groups : 0u;
                g_NwbPhysicsUintBuffers[colorIndirectSlot][restIndSlot * 3u + 1u] = 1u;
                g_NwbPhysicsUintBuffers[colorIndirectSlot][restIndSlot * 3u + 2u] = 1u;
            }
            else{
                if(cnt > 0u){
                    fusedHasWork = true;
                    if(colorHasRest)
                        fusedHasRest = true;
                }
                if(c < NWB_PHYSICS_RES_WIDE_COLOR_COUNT){
                    g_NwbPhysicsUintBuffers[colorIndirectSlot][c * 3u + 0u] = 0u;
                    g_NwbPhysicsUintBuffers[colorIndirectSlot][c * 3u + 1u] = 1u;
                    g_NwbPhysicsUintBuffers[colorIndirectSlot][c * 3u + 2u] = 1u;
                    const uint restIndSlot = NWB_PHYSICS_RES_INDIRECT_REST_WIDE_BASE_SLOT + c;
                    g_NwbPhysicsUintBuffers[colorIndirectSlot][restIndSlot * 3u + 0u] = 0u;
                    g_NwbPhysicsUintBuffers[colorIndirectSlot][restIndSlot * 3u + 1u] = 1u;
                    g_NwbPhysicsUintBuffers[colorIndirectSlot][restIndSlot * 3u + 2u] = 1u;
                }
            }
        }
        g_NwbPhysicsUintBuffers[colorMetaSlot][NWB_PHYSICS_GRAPH_COLOR_COUNT * 2u + 3u] = fusedHasWork ? 1u : 0u;
        g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_FUSED_SLOT * 3u + 0u] = fusedHasWork ? 1u : 0u;
        g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_FUSED_SLOT * 3u + 1u] = 1u;
        g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_FUSED_SLOT * 3u + 2u] = 1u;
        g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_REST_FUSED_SLOT * 3u + 0u] = fusedHasRest ? 1u : 0u;
        g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_REST_FUSED_SLOT * 3u + 1u] = 1u;
        g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_REST_FUSED_SLOT * 3u + 2u] = 1u;
        const uint wakeGroups = (g_NwbPhysicsUintBuffers[prepCountersSlot][35u] != 0u && residentBodyCount > 0u)
            ? ((residentBodyCount + NWB_PHYSICS_WORKGROUP_SIZE - 1u) / NWB_PHYSICS_WORKGROUP_SIZE)
            : 0u;
        g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_WAKE_BODIES_SLOT * 3u + 0u] = wakeGroups;
        g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_WAKE_BODIES_SLOT * 3u + 1u] = 1u;
        g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_WAKE_BODIES_SLOT * 3u + 2u] = 1u;
        g_NwbPhysicsUintBuffers[prepCountersSlot][2u] = runningOffset;
        const uint allGroups = (runningOffset > 0u) ? ((runningOffset + NWB_PHYSICS_WORKGROUP_SIZE - 1u) / NWB_PHYSICS_WORKGROUP_SIZE) : 0u;
        g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_ALL_SLOT * 3u + 0u] = allGroups;
        g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_ALL_SLOT * 3u + 1u] = 1u;
        g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_ALL_SLOT * 3u + 2u] = 1u;
        const uint prefixJointCount = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.z);
        const uint totalWakeEdges = runningOffset + prefixJointCount;
        uint wakeHopGroups = 0u;
        if(totalWakeEdges > 0u)
            wakeHopGroups = ((maxConstraints + prefixJointCount) <= 512u) ? 1u : ((totalWakeEdges + NWB_PHYSICS_WORKGROUP_SIZE - 1u) / NWB_PHYSICS_WORKGROUP_SIZE);
        g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_WAKE_HOP_SLOT * 3u + 0u] = wakeHopGroups;
        return;
    }

    if(mode == NWB_PHYSICS_RES_PREP_MODE_SCATTER_CONSTRAINTS){
        const uint prepCountersSlot = g_NwbPhysicsPushConstants.slots0.x;
        const uint colorMetaSlot = g_NwbPhysicsPushConstants.slots0.y;
        const uint rawConstraintSlot = g_NwbPhysicsPushConstants.slots0.z;
        const uint constraintSlot = g_NwbPhysicsPushConstants.slots0.w;
        const uint rawMetaFeatSlot = g_NwbPhysicsPushConstants.slots1.x;
        const uint sortedMetaFeatSlot = g_NwbPhysicsPushConstants.slots1.y;
        const uint contactTotalImpSlot = g_NwbPhysicsPushConstants.slots1.z;
        const uint rawAuxSlot = g_NwbPhysicsPushConstants.slots1.w;
        const uint sortedAuxSlot = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.x);
        const uint totalCount = g_NwbPhysicsUintBuffers[prepCountersSlot][2u];
        if(tid >= totalCount)
            return;

        const uint4 rawMeta = asuint(g_NwbPhysicsFloat4Buffers[rawMetaFeatSlot][tid * 2u + 0u]);
        const uint4 rawFeat = asuint(g_NwbPhysicsFloat4Buffers[rawMetaFeatSlot][tid * 2u + 1u]);
        const uint colorIdx = rawMeta.x & 0xffu;
        const uint localIdx = rawMeta.y;
        const uint colorOffset = g_NwbPhysicsUintBuffers[colorMetaSlot][colorIdx * 2u + 0u];
        const uint colorCount = g_NwbPhysicsUintBuffers[colorMetaSlot][colorIdx * 2u + 1u];
        if(localIdx >= colorCount)
            return;
        const uint dstIdx = colorOffset + localIdx;
        NwbPhysicsGpuContactConstraint gcScatter = g_NwbPhysicsContactConstraintBuffers[rawConstraintSlot][tid];
        if(
            gcScatter.indicesCountFlags.w != NWB_PHYSICS_INVALID_INDEX
            && rawAuxSlot != NWB_PHYSICS_INVALID_INDEX
            && sortedAuxSlot != NWB_PHYSICS_INVALID_INDEX
        ){
            const uint rawAuxBase = (gcScatter.indicesCountFlags.w & NWB_PHYSICS_CONTACT_AUX_INDEX_MASK) * NWB_PHYSICS_CONTACT_AUX_STRIDE_FLOAT4;
            const uint dstAuxBase = dstIdx * NWB_PHYSICS_CONTACT_AUX_STRIDE_FLOAT4;
            g_NwbPhysicsFloat4Buffers[sortedAuxSlot][dstAuxBase + 0u] = g_NwbPhysicsFloat4Buffers[rawAuxSlot][rawAuxBase + 0u];
            g_NwbPhysicsFloat4Buffers[sortedAuxSlot][dstAuxBase + 1u] = g_NwbPhysicsFloat4Buffers[rawAuxSlot][rawAuxBase + 1u];
            g_NwbPhysicsFloat4Buffers[sortedAuxSlot][dstAuxBase + 2u] = g_NwbPhysicsFloat4Buffers[rawAuxSlot][rawAuxBase + 2u];
            g_NwbPhysicsFloat4Buffers[sortedAuxSlot][dstAuxBase + 3u] = g_NwbPhysicsFloat4Buffers[rawAuxSlot][rawAuxBase + 3u];
            gcScatter.indicesCountFlags.w = (gcScatter.indicesCountFlags.w & ~NWB_PHYSICS_CONTACT_AUX_INDEX_MASK) | (dstIdx & NWB_PHYSICS_CONTACT_AUX_INDEX_MASK);
        }
        g_NwbPhysicsContactConstraintBuffers[constraintSlot][dstIdx] = gcScatter;
        g_NwbPhysicsFloat4Buffers[sortedMetaFeatSlot][dstIdx * 2u + 0u] = asfloat(rawMeta);
        g_NwbPhysicsFloat4Buffers[sortedMetaFeatSlot][dstIdx * 2u + 1u] = asfloat(rawFeat);
        if(contactTotalImpSlot != NWB_PHYSICS_INVALID_INDEX)
            g_NwbPhysicsFloat4Buffers[contactTotalImpSlot][dstIdx] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    if(mode == NWB_PHYSICS_RES_PREP_MODE_STORE_WARM_START){
        const uint warmMask = g_NwbPhysicsPushConstants.itemCount;
        const uint maxEvents = (flags >> 1u) * 64u;
        const bool hasHitEvents = (flags & 1u) != 0u;
        const float hitThresh = g_NwbPhysicsPushConstants.linearSlop;
        const uint constraintSlot = g_NwbPhysicsPushConstants.slots0.x;
        const uint contactImpOutSlot = g_NwbPhysicsPushConstants.slots0.y;
        const uint sortedMetaFeatSlot = g_NwbPhysicsPushConstants.slots0.z;
        const uint warmNextSlot = g_NwbPhysicsPushConstants.slots0.w;
        const uint prepCountersSlot = g_NwbPhysicsPushConstants.slots1.x;
        const uint eventRingSlot = g_NwbPhysicsPushConstants.slots1.y;
        const uint shapeMatSlot = g_NwbPhysicsPushConstants.slots1.z;
        const uint bodySimSlot = g_NwbPhysicsPushConstants.slots1.w;
        const uint totalCount = g_NwbPhysicsUintBuffers[prepCountersSlot][2u];
        if(tid >= totalCount)
            return;

        const uint4 meta = asuint(g_NwbPhysicsFloat4Buffers[sortedMetaFeatSlot][tid * 2u + 0u]);
        const uint4 feat = asuint(g_NwbPhysicsFloat4Buffers[sortedMetaFeatSlot][tid * 2u + 1u]);
        const NwbPhysicsGpuContactImpulseOut imp = g_NwbPhysicsContactImpulseOutBuffers[contactImpOutSlot][tid];
        const uint ptCount = min((meta.x >> 28u) & 7u, NWB_PHYSICS_MAX_MANIFOLD_POINTS);
        const uint manifoldSubKey = (meta.x >> 31u) & 1u;
        const uint shapeA = meta.z;
        const uint shapeB = meta.w;
        const uint curWarmGen = g_NwbPhysicsUintBuffers[prepCountersSlot][33u];

        if(warmNextSlot != NWB_PHYSICS_INVALID_INDEX && warmMask > 0u && curWarmGen != 0u){
            const uint baseSlot = nwbPhysicsResHashShapePair(shapeA, shapeB, manifoldSubKey, warmMask);
            const uint targetW = (curWarmGen << 5u) | ((ptCount & 7u) << 2u) | ((manifoldSubKey & 1u) << 1u) | 1u;
            bool warmInserted = false;
            [loop] for(uint p = 0u; p < NWB_PHYSICS_GPU_WARM_CACHE_MAX_PROBE; ++p){
                const uint slot = (baseSlot + p) & warmMask;
                const uint curW = g_NwbPhysicsWarmCacheBuffers[warmNextSlot][slot].keyMeta.w;
                if((curW >> 5u) == curWarmGen)
                    continue;
                uint prevW = 0u;
                InterlockedCompareExchange(g_NwbPhysicsWarmCacheBuffers[warmNextSlot][slot].keyMeta.w, curW, targetW, prevW);
                if(prevW == curW){
                    g_NwbPhysicsWarmCacheBuffers[warmNextSlot][slot].keyMeta.x = shapeA;
                    g_NwbPhysicsWarmCacheBuffers[warmNextSlot][slot].keyMeta.y = shapeB;
                    g_NwbPhysicsWarmCacheBuffers[warmNextSlot][slot].keyMeta.z = asuint(imp.frictionTwistRollX.z);
                    g_NwbPhysicsWarmCacheBuffers[warmNextSlot][slot].featureIds = feat;
                    g_NwbPhysicsWarmCacheBuffers[warmNextSlot][slot].normalImpulses = imp.normalImpulses;
                    const uint rollXYPacked = f32tof16(imp.frictionTwistRollX.w) | (f32tof16(imp.rollYZMaxApproach.x) << 16u);
                    g_NwbPhysicsWarmCacheBuffers[warmNextSlot][slot].fricRoll = float4(imp.frictionTwistRollX.x, imp.frictionTwistRollX.y, asfloat(rollXYPacked), imp.rollYZMaxApproach.y);
                    warmInserted = true;
                    break;
                }
            }
            if(!warmInserted)
                InterlockedAdd(g_NwbPhysicsUintBuffers[prepCountersSlot][3u], 1u);
        }

        if(hasHitEvents && shapeMatSlot != NWB_PHYSICS_INVALID_INDEX && imp.rollYZMaxApproach.z >= hitThresh){
            const NwbPhysicsGpuShapeMaterial matA = g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeA];
            const NwbPhysicsGpuShapeMaterial matB = g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeB];
            const uint matFA = asuint(matA.tanFlagsThreshSlot.y);
            const uint matFB = asuint(matB.tanFlagsThreshSlot.y);
            if(((matFA | matFB) & NWB_PHYSICS_MAT_FLAG_ENABLE_HIT_EVENTS) != 0u){
                const uint maxIdx = min(asuint(imp.rollYZMaxApproach.w), NWB_PHYSICS_MAX_MANIFOLD_POINTS - 1u);
                const float maxNormImp = imp.totalNormalImpulses[maxIdx];
                if(maxNormImp > 0.0f){
                    const uint4 idCf = g_NwbPhysicsContactConstraintBuffers[constraintSlot][tid].indicesCountFlags;
                    const uint slotA = idCf.x;
                    const uint slotB = idCf.y;
                    const uint bodyIdA = asuint(matA.surfVelBodyId.w);
                    const uint bodyIdB = asuint(matB.surfVelBodyId.w);
                    const float3 nHit = g_NwbPhysicsContactConstraintBuffers[constraintSlot][tid].normalFriction.xyz;
                    float3 worldPt = g_NwbPhysicsContactConstraintBuffers[constraintSlot][tid].points[maxIdx].rABaseSep.xyz;
                    if(slotA != NWB_PHYSICS_INVALID_INDEX && bodySimSlot != NWB_PHYSICS_INVALID_INDEX)
                        worldPt = g_NwbPhysicsBodySimBuffers[bodySimSlot][slotA].positionInvMass.xyz + worldPt;
                    else if(slotB != NWB_PHYSICS_INVALID_INDEX && bodySimSlot != NWB_PHYSICS_INVALID_INDEX)
                        worldPt = g_NwbPhysicsBodySimBuffers[bodySimSlot][slotB].positionInvMass.xyz + g_NwbPhysicsContactConstraintBuffers[constraintSlot][tid].points[maxIdx].rBRelVel.xyz;
                    nwbPhysicsEmitEvent(
                        prepCountersSlot,
                        eventRingSlot,
                        maxEvents,
                        NWB_PHYSICS_GPU_EVENT_CONTACT_HIT,
                        shapeA,
                        shapeB,
                        (slotA & 0xffffu) | ((slotB & 0xffffu) << 16u),
                        float4(worldPt, maxNormImp),
                        float4(nHit, imp.rollYZMaxApproach.z),
                        uint4(bodyIdA, bodyIdB, slotA, slotB)
                    );
                }
            }
        }
        return;
    }

    if(mode == NWB_PHYSICS_RES_PREP_MODE_WAKE_BODIES){
        const uint residentBodyCount = g_NwbPhysicsPushConstants.itemCount;
        const uint wakeOffset = g_NwbPhysicsPushConstants.itemOffset;
        const uint maxEvents = flags;
        const uint bodySimSlot = g_NwbPhysicsPushConstants.slots0.x;
        const uint bodyStateSlot = g_NwbPhysicsPushConstants.slots0.y;
        const uint bodyMaskWakeSlot = g_NwbPhysicsPushConstants.slots0.z;
        const uint prepCountersSlot = g_NwbPhysicsPushConstants.slots0.w;
        const uint eventRingSlot = g_NwbPhysicsPushConstants.slots1.x;
        if(tid >= residentBodyCount || g_NwbPhysicsUintBuffers[prepCountersSlot][35u] == 0u)
            return;
        if(g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][wakeOffset + tid] == 0u)
            return;
        const uint oldFlags = asuint(g_NwbPhysicsBodyStateBuffers[bodyStateSlot][tid].deltaPositionFlags.w);
        uint wakeFlags = oldFlags;
        nwbPhysicsWakeResidentBody(
            bodySimSlot,
            bodyStateSlot,
            prepCountersSlot,
            eventRingSlot,
            maxEvents,
            tid,
            g_NwbPhysicsBodySimBuffers[bodySimSlot][tid].positionInvMass.xyz,
            NWB_PHYSICS_INVALID_INDEX,
            wakeFlags
        );
        return;
    }

    if(mode == NWB_PHYSICS_RES_PREP_MODE_PROPAGATE_SLEEP_WAKE){
        const uint residentBodyCount = g_NwbPhysicsPushConstants.itemOffset;
        const uint constraintSlot = g_NwbPhysicsPushConstants.slots0.x;
        const uint bodyStateSlot = g_NwbPhysicsPushConstants.slots0.y;
        const uint bodyOutSlot = g_NwbPhysicsPushConstants.slots0.z;
        const uint bodyMaskWakeSlot = g_NwbPhysicsPushConstants.slots0.w;
        const uint prepCountersSlot = g_NwbPhysicsPushConstants.slots1.x;
        if(bodyMaskWakeSlot == NWB_PHYSICS_INVALID_INDEX || residentBodyCount == 0u)
            return;

        if((flags & 4u) != 0u){
            if(tid >= residentBodyCount)
                return;
            const NwbPhysicsGpuBodyOut boInit = g_NwbPhysicsBodyOutBuffers[bodyOutSlot][tid];
            const uint bFlags = asuint(boInit.linearVelocityFlags.w);
            const bool canSleep = (bFlags & NWB_PHYSICS_BODY_FLAG_ALLOW_SLEEP) != 0u;
            const bool isDyn = (bFlags & NWB_PHYSICS_BODY_FLAG_DYNAMIC) != 0u;
            const bool isSlp = (bFlags & NWB_PHYSICS_BODY_FLAG_SLEEPING) != 0u;
            uint initVal = 0xffffffffu;
            if(isDyn && !isSlp)
                initVal = canSleep ? asuint(max(boInit.positionSleepTime.w, 0.0f)) : 0u;
            g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + tid] = initVal;
            if(isDyn && !isSlp && initVal > 0u){
                g_NwbPhysicsUintBuffers[prepCountersSlot][36u] = 1u;
                const uint colorIndirectSlot = g_NwbPhysicsPushConstants.slots1.y;
                if(colorIndirectSlot != NWB_PHYSICS_INVALID_INDEX){
                    const uint maxPairs = asuint(g_NwbPhysicsPushConstants.invDeltaTime);
                    const uint jointCount = asuint(g_NwbPhysicsPushConstants.deltaTime);
                    const uint contactCount = (constraintSlot != NWB_PHYSICS_INVALID_INDEX)
                        ? min(g_NwbPhysicsUintBuffers[prepCountersSlot][2u], maxPairs)
                        : 0u;
                    const uint totalEdges = contactCount + jointCount;
                    uint sleepHopGroups = 0u;
                    if(totalEdges > 0u)
                        sleepHopGroups = ((maxPairs + jointCount) <= 512u) ? 1u : ((totalEdges + NWB_PHYSICS_WORKGROUP_SIZE - 1u) / NWB_PHYSICS_WORKGROUP_SIZE);
                    g_NwbPhysicsUintBuffers[colorIndirectSlot][NWB_PHYSICS_RES_INDIRECT_SLEEP_HOP_SLOT * 3u + 0u] = sleepHopGroups;
                }
            }
            return;
        }

        const uint jointConstraintSlot = g_NwbPhysicsPushConstants.slots1.y;
        const uint contactCount = (constraintSlot != NWB_PHYSICS_INVALID_INDEX)
            ? min(g_NwbPhysicsUintBuffers[prepCountersSlot][2u], g_NwbPhysicsPushConstants.itemCount)
            : 0u;
        const uint jointCount = (jointConstraintSlot != NWB_PHYSICS_INVALID_INDEX)
            ? asuint(g_NwbPhysicsPushConstants.deltaTime)
            : 0u;
        const uint totalEdges = contactCount + jointCount;
        const bool sleepCoherency = (flags & 1u) != 0u;

        if((flags & 16u) != 0u){
            if(totalEdges == 0u || (sleepCoherency && g_NwbPhysicsUintBuffers[prepCountersSlot][36u] == 0u))
                return;
            [loop] for(uint hop = 0u; hop < 16u; ++hop){
                if(localTid == 0u)
                    s_WakeSleepHopChanged = 0u;
                GroupMemoryBarrierWithGroupSync();

                [loop] for(uint edgeIdx = localTid; edgeIdx < totalEdges; edgeIdx += NWB_PHYSICS_WORKGROUP_SIZE){
                    uint slotA = NWB_PHYSICS_INVALID_INDEX;
                    uint slotB = NWB_PHYSICS_INVALID_INDEX;
                    if(edgeIdx < contactCount){
                        const uint4 cMeta = g_NwbPhysicsContactConstraintBuffers[constraintSlot][edgeIdx].indicesCountFlags;
                        if(cMeta.z == 0u)
                            continue;
                        slotA = cMeta.x;
                        slotB = cMeta.y;
                    }
                    else{
                        const uint4 jMeta = g_NwbPhysicsJointConstraintBuffers[jointConstraintSlot][edgeIdx - contactCount].indicesTypeFlags;
                        if((jMeta.w & NWB_PHYSICS_JOINT_FLAG_BROKEN) != 0u)
                            continue;
                        slotA = jMeta.x;
                        slotB = jMeta.y;
                    }
                    if(slotA >= residentBodyCount || slotB >= residentBodyCount || slotA == slotB)
                        continue;

                    if(sleepCoherency){
                        const uint tA = g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotA];
                        const uint tB = g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotB];
                        if(tA == 0xffffffffu || tB == 0xffffffffu)
                            continue;
                        const uint tMin = min(tA, tB);
                        if(tMin < tA){
                            InterlockedMin(g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotA], tMin);
                            InterlockedOr(s_WakeSleepHopChanged, 1u);
                        }
                        if(tMin < tB){
                            InterlockedMin(g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotB], tMin);
                            InterlockedOr(s_WakeSleepHopChanged, 1u);
                        }
                    }
                    else{
                        const uint flagsA = asuint(g_NwbPhysicsBodyStateBuffers[bodyStateSlot][slotA].deltaPositionFlags.w);
                        const uint flagsB = asuint(g_NwbPhysicsBodyStateBuffers[bodyStateSlot][slotB].deltaPositionFlags.w);
                        const bool dynA = (flagsA & NWB_PHYSICS_BODY_FLAG_DYNAMIC) != 0u;
                        const bool dynB = (flagsB & NWB_PHYSICS_BODY_FLAG_DYNAMIC) != 0u;
                        if(!dynA && !dynB)
                            continue;
                        const bool awakeA = ((flagsA & NWB_PHYSICS_BODY_FLAG_SLEEPING) == 0u) || (dynA && g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotA] != 0u);
                        const bool awakeB = ((flagsB & NWB_PHYSICS_BODY_FLAG_SLEEPING) == 0u) || (dynB && g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotB] != 0u);
                        if(awakeA && dynB && !awakeB){
                            g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotB] = 1u;
                            g_NwbPhysicsUintBuffers[prepCountersSlot][35u] = 1u;
                            InterlockedOr(s_WakeSleepHopChanged, 1u);
                        }
                        else if(awakeB && dynA && !awakeA){
                            g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotA] = 1u;
                            g_NwbPhysicsUintBuffers[prepCountersSlot][35u] = 1u;
                            InterlockedOr(s_WakeSleepHopChanged, 1u);
                        }
                    }
                }
                AllMemoryBarrierWithGroupSync();
                if(s_WakeSleepHopChanged == 0u)
                    break;
            }
            return;
        }

        const uint hopIdx = flags >> 5u;
        if(sleepCoherency){
            if(g_NwbPhysicsUintBuffers[prepCountersSlot][36u] < (hopIdx + 1u))
                return;
        }
        else if(hopIdx > 0u && g_NwbPhysicsUintBuffers[prepCountersSlot][37u] < hopIdx){
            return;
        }
        if(tid >= totalEdges)
            return;

        uint slotA = NWB_PHYSICS_INVALID_INDEX;
        uint slotB = NWB_PHYSICS_INVALID_INDEX;
        if(tid < contactCount){
            const uint4 cMeta = g_NwbPhysicsContactConstraintBuffers[constraintSlot][tid].indicesCountFlags;
            if(cMeta.z == 0u)
                return;
            slotA = cMeta.x;
            slotB = cMeta.y;
        }
        else{
            const uint4 jMeta = g_NwbPhysicsJointConstraintBuffers[jointConstraintSlot][tid - contactCount].indicesTypeFlags;
            if((jMeta.w & NWB_PHYSICS_JOINT_FLAG_BROKEN) != 0u)
                return;
            slotA = jMeta.x;
            slotB = jMeta.y;
        }
        if(slotA >= residentBodyCount || slotB >= residentBodyCount || slotA == slotB)
            return;

        if(sleepCoherency){
            const uint tA = g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotA];
            const uint tB = g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotB];
            if(tA == 0xffffffffu || tB == 0xffffffffu)
                return;
            const uint tMin = min(tA, tB);
            bool changed = false;
            if(tMin < tA){
                InterlockedMin(g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotA], tMin);
                changed = true;
            }
            if(tMin < tB){
                InterlockedMin(g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotB], tMin);
                changed = true;
            }
            if(changed && g_NwbPhysicsUintBuffers[prepCountersSlot][36u] < (hopIdx + 2u))
                g_NwbPhysicsUintBuffers[prepCountersSlot][36u] = hopIdx + 2u;
            return;
        }

        const uint flagsA = asuint(g_NwbPhysicsBodyStateBuffers[bodyStateSlot][slotA].deltaPositionFlags.w);
        const uint flagsB = asuint(g_NwbPhysicsBodyStateBuffers[bodyStateSlot][slotB].deltaPositionFlags.w);
        const bool dynA = (flagsA & NWB_PHYSICS_BODY_FLAG_DYNAMIC) != 0u;
        const bool dynB = (flagsB & NWB_PHYSICS_BODY_FLAG_DYNAMIC) != 0u;
        if(!dynA && !dynB)
            return;
        const bool awakeA = ((flagsA & NWB_PHYSICS_BODY_FLAG_SLEEPING) == 0u) || (dynA && g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotA] != 0u);
        const bool awakeB = ((flagsB & NWB_PHYSICS_BODY_FLAG_SLEEPING) == 0u) || (dynB && g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotB] != 0u);
        if(awakeA && dynB && !awakeB){
            g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotB] = 1u;
            g_NwbPhysicsUintBuffers[prepCountersSlot][35u] = 1u;
            g_NwbPhysicsUintBuffers[prepCountersSlot][37u] = hopIdx + 1u;
        }
        else if(awakeB && dynA && !awakeA){
            g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotA] = 1u;
            g_NwbPhysicsUintBuffers[prepCountersSlot][35u] = 1u;
            g_NwbPhysicsUintBuffers[prepCountersSlot][37u] = hopIdx + 1u;
        }
        return;
    }

    if(mode != NWB_PHYSICS_RES_PREP_MODE_BUILD_CONSTRAINTS)
        return;

    const bool enableSoftening = (flags & 2u) != 0u;
    const bool enableWarmStarting = (flags & 4u) != 0u;
    const uint warmPow2 = (flags >> 8u) & 0x1fu;
    const uint warmMask = (warmPow2 > 0u) ? ((1u << warmPow2) - 1u) : 0u;
    const uint maxEvents = (flags >> 16u) * 64u;
    const uint maxPairs = g_NwbPhysicsPushConstants.itemCount;
    const uint residentBodyCount = g_NwbPhysicsPushConstants.itemOffset;

    const uint manifoldSlot = g_NwbPhysicsPushConstants.slots0.x;
    const uint counterSlot = g_NwbPhysicsPushConstants.slots0.y;
    const uint shapeMatSlot = g_NwbPhysicsPushConstants.slots0.z;
    const uint bodySimSlot = g_NwbPhysicsPushConstants.slots0.w;
    const uint bodyStateSlot = g_NwbPhysicsPushConstants.slots1.x;
    const uint warmPrevSlot = g_NwbPhysicsPushConstants.slots1.y;
    const uint prepCountersSlot = g_NwbPhysicsPushConstants.slots1.z;
    const uint bodyMaskWakeSlot = g_NwbPhysicsPushConstants.slots1.w;
    const uint rawConstraintSlot = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.x);
    const uint rawMetaFeatSlot = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.y);
    const uint eventRingSlot = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.z);
    const uint rawAuxSlot = asuint(g_NwbPhysicsPushConstants.gravitySpeculative.w);

    const uint activeCount = min(g_NwbPhysicsUintBuffers[counterSlot][2u], maxPairs);

    bool emitConstraint = false;
    uint shapeA = 0u;
    uint shapeB = 0u;
    uint chosenColor = NWB_PHYSICS_OVERFLOW_COLOR_INDEX;
    uint manifoldSubKey = 0u;
    uint pointCount = 0u;
    uint slotA = NWB_PHYSICS_INVALID_INDEX;
    uint slotB = NWB_PHYSICS_INVALID_INDEX;
    uint matFA = 0u;
    uint matFB = 0u;
    float tanSpeedA = 0.0f;
    float tanSpeedB = 0.0f;
    bool dynA = false;
    bool dynB = false;

    if(tid < activeCount){
        const uint4 pairInfo = g_NwbPhysicsNarrowphaseManifoldBuffers[manifoldSlot][tid].pairInfo;
        shapeA = pairInfo.x;
        shapeB = pairInfo.y;
        manifoldSubKey = ((pairInfo.w & NWB_PHYSICS_MANIFOLD_FLAG_SECONDARY) != 0u) ? 1u : 0u;
        pointCount = min(pairInfo.z, NWB_PHYSICS_MAX_MANIFOLD_POINTS);
        if((pairInfo.w & NWB_PHYSICS_MANIFOLD_FLAG_CPU_FALLBACK) != 0u){
            const uint bodyIdA = asuint(g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeA].surfVelBodyId.w);
            const uint bodyIdB = asuint(g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeB].surfVelBodyId.w);
            const float4 fallbackN = g_NwbPhysicsNarrowphaseManifoldBuffers[manifoldSlot][tid].normalPad;
            nwbPhysicsEmitEvent(prepCountersSlot, eventRingSlot, maxEvents, NWB_PHYSICS_GPU_EVENT_CPU_FALLBACK, shapeA, shapeB, tid, float4(0.0f, 0.0f, 0.0f, 0.0f), fallbackN, uint4(bodyIdA, bodyIdB, 0u, 0u));
        }
        else if(pointCount > 0u){
            const float4 tanA = g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeA].tanFlagsThreshSlot;
            const float4 tanB = g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeB].tanFlagsThreshSlot;
            tanSpeedA = tanA.x;
            tanSpeedB = tanB.x;
            matFA = asuint(tanA.y);
            matFB = asuint(tanB.y);
            slotA = asuint(tanA.w);
            slotB = asuint(tanB.w);
            if(((matFA | matFB) & NWB_PHYSICS_MAT_FLAG_IS_SENSOR) != 0u){
                if(((matFA | matFB) & NWB_PHYSICS_MAT_FLAG_ENABLE_SENSOR_EVENTS) != 0u){
                    const uint bodyIdA = asuint(g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeA].surfVelBodyId.w);
                    const uint bodyIdB = asuint(g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeB].surfVelBodyId.w);
                    const float4 pt0 = g_NwbPhysicsNarrowphaseManifoldBuffers[manifoldSlot][tid].anchorAFeature[0];
                    const float4 norm0 = g_NwbPhysicsNarrowphaseManifoldBuffers[manifoldSlot][tid].normalPad;
                    nwbPhysicsEmitEvent(prepCountersSlot, eventRingSlot, maxEvents, NWB_PHYSICS_GPU_EVENT_SENSOR_OVERLAP, shapeA, shapeB, pointCount, pt0, norm0, uint4(bodyIdA, bodyIdB, slotA, slotB));
                }
            }
            else{
                const bool hasA = (slotA != NWB_PHYSICS_INVALID_INDEX && slotA < residentBodyCount);
                const bool hasB = (slotB != NWB_PHYSICS_INVALID_INDEX && slotB < residentBodyCount);
                if(hasA || hasB){
                    const uint flagsA = hasA ? asuint(g_NwbPhysicsBodyStateBuffers[bodyStateSlot][slotA].linearVelocityPad.w) : 0u;
                    const uint flagsB = hasB ? asuint(g_NwbPhysicsBodyStateBuffers[bodyStateSlot][slotB].linearVelocityPad.w) : 0u;
                    dynA = hasA && ((flagsA & NWB_PHYSICS_BODY_FLAG_DYNAMIC) != 0u);
                    dynB = hasB && ((flagsB & NWB_PHYSICS_BODY_FLAG_DYNAMIC) != 0u);
                    const bool sleepingA = hasA && ((flagsA & NWB_PHYSICS_BODY_FLAG_SLEEPING) != 0u);
                    const bool sleepingB = hasB && ((flagsB & NWB_PHYSICS_BODY_FLAG_SLEEPING) != 0u);
                    const bool cpuSleepingA = !hasA && ((matFA & NWB_PHYSICS_MAT_FLAG_CPU_SLEEPING) != 0u);
                    const bool cpuSleepingB = !hasB && ((matFB & NWB_PHYSICS_MAT_FLAG_CPU_SLEEPING) != 0u);
                    const bool anyAwakeTouching = (hasA && !sleepingA) || (hasB && !sleepingB);
                    if(cpuSleepingA && hasB && !sleepingB){
                        const uint bodyIdA = asuint(g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeA].surfVelBodyId.w);
                        const uint bodyIdB = asuint(g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeB].surfVelBodyId.w);
                        const float4 pt0 = g_NwbPhysicsNarrowphaseManifoldBuffers[manifoldSlot][tid].anchorAFeature[0];
                        const float4 norm0 = g_NwbPhysicsNarrowphaseManifoldBuffers[manifoldSlot][tid].normalPad;
                        nwbPhysicsEmitEvent(prepCountersSlot, eventRingSlot, maxEvents, NWB_PHYSICS_GPU_EVENT_BODY_WAKE, bodyIdA, bodyIdB, NWB_PHYSICS_EVENT_FLAG_CPU_SLEEP_WAKE, pt0, norm0, uint4(bodyIdA, bodyIdB, slotB, 0u));
                    }
                    if(cpuSleepingB && hasA && !sleepingA){
                        const uint bodyIdA = asuint(g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeA].surfVelBodyId.w);
                        const uint bodyIdB = asuint(g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeB].surfVelBodyId.w);
                        const float4 pt0 = g_NwbPhysicsNarrowphaseManifoldBuffers[manifoldSlot][tid].anchorAFeature[0];
                        const float4 norm0 = g_NwbPhysicsNarrowphaseManifoldBuffers[manifoldSlot][tid].normalPad;
                        nwbPhysicsEmitEvent(prepCountersSlot, eventRingSlot, maxEvents, NWB_PHYSICS_GPU_EVENT_BODY_WAKE, bodyIdB, bodyIdA, NWB_PHYSICS_EVENT_FLAG_CPU_SLEEP_WAKE, pt0, norm0, uint4(bodyIdB, bodyIdA, slotA, 0u));
                    }
                    if((dynA || dynB) && anyAwakeTouching){
                        bool markWake = false;
                        if(dynA && sleepingA && hasB && !sleepingB){
                            g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotA] = 1u;
                            markWake = true;
                        }
                        if(dynB && sleepingB && hasA && !sleepingA){
                            g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][residentBodyCount + slotB] = 1u;
                            markWake = true;
                        }
                        if(markWake)
                            g_NwbPhysicsUintBuffers[prepCountersSlot][35u] = 1u;

                        if(((matFA | matFB) & NWB_PHYSICS_MAT_FLAG_ENABLE_CONTACT_EVENTS) != 0u){
                            const uint bodyIdA = asuint(g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeA].surfVelBodyId.w);
                            const uint bodyIdB = asuint(g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeB].surfVelBodyId.w);
                            const float4 pt0 = g_NwbPhysicsNarrowphaseManifoldBuffers[manifoldSlot][tid].anchorAFeature[0];
                            const float4 norm0 = g_NwbPhysicsNarrowphaseManifoldBuffers[manifoldSlot][tid].normalPad;
                            nwbPhysicsEmitEvent(prepCountersSlot, eventRingSlot, maxEvents, NWB_PHYSICS_GPU_EVENT_CONTACT_ACTIVE, shapeA, shapeB, pointCount, float4(pt0.xyz, 0.0f), norm0, uint4(bodyIdA, bodyIdB, hasA ? slotA : NWB_PHYSICS_INVALID_INDEX, hasB ? slotB : NWB_PHYSICS_INVALID_INDEX));
                        }

                        const uint kParallelColorMask = (1u << NWB_PHYSICS_OVERFLOW_COLOR_INDEX) - 1u;
                        const uint colorRot = tid & 3u;
                        if(dynA && dynB && slotA != slotB){
                            const uint firstSlot = min(slotA, slotB);
                            const uint secondSlot = max(slotA, slotB);
                            uint triedMask = 0u;
                            [loop] for(uint attempt = 0u; attempt < NWB_PHYSICS_OVERFLOW_COLOR_INDEX; ++attempt){
                                const uint candMask = (~(g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][firstSlot] | g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][secondSlot] | triedMask)) & kParallelColorMask;
                                if(candMask == 0u)
                                    break;
                                const uint rotMask = ((candMask >> colorRot) | (candMask << (NWB_PHYSICS_OVERFLOW_COLOR_INDEX - colorRot))) & kParallelColorMask;
                                const uint c = (firstbitlow(rotMask) + colorRot) % NWB_PHYSICS_OVERFLOW_COLOR_INDEX;
                                const uint bit = 1u << c;
                                triedMask |= bit;
                                uint prevFirst = 0u;
                                InterlockedOr(g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][firstSlot], bit, prevFirst);
                                if((prevFirst & bit) != 0u)
                                    continue;
                                uint prevSecond = 0u;
                                InterlockedOr(g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][secondSlot], bit, prevSecond);
                                if((prevSecond & bit) == 0u){
                                    chosenColor = c;
                                    break;
                                }
                                uint unusedPrev = 0u;
                                InterlockedAnd(g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][firstSlot], ~bit, unusedPrev);
                            }
                        }
                        else{
                            const uint singleSlot = dynA ? slotA : slotB;
                            uint knownUsed = g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][singleSlot];
                            [loop] for(uint attempt = 0u; attempt < NWB_PHYSICS_OVERFLOW_COLOR_INDEX; ++attempt){
                                const uint candMask = (~knownUsed) & kParallelColorMask;
                                if(candMask == 0u)
                                    break;
                                const uint rotMask = ((candMask >> colorRot) | (candMask << (NWB_PHYSICS_OVERFLOW_COLOR_INDEX - colorRot))) & kParallelColorMask;
                                const uint c = (firstbitlow(rotMask) + colorRot) % NWB_PHYSICS_OVERFLOW_COLOR_INDEX;
                                const uint bit = 1u << c;
                                uint prevS = 0u;
                                InterlockedOr(g_NwbPhysicsUintBuffers[bodyMaskWakeSlot][singleSlot], bit, prevS);
                                if((prevS & bit) == 0u){
                                    chosenColor = c;
                                    break;
                                }
                                knownUsed = prevS | bit;
                            }
                        }
                        emitConstraint = true;
                    }
                }
            }
        }
    }

    if(localTid == 0u){
        s_GroupRawCount = 0u;
        s_GroupRawBase = 0u;
    }
    if(localTid < NWB_PHYSICS_GRAPH_COLOR_COUNT){
        s_ColorCounts[localTid] = 0u;
        s_ColorBases[localTid] = 0u;
    }
    GroupMemoryBarrierWithGroupSync();

    const uint waveRawCount = WaveActiveCountBits(emitConstraint);
    const uint waveRawPrefix = WavePrefixCountBits(emitConstraint);
    uint waveRawBase = 0u;
    if(waveRawCount > 0u && WaveIsFirstLane())
        InterlockedAdd(s_GroupRawCount, waveRawCount, waveRawBase);
    waveRawBase = WaveReadLaneFirst(waveRawBase);
    const uint localRawOff = waveRawBase + waveRawPrefix;
    uint localColorOff = 0u;
    if(emitConstraint)
        InterlockedAdd(s_ColorCounts[chosenColor], 1u, localColorOff);
    GroupMemoryBarrierWithGroupSync();

    if(s_GroupRawCount == 0u)
        return;

    if(localTid == 0u)
        InterlockedAdd(g_NwbPhysicsUintBuffers[prepCountersSlot][0u], s_GroupRawCount, s_GroupRawBase);
    GroupMemoryBarrierWithGroupSync();

    const uint rawIdx = s_GroupRawBase + localRawOff;
    const bool keepWrite = emitConstraint && (rawIdx < maxPairs);
    if(emitConstraint && rawIdx >= maxPairs)
        InterlockedAdd(g_NwbPhysicsUintBuffers[prepCountersSlot][4u], 1u);

    if(s_GroupRawBase + s_GroupRawCount > maxPairs){
        if(localTid < NWB_PHYSICS_GRAPH_COLOR_COUNT)
            s_ColorCounts[localTid] = 0u;
        GroupMemoryBarrierWithGroupSync();
        if(keepWrite)
            InterlockedAdd(s_ColorCounts[chosenColor], 1u, localColorOff);
        GroupMemoryBarrierWithGroupSync();
    }

    if(localTid < NWB_PHYSICS_GRAPH_COLOR_COUNT && s_ColorCounts[localTid] > 0u)
        InterlockedAdd(g_NwbPhysicsUintBuffers[prepCountersSlot][8u + localTid], s_ColorCounts[localTid], s_ColorBases[localTid]);
    GroupMemoryBarrierWithGroupSync();

    if(keepWrite){
        const uint colorLocalIdx = s_ColorBases[chosenColor] + localColorOff;
        const NwbPhysicsGpuNarrowphaseManifold gm = g_NwbPhysicsNarrowphaseManifoldBuffers[manifoldSlot][tid];
        const float4 fricA = g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeA].fricRestStatRoll;
        const float4 fricB = g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeB].fricRestStatRoll;
        const bool hasA = (slotA != NWB_PHYSICS_INVALID_INDEX && slotA < residentBodyCount);
        const bool hasB = (slotB != NWB_PHYSICS_INVALID_INDEX && slotB < residentBodyCount);

        float3 vA;
        float3 wA;
        uint flagsA;
        nwbPhysicsLoadBodyVelocity(bodyStateSlot, hasA ? slotA : NWB_PHYSICS_INVALID_INDEX, vA, wA, flagsA);

        float3 vB;
        float3 wB;
        uint flagsB;
        nwbPhysicsLoadBodyVelocity(bodyStateSlot, hasB ? slotB : NWB_PHYSICS_INVALID_INDEX, vB, wB, flagsB);

        const float h = g_NwbPhysicsPushConstants.deltaTime;
        const float contactDampingRatio = g_NwbPhysicsPushConstants.invDeltaTime;
        const float contactHertz = g_NwbPhysicsPushConstants.maxLinearVelocity;

        const uint fricMode = nwbPhysicsResolveCombineMode(matFA & 7u, matFB & 7u, 4u);
        const uint restMode = nwbPhysicsResolveCombineMode((matFA >> 3u) & 7u, (matFB >> 3u) & 7u, 3u);
        const float friction = nwbPhysicsCombineMaterialVal(max(fricA.x, 0.0f), max(fricB.x, 0.0f), fricMode);
        const float restitution = max(nwbPhysicsCombineMaterialVal(fricA.y, fricB.y, restMode), 0.0f);
        if(restitution > 0.0f){
            const uint restBit = 1u << chosenColor;
            if((g_NwbPhysicsUintBuffers[prepCountersSlot][34u] & restBit) == 0u){
                uint unusedRest = 0u;
                InterlockedOr(g_NwbPhysicsUintBuffers[prepCountersSlot][34u], restBit, unusedRest);
            }
        }
        const float rollingResistance = max(fricA.w, fricB.w);
        const float tangentSpeed = tanSpeedA + tanSpeedB;
        const float auxStatFric = max(nwbPhysicsCombineMaterialVal(max(fricA.z, 0.0f), max(fricB.z, 0.0f), fricMode), friction);

        float invMassA = 0.0f;
        float4 invIA0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float4 invIA1 = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float3 originToComA = float3(0.0f, 0.0f, 0.0f);
        float4 rotA = float4(0.0f, 0.0f, 0.0f, 1.0f);
        if(hasA){
            const NwbPhysicsGpuBodySim sA = g_NwbPhysicsBodySimBuffers[bodySimSlot][slotA];
            rotA = sA.rotation;
            originToComA = -nwbPhysicsQuatRotate(sA.localCenterMinExtent.xyz, rotA);
            if(dynA){
                invMassA = ((flagsA & 0x07u) != 0x07u) ? sA.positionInvMass.w : 0.0f;
                float4 maskedI0;
                float2 maskedI1;
                nwbPhysicsMaskInvInertia(sA.invInertiaWorld0, sA.invInertiaWorld1.xy, flagsA, maskedI0, maskedI1);
                invIA0 = maskedI0;
                invIA1 = float4(maskedI1.x, maskedI1.y, 0.0f, 0.0f);
            }
        }

        float invMassB = 0.0f;
        float4 invIB0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float4 invIB1 = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float3 originToComB = float3(0.0f, 0.0f, 0.0f);
        float4 rotB = float4(0.0f, 0.0f, 0.0f, 1.0f);
        if(hasB){
            const NwbPhysicsGpuBodySim sB = g_NwbPhysicsBodySimBuffers[bodySimSlot][slotB];
            rotB = sB.rotation;
            originToComB = -nwbPhysicsQuatRotate(sB.localCenterMinExtent.xyz, rotB);
            if(dynB){
                invMassB = ((flagsB & 0x07u) != 0x07u) ? sB.positionInvMass.w : 0.0f;
                float4 maskedI0;
                float2 maskedI1;
                nwbPhysicsMaskInvInertia(sB.invInertiaWorld0, sB.invInertiaWorld1.xy, flagsB, maskedI0, maskedI1);
                invIB0 = maskedI0;
                invIB1 = float4(maskedI1.x, maskedI1.y, 0.0f, 0.0f);
            }
        }

        float effHertz = contactHertz;
        if(!dynA || !dynB || invMassA <= 0.0f || invMassB <= 0.0f){
            effHertz = 2.0f * contactHertz;
        }
        else if(enableSoftening && contactHertz > 0.0f && h > 0.0f){
            const float ratio = min(invMassA, invMassB) / max(invMassA, invMassB);
            effHertz = contactHertz * (0.5f + 0.5f * sqrt(ratio));
        }
        float biasRate = 0.0f;
        float massScale = 0.0f;
        float impulseScale = 0.0f;
        nwbPhysicsResMakeSoftness(effHertz, contactDampingRatio, h, biasRate, massScale, impulseScale);

        const float3 n = nwbPhysicsSafeNormal(gm.normalPad.xyz, float3(0.0f, 1.0f, 0.0f));
        float3 t1;
        float3 t2;
        nwbPhysicsComputeTangentBasis(n, t1, t2);

        float auxScale1 = 1.0f;
        float auxScale2 = 1.0f;
        float tanVel1 = tangentSpeed;
        float tanVel2 = 0.0f;
        if(((matFA | matFB) & (NWB_PHYSICS_MAT_FLAG_HAS_ANISO_FRICTION | NWB_PHYSICS_MAT_FLAG_HAS_SURFACE_VELOCITY)) != 0u){
            nwbPhysicsResolveContactFrictionBasisAndSurfaceVel(
                g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeA],
                g_NwbPhysicsShapeMaterialBuffers[shapeMatSlot][shapeB],
                matFA,
                matFB,
                rotA,
                rotB,
                fricMode,
                n,
                tangentSpeed,
                t1,
                t2,
                auxScale1,
                auxScale2,
                tanVel1,
                tanVel2
            );
        }

        uint auxFlags = 0u;
        float4 auxRollM0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float2 auxRollM1 = float2(0.0f, 0.0f);
        if(rollingResistance > 0.0f && rawAuxSlot != NWB_PHYSICS_INVALID_INDEX){
            const float4 sumI0 = (dynA ? invIA0 : float4(0.0f, 0.0f, 0.0f, 0.0f)) + (dynB ? invIB0 : float4(0.0f, 0.0f, 0.0f, 0.0f));
            const float2 sumI1 = (dynA ? invIA1.xy : float2(0.0f, 0.0f)) + (dynB ? invIB1.xy : float2(0.0f, 0.0f));
            nwbPhysicsInvertSymmetric3(sumI0, sumI1, auxRollM0, auxRollM1);
            auxFlags |= NWB_PHYSICS_CONTACT_AUX_HAS_ROLLING;
        }
        const bool hasAniso = ((matFA | matFB) & NWB_PHYSICS_MAT_FLAG_HAS_ANISO_FRICTION) != 0u;
        if((hasAniso || auxStatFric > friction + 1.0e-6f) && rawAuxSlot != NWB_PHYSICS_INVALID_INDEX)
            auxFlags |= NWB_PHYSICS_CONTACT_AUX_HAS_FRICTION_EXT;

        uint featArr[4] = { 0u, 0u, 0u, 0u };
        [loop] for(uint i = 0u; i < pointCount; ++i)
            featArr[i] = asuint(gm.anchorAFeature[i].w);

        float4 cachedNorm = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float2 cachedFric = float2(0.0f, 0.0f);
        float cachedTwist = 0.0f;
        float3 cachedRoll = float3(0.0f, 0.0f, 0.0f);
        const uint prevWarmGen = g_NwbPhysicsUintBuffers[prepCountersSlot][32u];
        if(enableWarmStarting && warmMask > 0u && warmPrevSlot != NWB_PHYSICS_INVALID_INDEX && prevWarmGen != 0u){
            const uint baseSlot = nwbPhysicsResHashShapePair(shapeA, shapeB, manifoldSubKey, warmMask);
            [loop] for(uint p = 0u; p < NWB_PHYSICS_GPU_WARM_CACHE_MAX_PROBE; ++p){
                const uint slot = (baseSlot + p) & warmMask;
                const uint4 km = g_NwbPhysicsWarmCacheBuffers[warmPrevSlot][slot].keyMeta;
                if((km.w >> 5u) != prevWarmGen)
                    break;
                if(((km.x == shapeA && km.y == shapeB) || (km.x == shapeB && km.y == shapeA)) && ((km.w >> 1u) & 1u) == manifoldSubKey){
                    const NwbPhysicsGpuWarmCacheEntry ce = g_NwbPhysicsWarmCacheBuffers[warmPrevSlot][slot];
                    const uint cCount = min((km.w >> 2u) & 7u, NWB_PHYSICS_MAX_MANIFOLD_POINTS);
                    [loop] for(uint i = 0u; i < pointCount; ++i){
                        [loop] for(uint j = 0u; j < cCount; ++j){
                            if(featArr[i] == ce.featureIds[j]){
                                cachedNorm[i] = ce.normalImpulses[j];
                                break;
                            }
                        }
                    }
                    const float signFlip = (km.x == shapeA) ? 1.0f : -1.0f;
                    cachedFric = ce.fricRoll.xy * signFlip;
                    cachedTwist = asfloat(km.z) * signFlip;
                    const uint rollXYPacked = asuint(ce.fricRoll.z);
                    cachedRoll = float3(f16tof32(rollXYPacked & 0xffffu), f16tof32(rollXYPacked >> 16u), ce.fricRoll.w) * signFlip;
                    break;
                }
            }
        }

        const float baseLinearKN = nwbPhysicsLinearInvMassDot(n, n, invMassA, flagsA) + nwbPhysicsLinearInvMassDot(n, n, invMassB, flagsB);
        float4 normMassArr = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float3 sumCenterA = float3(0.0f, 0.0f, 0.0f);
        float3 sumCenterB = float3(0.0f, 0.0f, 0.0f);
        float totalWeight = 0.0f;

        NwbPhysicsGpuContactConstraint gc = (NwbPhysicsGpuContactConstraint)0;
        [loop] for(uint i = 0u; i < NWB_PHYSICS_MAX_MANIFOLD_POINTS; ++i){
            gc.points[i].rABaseSep = float4(0.0f, 0.0f, 0.0f, 0.0f);
            gc.points[i].rBRelVel = float4(0.0f, 0.0f, 0.0f, 0.0f);
        }

        [loop] for(uint i = 0u; i < pointCount; ++i){
            const float3 rA = originToComA + gm.anchorAFeature[i].xyz;
            const float3 rB = originToComB + gm.anchorBSeparation[i].xyz;
            const float3 rnA = cross(rA, n);
            const float3 rnB = cross(rB, n);
            float kN = baseLinearKN;
            if(hasA)
                kN += dot(rnA, nwbPhysicsMulSymmetric3(invIA0, invIA1, rnA));
            if(hasB)
                kN += dot(rnB, nwbPhysicsMulSymmetric3(invIB0, invIB1, rnB));
            normMassArr[i] = (kN > 1.0e-12f) ? (1.0f / kN) : 0.0f;

            const float3 velA = hasA ? (vA + cross(wA, rA)) : float3(0.0f, 0.0f, 0.0f);
            const float3 velB = hasB ? (vB + cross(wB, rB)) : float3(0.0f, 0.0f, 0.0f);
            const float relVel = dot(velB - velA, n);
            gc.points[i].rABaseSep = float4(rA, gm.anchorBSeparation[i].w);
            gc.points[i].rBRelVel = float4(rB, relVel);

            const float wPt = max(cachedNorm[i], 1.0e-3f);
            sumCenterA += rA * wPt;
            sumCenterB += rB * wPt;
            totalWeight += wPt;
        }

        float3 centerA = float3(0.0f, 0.0f, 0.0f);
        float3 centerB = float3(0.0f, 0.0f, 0.0f);
        float maxLeverArm = 0.0f;
        if(pointCount == 1u){
            centerA = gc.points[0].rABaseSep.xyz;
            centerB = gc.points[0].rBRelVel.xyz;
        }
        else{
            if(totalWeight > 0.0f){
                centerA = sumCenterA / totalWeight;
                centerB = sumCenterB / totalWeight;
            }
            float maxLeverSq = 0.0f;
            [loop] for(uint i = 0u; i < pointCount; ++i){
                const float3 dA = gc.points[i].rABaseSep.xyz - centerA;
                maxLeverSq = max(maxLeverSq, dot(dA, dA));
            }
            maxLeverArm = sqrt(maxLeverSq);
        }

        const float3 rt1A = cross(centerA, t1);
        const float3 rt1B = cross(centerB, t1);
        const float3 rt2A = cross(centerA, t2);
        const float3 rt2B = cross(centerB, t2);
        const float3 irt1A = hasA ? nwbPhysicsMulSymmetric3(invIA0, invIA1, rt1A) : float3(0.0f, 0.0f, 0.0f);
        const float3 irt2A = hasA ? nwbPhysicsMulSymmetric3(invIA0, invIA1, rt2A) : float3(0.0f, 0.0f, 0.0f);
        const float3 irt1B = hasB ? nwbPhysicsMulSymmetric3(invIB0, invIB1, rt1B) : float3(0.0f, 0.0f, 0.0f);
        const float3 irt2B = hasB ? nwbPhysicsMulSymmetric3(invIB0, invIB1, rt2B) : float3(0.0f, 0.0f, 0.0f);

        const float lin00 = nwbPhysicsLinearInvMassDot(t1, t1, invMassA, flagsA) + nwbPhysicsLinearInvMassDot(t1, t1, invMassB, flagsB);
        const float lin01 = nwbPhysicsLinearInvMassDot(t1, t2, invMassA, flagsA) + nwbPhysicsLinearInvMassDot(t1, t2, invMassB, flagsB);
        const float lin11 = nwbPhysicsLinearInvMassDot(t2, t2, invMassA, flagsA) + nwbPhysicsLinearInvMassDot(t2, t2, invMassB, flagsB);
        const float k00 = lin00 + dot(rt1A, irt1A) + dot(rt1B, irt1B);
        const float k01 = lin01 + dot(rt1A, irt2A) + dot(rt1B, irt2B);
        const float k11 = lin11 + dot(rt2A, irt2A) + dot(rt2B, irt2B);
        float tan00 = 0.0f;
        float tan01 = 0.0f;
        float tan11 = 0.0f;
        nwbPhysicsInvertSymmetric2(k00, k01, k11, 1.0e-18f, tan00, tan01, tan11);

        float twistMassVal = 0.0f;
        if(maxLeverArm > 0.0f){
            float kTwist = 0.0f;
            if(hasA)
                kTwist += dot(n, nwbPhysicsMulSymmetric3(invIA0, invIA1, n));
            if(hasB)
                kTwist += dot(n, nwbPhysicsMulSymmetric3(invIB0, invIB1, n));
            if(kTwist > 1.0e-12f)
                twistMassVal = 1.0f / kTwist;
        }
        const float clampedWarmTwist = (twistMassVal > 0.0f && maxLeverArm > 0.0f && friction > 0.0f) ? cachedTwist : 0.0f;

        uint auxIndexMeta = NWB_PHYSICS_INVALID_INDEX;
        if(auxFlags != 0u && rawAuxSlot != NWB_PHYSICS_INVALID_INDEX){
            auxIndexMeta = (rawIdx & NWB_PHYSICS_CONTACT_AUX_INDEX_MASK) | auxFlags;
            const uint auxBase = rawIdx * NWB_PHYSICS_CONTACT_AUX_STRIDE_FLOAT4;
            g_NwbPhysicsFloat4Buffers[rawAuxSlot][auxBase + 0u] = auxRollM0;
            g_NwbPhysicsFloat4Buffers[rawAuxSlot][auxBase + 1u] = float4(auxRollM1.x, auxRollM1.y, 0.0f, 0.0f);
            g_NwbPhysicsFloat4Buffers[rawAuxSlot][auxBase + 2u] = float4(auxStatFric, auxScale1, auxScale2, -1.0f);
            g_NwbPhysicsFloat4Buffers[rawAuxSlot][auxBase + 3u] = float4(1.0f, 1.0f, 1.0f, 1.0f);
        }
        gc.indicesCountFlags = uint4(hasA ? slotA : NWB_PHYSICS_INVALID_INDEX, hasB ? slotB : NWB_PHYSICS_INVALID_INDEX, pointCount, auxIndexMeta);
        gc.normalFriction = float4(n, friction);
        gc.tangent1Restitution = float4(t1, restitution);
        gc.centerATwistMass = float4(centerA, twistMassVal);
        gc.centerBTwistImpulse = float4(centerB, clampedWarmTwist);
        gc.softnessTangent00 = float4(biasRate, massScale, impulseScale, tan00);
        gc.tangentMassFriction = float4(tan01, tan11, cachedFric.x, cachedFric.y);
        gc.tangentVelRollMaxLever = float4(tanVel1, rollingResistance, maxLeverArm, tanVel2);
        gc.rollingImpulsePad = (rollingResistance > 0.0f) ? float4(cachedRoll, 0.0f) : float4(0.0f, 0.0f, 0.0f, 0.0f);
        gc.normalImpulses = cachedNorm;
        gc.normalMasses = normMassArr;

        g_NwbPhysicsContactConstraintBuffers[rawConstraintSlot][rawIdx] = gc;
        g_NwbPhysicsFloat4Buffers[rawMetaFeatSlot][rawIdx * 2u + 0u] = asfloat(uint4(chosenColor | ((pointCount & 7u) << 28u) | (manifoldSubKey << 31u), colorLocalIdx, shapeA, shapeB));
        g_NwbPhysicsFloat4Buffers[rawMetaFeatSlot][rawIdx * 2u + 1u] = asfloat(uint4(featArr[0], featArr[1], featArr[2], featArr[3]));
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

