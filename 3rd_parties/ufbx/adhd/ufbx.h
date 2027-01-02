// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>

#include <global/arena_base.h>
#include <global/basic_string.h>
#include <global/optional.h>
#include <global/span.h>
#include <global/string_view.h>
#include <global/type_properties.h>

#include <ufbx.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::Ufbx{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline AStringView Text(const ufbx_string value)noexcept{
    return value.data ? AStringView(value.data, value.length) : AStringView{};
}

[[nodiscard]] inline Optional<u32> MaterialId(const ufbx_material_list& materials, const usize index)noexcept{
    if(index >= materials.count || !materials[index])
        return {};
    return materials[index]->typed_id;
}

struct Node{
    const ufbx_node* ptr = nullptr;
    [[nodiscard]] constexpr b8 valid()const noexcept{ return ptr != nullptr; }
    [[nodiscard]] usize identity()const noexcept{ return reinterpret_cast<usize>(ptr); }
    [[nodiscard]] u32 elementId()const noexcept{ return ptr ? ptr->element_id : 0u; }
    [[nodiscard]] u32 typedId()const noexcept{ return ptr ? ptr->typed_id : 0u; }
    [[nodiscard]] AStringView name()const noexcept{ return ptr ? Text(ptr->name) : AStringView{}; }
    [[nodiscard]] Node parent()const noexcept{ return {ptr ? ptr->parent : nullptr}; }
    [[nodiscard]] Optional<u32> materialId(const usize index)const noexcept{ return MaterialId(ptr->materials, index); }
    [[nodiscard]] b8 visible()const noexcept{ return ptr && ptr->visible; }
    [[nodiscard]] const ufbx_matrix& geometryToWorld()const noexcept{ return ptr->geometry_to_world; }
    [[nodiscard]] const ufbx_transform& localTransform()const noexcept{ return ptr->local_transform; }
};

struct BlendShape{
    const ufbx_blend_shape* ptr = nullptr;
    [[nodiscard]] constexpr b8 valid()const noexcept{ return ptr != nullptr; }
    [[nodiscard]] AStringView name()const noexcept{ return ptr ? Text(ptr->name) : AStringView{}; }
    [[nodiscard]] usize offsetCount()const noexcept{ return ptr ? ptr->offset_vertices.count : 0u; }
    [[nodiscard]] u32 offsetVertex(const usize index)const noexcept{ return ptr->offset_vertices[index]; }
    [[nodiscard]] usize positionOffsetCount()const noexcept{ return ptr ? ptr->position_offsets.count : 0u; }
    [[nodiscard]] ufbx_vec3 positionOffset(const usize index)const noexcept{ return ptr->position_offsets[index]; }
    [[nodiscard]] usize normalOffsetCount()const noexcept{ return ptr ? ptr->normal_offsets.count : 0u; }
    [[nodiscard]] ufbx_vec3 normalOffset(const usize index)const noexcept{ return ptr->normal_offsets[index]; }
};

struct BlendChannel{
    const ufbx_blend_channel* ptr = nullptr;
    [[nodiscard]] constexpr b8 valid()const noexcept{ return ptr != nullptr; }
    [[nodiscard]] u32 elementId()const noexcept{ return ptr ? ptr->element_id : 0u; }
    [[nodiscard]] u32 typedId()const noexcept{ return ptr ? ptr->typed_id : 0u; }
    [[nodiscard]] AStringView name()const noexcept{ return ptr ? Text(ptr->name) : AStringView{}; }
    [[nodiscard]] f64 weight()const noexcept{ return ptr ? static_cast<f64>(ptr->weight) : 0.0; }
    [[nodiscard]] BlendShape targetShape()const noexcept{ return {ptr ? ptr->target_shape : nullptr}; }
};

struct BlendDeformer{
    const ufbx_blend_deformer* ptr = nullptr;
    [[nodiscard]] constexpr b8 valid()const noexcept{ return ptr != nullptr; }
    [[nodiscard]] AStringView name()const noexcept{ return ptr ? Text(ptr->name) : AStringView{}; }
    [[nodiscard]] usize channelCount()const noexcept{ return ptr ? ptr->channels.count : 0u; }
    [[nodiscard]] BlendChannel channel(const usize index)const noexcept{ return {ptr->channels[index]}; }
};

struct AnimStack{
    const ufbx_anim_stack* ptr = nullptr;
    [[nodiscard]] constexpr b8 valid()const noexcept{ return ptr != nullptr; }
    [[nodiscard]] AStringView name()const noexcept{ return ptr ? Text(ptr->name) : AStringView{}; }
    [[nodiscard]] f64 timeBegin()const noexcept{ return ptr ? ptr->time_begin : 0.0; }
    [[nodiscard]] f64 timeEnd()const noexcept{ return ptr ? ptr->time_end : 0.0; }
};

struct BakedNode{
    const ufbx_baked_node* ptr = nullptr;
    [[nodiscard]] constexpr b8 valid()const noexcept{ return ptr != nullptr; }
    [[nodiscard]] u32 typedId()const noexcept{ return ptr ? ptr->typed_id : 0u; }
    [[nodiscard]] u32 elementId()const noexcept{ return ptr ? ptr->element_id : 0u; }
    [[nodiscard]] b8 constantTranslation()const noexcept{ return ptr && ptr->constant_translation; }
    [[nodiscard]] b8 constantRotation()const noexcept{ return ptr && ptr->constant_rotation; }
    [[nodiscard]] b8 constantScale()const noexcept{ return ptr && ptr->constant_scale; }
    [[nodiscard]] usize translationKeyCount()const noexcept{ return ptr ? ptr->translation_keys.count : 0u; }
    [[nodiscard]] ufbx_baked_vec3 translationKey(const usize index)const noexcept{ return ptr->translation_keys[index]; }
    [[nodiscard]] usize rotationKeyCount()const noexcept{ return ptr ? ptr->rotation_keys.count : 0u; }
    [[nodiscard]] ufbx_baked_quat rotationKey(const usize index)const noexcept{ return ptr->rotation_keys[index]; }
    [[nodiscard]] usize scaleKeyCount()const noexcept{ return ptr ? ptr->scale_keys.count : 0u; }
    [[nodiscard]] ufbx_baked_vec3 scaleKey(const usize index)const noexcept{ return ptr->scale_keys[index]; }
};

struct BakedProp{
    const ufbx_baked_prop* ptr = nullptr;
    [[nodiscard]] constexpr b8 valid()const noexcept{ return ptr != nullptr; }
    [[nodiscard]] AStringView name()const noexcept{ return ptr ? Text(ptr->name) : AStringView{}; }
    [[nodiscard]] b8 constantValue()const noexcept{ return ptr && ptr->constant_value; }
    [[nodiscard]] usize keyCount()const noexcept{ return ptr ? ptr->keys.count : 0u; }
    [[nodiscard]] ufbx_baked_vec3 key(const usize index)const noexcept{ return ptr->keys[index]; }
};

struct BakedElement{
    const ufbx_baked_element* ptr = nullptr;
    [[nodiscard]] constexpr b8 valid()const noexcept{ return ptr != nullptr; }
    [[nodiscard]] u32 elementId()const noexcept{ return ptr ? ptr->element_id : 0u; }
    [[nodiscard]] usize propCount()const noexcept{ return ptr ? ptr->props.count : 0u; }
    [[nodiscard]] BakedProp prop(const usize index)const noexcept{ return {&ptr->props[index]}; }
};

struct Cluster{
    const ufbx_skin_cluster* ptr = nullptr;
    [[nodiscard]] constexpr b8 valid()const noexcept{ return ptr != nullptr; }
    [[nodiscard]] Node bone()const noexcept{ return {ptr->bone_node}; }
    [[nodiscard]] const ufbx_matrix& geometryToBone()const noexcept{ return ptr->geometry_to_bone; }
};

struct Skin{
    const ufbx_skin_deformer* ptr = nullptr;
    [[nodiscard]] constexpr b8 valid()const noexcept{ return ptr != nullptr; }
    [[nodiscard]] usize clusterCount()const noexcept{ return ptr->clusters.count; }
    [[nodiscard]] usize vertexCount()const noexcept{ return ptr->vertices.count; }
    [[nodiscard]] usize weightCount()const noexcept{ return ptr->weights.count; }
    [[nodiscard]] Cluster cluster(const usize index)const noexcept{ return {ptr->clusters[index]}; }
    [[nodiscard]] ufbx_skin_vertex vertex(const usize index)const noexcept{ return ptr->vertices[index]; }
    [[nodiscard]] ufbx_skin_weight weight(const usize index)const noexcept{ return ptr->weights[index]; }
};

struct Mesh{
    const ufbx_mesh* ptr = nullptr;
    [[nodiscard]] constexpr b8 valid()const noexcept{ return ptr != nullptr; }
    [[nodiscard]] AStringView name()const noexcept{ return ptr ? Text(ptr->name) : AStringView{}; }
    [[nodiscard]] ufbx_vec3 vertex(const usize index)const noexcept{ return ptr->vertices[index]; }
    [[nodiscard]] b8 isHole(const usize face)const noexcept{ return face < ptr->face_hole.count && ptr->face_hole[face]; }
    [[nodiscard]] usize faceMaterialCount()const noexcept{ return ptr->face_material.count; }
    [[nodiscard]] u32 faceMaterial(const usize face)const noexcept{ return ptr->face_material[face]; }
    [[nodiscard]] Optional<u32> materialId(const usize index)const noexcept{ return MaterialId(ptr->materials, index); }
    [[nodiscard]] usize triangleCount()const noexcept{ return ptr ? ptr->num_triangles : 0u; }
    [[nodiscard]] usize maxFaceTriangles()const noexcept{ return ptr->max_face_triangles; }
    [[nodiscard]] usize cornerCount()const noexcept{ return ptr->vertex_indices.count; }
    [[nodiscard]] usize faceCount()const noexcept{ return ptr->num_faces; }
    [[nodiscard]] usize vertexCount()const noexcept{ return ptr->num_vertices; }
    [[nodiscard]] usize skinCount()const noexcept{ return ptr->skin_deformers.count; }
    [[nodiscard]] Skin skin(const usize index)const noexcept{ return {ptr->skin_deformers[index]}; }
    [[nodiscard]] usize blendDeformerCount()const noexcept{ return ptr ? ptr->blend_deformers.count : 0u; }
    [[nodiscard]] BlendDeformer blendDeformer(const usize index)const noexcept{ return {ptr->blend_deformers[index]}; }
    [[nodiscard]] u32 vertexIndex(const usize corner)const noexcept{ return ptr->vertex_indices[corner]; }
    [[nodiscard]] ufbx_face face(const usize index)const noexcept{ return ptr->faces[index]; }
    [[nodiscard]] u32 triangulate(const Span<u32> indices, const ufbx_face face)const noexcept{
        return ufbx_triangulate_face(indices.data(), indices.size(), ptr, face);
    }
    [[nodiscard]] b8 skinnedIsLocal()const noexcept{ return ptr->skinned_is_local; }
    [[nodiscard]] b8 hasPosition()const noexcept{ return ptr->vertex_position.exists; }
    [[nodiscard]] ufbx_vec3 position(const u32 corner)const noexcept{ return ufbx_get_vertex_vec3(&ptr->vertex_position, corner); }
    [[nodiscard]] ufbx_vec3 skinnedPosition(const u32 corner)const noexcept{ return ufbx_get_vertex_vec3(&ptr->skinned_position, corner); }
    [[nodiscard]] b8 hasNormal()const noexcept{ return ptr->vertex_normal.exists; }
    [[nodiscard]] ufbx_vec3 normal(const u32 corner)const noexcept{ return ufbx_get_vertex_vec3(&ptr->vertex_normal, corner); }
    [[nodiscard]] ufbx_vec3 skinnedNormal(const u32 corner)const noexcept{ return ufbx_get_vertex_vec3(&ptr->skinned_normal, corner); }
    [[nodiscard]] b8 hasTangent()const noexcept{ return ptr->vertex_tangent.exists; }
    [[nodiscard]] ufbx_vec3 tangent(const u32 corner)const noexcept{ return ufbx_get_vertex_vec3(&ptr->vertex_tangent, corner); }
    [[nodiscard]] b8 hasBitangent()const noexcept{ return ptr->vertex_bitangent.exists; }
    [[nodiscard]] ufbx_vec3 bitangent(const u32 corner)const noexcept{ return ufbx_get_vertex_vec3(&ptr->vertex_bitangent, corner); }
    [[nodiscard]] b8 hasUv()const noexcept{ return ptr->vertex_uv.exists; }
    [[nodiscard]] ufbx_vec2 uv(const u32 corner)const noexcept{ return ufbx_get_vertex_vec2(&ptr->vertex_uv, corner); }
    [[nodiscard]] b8 hasColor()const noexcept{ return ptr->vertex_color.exists; }
    [[nodiscard]] ufbx_vec4 color(const u32 corner)const noexcept{ return ufbx_get_vertex_vec4(&ptr->vertex_color, corner); }
};

[[nodiscard]] inline Mesh NodeMesh(const Node node)noexcept{ return {node.ptr ? node.ptr->mesh : nullptr}; }

class Document final{
public:
    Document()noexcept = default;
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;
    Document(Document&& other)noexcept : m_scene(Exchange(other.m_scene, nullptr)){}
    Document& operator=(Document&& other)noexcept{
        if(this != &other){
            if(m_scene)
                ufbx_free_scene(m_scene);
            m_scene = Exchange(other.m_scene, nullptr);
        }
        return *this;
    }
    ~Document()noexcept{
        if(m_scene)
            ufbx_free_scene(m_scene);
    }

    [[nodiscard]] b8 load(const AStringView path, const ufbx_load_opts& options, ufbx_error& error)noexcept{
        ufbx_scene* loaded = ufbx_load_file_len(path.data(), path.size(), &options, &error);
        if(!loaded)
            return false;
        if(m_scene)
            ufbx_free_scene(m_scene);
        m_scene = loaded;
        return true;
    }
    [[nodiscard]] usize nodeCount()const noexcept{ return m_scene->nodes.count; }
    [[nodiscard]] Node node(const usize index)const noexcept{ return {m_scene->nodes[index]}; }
    [[nodiscard]] usize animStackCount()const noexcept{ return m_scene ? m_scene->anim_stacks.count : 0u; }
    [[nodiscard]] AnimStack animStack(const usize index)const noexcept{ return {m_scene->anim_stacks[index]}; }
    [[nodiscard]] usize blendChannelCount()const noexcept{ return m_scene ? m_scene->blend_channels.count : 0u; }
    [[nodiscard]] BlendChannel blendChannel(const usize index)const noexcept{ return {m_scene->blend_channels[index]}; }
    [[nodiscard]] const ufbx_scene* rawScene()const noexcept{ return m_scene; }

private:
    ufbx_scene* m_scene = nullptr;
};

class BakedAnim final{
public:
    BakedAnim()noexcept = default;
    BakedAnim(const BakedAnim&) = delete;
    BakedAnim& operator=(const BakedAnim&) = delete;
    BakedAnim(BakedAnim&& other)noexcept : m_baked(Exchange(other.m_baked, nullptr)){}
    BakedAnim& operator=(BakedAnim&& other)noexcept{
        if(this != &other){
            if(m_baked)
                ufbx_free_baked_anim(m_baked);
            m_baked = Exchange(other.m_baked, nullptr);
        }
        return *this;
    }
    ~BakedAnim()noexcept{
        if(m_baked)
            ufbx_free_baked_anim(m_baked);
    }

    [[nodiscard]] b8 bake(const Document& doc, const usize stackIndex, const ufbx_bake_opts& opts, ufbx_error& error)noexcept{
        const ufbx_scene* const scene = doc.rawScene();
        if(!scene || stackIndex >= scene->anim_stacks.count)
            return false;
        ufbx_baked_anim* result = ufbx_bake_anim(scene, scene->anim_stacks[stackIndex]->anim, &opts, &error);
        if(!result)
            return false;
        if(m_baked)
            ufbx_free_baked_anim(m_baked);
        m_baked = result;
        return true;
    }

    [[nodiscard]] b8 valid()const noexcept{ return m_baked != nullptr; }
    [[nodiscard]] f64 playbackDuration()const noexcept{ return m_baked ? m_baked->playback_duration : 0.0; }
    [[nodiscard]] f64 playbackTimeBegin()const noexcept{ return m_baked ? m_baked->playback_time_begin : 0.0; }
    [[nodiscard]] f64 playbackTimeEnd()const noexcept{ return m_baked ? m_baked->playback_time_end : 0.0; }
    [[nodiscard]] usize nodeCount()const noexcept{ return m_baked ? m_baked->nodes.count : 0u; }
    [[nodiscard]] BakedNode node(const usize index)const noexcept{ return {&m_baked->nodes[index]}; }
    [[nodiscard]] usize elementCount()const noexcept{ return m_baked ? m_baked->elements.count : 0u; }
    [[nodiscard]] BakedElement element(const usize index)const noexcept{ return {&m_baked->elements[index]}; }

private:
    ufbx_baked_anim* m_baked = nullptr;
};

inline void FormatError(const ufbx_error& error, const Span<u8> buffer, AString<ArenaBase>& out){
    char* const text = reinterpret_cast<char*>(buffer.data());
    out.assign(text, ufbx_format_error(text, buffer.size(), &error));
}
[[nodiscard]] inline ufbx_matrix Invert(const ufbx_matrix& matrix)noexcept{ return ufbx_matrix_invert(&matrix); }
[[nodiscard]] inline ufbx_matrix Multiply(const ufbx_matrix& lhs, const ufbx_matrix& rhs)noexcept{ return ufbx_matrix_mul(&lhs, &rhs); }
[[nodiscard]] inline ufbx_matrix ForNormals(const ufbx_matrix& matrix)noexcept{ return ufbx_matrix_for_normals(&matrix); }
[[nodiscard]] inline ufbx_real Determinant(const ufbx_matrix& matrix)noexcept{ return ufbx_matrix_determinant(&matrix); }
[[nodiscard]] inline ufbx_vec3 TransformPosition(const ufbx_matrix& matrix, const ufbx_vec3 value)noexcept{ return ufbx_transform_position(&matrix, value); }
[[nodiscard]] inline ufbx_vec3 TransformDirection(const ufbx_matrix& matrix, const ufbx_vec3 value)noexcept{ return ufbx_transform_direction(&matrix, value); }


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

