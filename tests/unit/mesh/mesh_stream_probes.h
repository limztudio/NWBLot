// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <tests/common/memory_sdk.h>

#include <impl/assets_mesh/asset.adhd.h>
#include <impl/assets_mesh/cook/mesh.adhd.h>
#include <impl/assets_mesh/solid_topology.adhd.h>
#include <impl/assets_mesh/meshlet/triangle_indices.adhd.h>

#include <core/alloc/global.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 VerifyMeshCookAllocationUnwindPropagates()noexcept{
    const Array<Float3U, 4u> positions{
        Float3U{ 0.0f, 0.0f, 0.0f },
        Float3U{ 1.0f, 0.0f, 0.0f },
        Float3U{ 0.0f, 1.0f, 0.0f },
        Float3U{ 0.0f, 0.0f, 1.0f },
    };
    const Array<u32, 12u> indices{ 0u, 2u, 1u, 0u, 1u, 3u, 0u, 3u, 2u, 1u, 2u, 3u };
    const Span<const Float3U> posSpan(positions.data(), positions.size());
    const Span<const u32> idxSpan(indices.data(), indices.size());

    b8 solidThrew = false;
    {
        Tests::NthFailArena failArena(Name("tests/mesh/nth_fail"), Name("tests/mesh/nth_fail_backing"), true);
        failArena.arm(1u);
        try{
            Vector<u32, ArenaBase> words(failArena);
            if(Impl::BuildSolidTriangleWordsInto(posSpan, idxSpan, words))
                return false;
        }
        catch(const AllocationException&){
            solidThrew = true;
        }
        catch(...){
            return false;
        }
    }

    b8 indicesThrew = false;
    {
        Tests::NthFailArena failArena(Name("tests/mesh/nth_fail"), Name("tests/mesh/nth_fail_backing"), true);
        failArena.arm(1u);
        try{
            const auto decoded = Impl::BuildMeshletTriangleIndices(
                failArena,
                Span<const Impl::MeshletDesc>{},
                Span<const Impl::MeshletLocalVertexRef>{},
                Span<const u8>{},
                Span<const u8>{ reinterpret_cast<const u8*>(indices.data()), indices.size() },
                positions.size()
            );
            if(decoded.has_value())
                return false;
        }
        catch(const AllocationException&){
            indicesThrew = true;
        }
        catch(...){
            return false;
        }
    }

    b8 meshletsThrew = false;
    {
        Tests::NthFailArena failArena(Name("tests/mesh/nth_fail"), Name("tests/mesh/nth_fail_backing"), true);
        ::Path<::ArenaBase> meshPath(failArena);
        Vector<Impl::UnpackedMeshletDesc, ArenaBase> outMeshlets(failArena);
        Vector<Impl::MeshletBounds, ArenaBase> outBounds(failArena);
        Vector<Impl::MeshletPositionStreamRef, ArenaBase> outPosRefs(failArena);
        Vector<Impl::MeshletAttributeStreamRef, ArenaBase> outAttrRefs(failArena);
        Vector<Impl::MeshletLocalVertexRef, ArenaBase> outLocalRefs(failArena);
        Vector<u8, ArenaBase> outPrimIndices(failArena);
        const Array<Impl::MeshVertexRef, 3u> refs{
            Impl::MeshVertexRef{ 0u, 0u, 0u, 0u, 0u },
            Impl::MeshVertexRef{ 1u, 1u, 1u, 1u, 1u },
            Impl::MeshVertexRef{ 2u, 2u, 2u, 2u, 2u },
        };
        failArena.arm(1u);
        try{
            if(Impl::BuildCookMeshlets(
                meshPath,
                Span<const u32>(indices.data(), 3u),
                false,
                1u,
                Span<const Float3U>(positions.data(), 3u),
                Span<const Half4U>{},
                Span<const Half4U>{},
                Span<const Float2U>{},
                Span<const Half4U>{},
                Span<const Impl::MeshVertexRef>(refs.data(), refs.size()),
                outMeshlets,
                outBounds,
                outPosRefs,
                outAttrRefs,
                outLocalRefs,
                outPrimIndices
            ))
                return false;
        }
        catch(const AllocationException&){
            meshletsThrew = true;
        }
        catch(...){
            return false;
        }
    }

    static_assert(!noexcept(Impl::BuildCookMeshlets(
        DeclVal<const ::Path<::ArenaBase>&>(),
        DeclVal<Span<const u32>>(),
        DeclVal<b8>(),
        DeclVal<u32>(),
        DeclVal<Span<const Float3U>>(),
        DeclVal<Span<const Half4U>>(),
        DeclVal<Span<const Half4U>>(),
        DeclVal<Span<const Float2U>>(),
        DeclVal<Span<const Half4U>>(),
        DeclVal<Span<const Impl::MeshVertexRef>>(),
        DeclVal<Vector<Impl::UnpackedMeshletDesc, ::ArenaBase>&>(),
        DeclVal<Vector<Impl::MeshletBounds, ::ArenaBase>&>(),
        DeclVal<Vector<Impl::MeshletPositionStreamRef, ::ArenaBase>&>(),
        DeclVal<Vector<Impl::MeshletAttributeStreamRef, ::ArenaBase>&>(),
        DeclVal<Vector<Impl::MeshletLocalVertexRef, ::ArenaBase>&>(),
        DeclVal<Vector<u8, ::ArenaBase>&>()
    )));

    return solidThrew && indicesThrew && meshletsThrew;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

