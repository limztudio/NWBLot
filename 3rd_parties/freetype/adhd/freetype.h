// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/alloc/general.h>

#include <global/diagnostics.h>
#include <global/overflow.h>
#include <global/simplemath.h>
#include <global/span.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include FT_OUTLINE_H


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::FreeType{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct FreeTypeBitmapView{
    Span<const u8> pixels;
    u32 width;
    u32 rows;
    i32 pitch;
    i32 left;
    i32 top;
    b8 grayscale;
    b8 colorBgra;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class FreeTypeLibrary final : NoCopy{
private:
    [[nodiscard]] static void* Allocate(FT_Memory memory, const FT_Long size)noexcept{
        return size > 0 ? static_cast<::ArenaBase*>(memory->user)->allocate(alignof(MaxAlign), static_cast<usize>(size)) : nullptr;
    }
    static void Release(FT_Memory memory, void* block)noexcept{
        if(block)
            static_cast<::ArenaBase*>(memory->user)->deallocate(block, alignof(MaxAlign), 0u);
    }
    [[nodiscard]] static void* Reallocate(FT_Memory memory, [[maybe_unused]] const FT_Long oldSize, const FT_Long newSize, void* block)noexcept{
        if(newSize <= 0){
            Release(memory, block);
            return nullptr;
        }
        return static_cast<::ArenaBase*>(memory->user)->reallocate(block, alignof(MaxAlign), static_cast<usize>(newSize));
    }


public:
    explicit FreeTypeLibrary(::ArenaBase& arena)
        : m_libraryArena(arena.allocationLog())
    {
        m_memory.user = &m_libraryArena;
        m_memory.alloc = &Allocate;
        m_memory.free = &Release;
        m_memory.realloc = &Reallocate;
    }
    ~FreeTypeLibrary()noexcept{
        if(closeLibrary() != 0)
            CaptureDiagnosticEvent(DiagnosticEventRecord{ .event = DiagnosticEventName::s_Error, .category = "freetype/adhd", .message = "FT_Done_Library failed", .file = __FILE__, .line = __LINE__ });
    }
    FreeTypeLibrary(FreeTypeLibrary&&) = delete;


public:
    [[nodiscard]] i32 createLibrary()noexcept{
        if(m_library)
            return FT_Err_Invalid_Argument;
        return FT_New_Library(&m_memory, &m_library);
    }
    void addDefaultModules()noexcept{ FT_Add_Default_Modules(m_library); }
    [[nodiscard]] i32 closeLibrary()noexcept{
        if(!m_library)
            return 0;
        if(m_faces != 0u)
            return FT_Err_Invalid_Argument;
        const FT_Error error = FT_Done_Library(m_library);
        m_library = nullptr;
        return error;
    }

    template<typename ModuleArena, typename PropertyArena>
    [[nodiscard]] i32 setUnsignedProperty(const ::AString<ModuleArena>& module, const ::AString<PropertyArena>& property, const u32 value)const noexcept{
        return FT_Property_Set(m_library, module.c_str(), property.c_str(), &value);
    }

private:
    friend class FreeTypeFace;
    Core::Alloc::GlobalArena m_libraryArena;
    FT_MemoryRec_ m_memory{};
    FT_Library m_library = nullptr;
    usize m_faces = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class FreeTypeFace final : NoCopy{
public:
    FreeTypeFace()noexcept = default;
    FreeTypeFace(FreeTypeFace&&) = delete;
    ~FreeTypeFace()noexcept{
        if(close() != 0)
            CaptureDiagnosticEvent(DiagnosticEventRecord{ .event = DiagnosticEventName::s_Error, .category = "freetype/adhd", .message = "FT_Done_Face failed", .file = __FILE__, .line = __LINE__ });
    }

    [[nodiscard]] i32 open(FreeTypeLibrary& owner, const Span<const u8> bytes, const i64 index)noexcept{
        if(m_face || !owner.m_library || bytes.size() > static_cast<usize>(Limit<FT_Long>::s_Max) || index < Limit<FT_Long>::s_Min || index > Limit<FT_Long>::s_Max)
            return FT_Err_Invalid_Argument;
        FT_Face face = nullptr;
        const FT_Error error = FT_New_Memory_Face(owner.m_library, bytes.data(), static_cast<FT_Long>(bytes.size()), static_cast<FT_Long>(index), &face);
        if(error == 0){
            ++owner.m_faces;
            m_owner = &owner;
            m_face = face;
        }
        return error;
    }

    [[nodiscard]] i32 close()noexcept{
        if(!m_face)
            return 0;
        const FT_Error error = FT_Done_Face(m_face);
        m_face = nullptr;
        --m_owner->m_faces;
        m_owner = nullptr;
        return error;
    }

    [[nodiscard]] i32 ascender()const noexcept{ return m_face->ascender; }
    [[nodiscard]] i32 descender()const noexcept{ return m_face->descender; }
    [[nodiscard]] i32 height()const noexcept{ return m_face->height; }
    [[nodiscard]] i64 glyphAdvanceX()const noexcept{ return m_face->glyph->advance.x; }
    [[nodiscard]] i32 renderSdf()noexcept{ return FT_Render_Glyph(m_face->glyph, FT_RENDER_MODE_SDF); }
    [[nodiscard]] b8 tricky()const noexcept{ return FT_IS_TRICKY(m_face) != 0; }
    [[nodiscard]] FT_BBox outlineControlBox()const noexcept{
        FT_BBox box{};
        FT_Outline_Get_CBox(&m_face->glyph->outline, &box);
        return box;
    }
    [[nodiscard]] i64 faceCount()const noexcept{ return m_face->num_faces; }
    [[nodiscard]] i64 glyphCount()const noexcept{ return m_face->num_glyphs; }
    [[nodiscard]] u32 unitsPerEm()const noexcept{ return m_face->units_per_EM; }
    [[nodiscard]] b8 isSfnt()const noexcept{ return FT_IS_SFNT(m_face) != 0; }
    [[nodiscard]] b8 isScalable()const noexcept{ return FT_IS_SCALABLE(m_face) != 0; }
    [[nodiscard]] b8 hasColor()const noexcept{ return FT_HAS_COLOR(m_face) != 0; }
    [[nodiscard]] i32 strikeCount()const noexcept{ return m_face->available_sizes ? m_face->num_fixed_sizes : 0; }
    [[nodiscard]] const FT_Bitmap_Size& strike(const i32 index)const noexcept{ return m_face->available_sizes[index]; }
    [[nodiscard]] i32 selectStrike(const i32 index)noexcept{ return FT_Select_Size(m_face, index); }
    [[nodiscard]] b8 hasMultipleMasters()const noexcept{ return FT_HAS_MULTIPLE_MASTERS(m_face) != 0; }
    [[nodiscard]] i32 selectUnicodeCharmap()noexcept{ return FT_Select_Charmap(m_face, FT_ENCODING_UNICODE); }

    [[nodiscard]] i32 setPixelSizes(const u32 width, const u32 height)noexcept{ return FT_Set_Pixel_Sizes(m_face, width, height); }
    [[nodiscard]] i32 loadGlyph(const u32 glyph, const i32 flags)noexcept{ return FT_Load_Glyph(m_face, glyph, flags); }
    [[nodiscard]] i32 renderNormal()noexcept{ return FT_Render_Glyph(m_face->glyph, FT_RENDER_MODE_NORMAL); }
    [[nodiscard]] b8 hasOutline()const noexcept{ return m_face->glyph->format == FT_GLYPH_FORMAT_OUTLINE; }
    [[nodiscard]] i32 outlinePointCount()const noexcept{ return m_face->glyph->outline.n_points; }
    [[nodiscard]] FreeTypeBitmapView bitmap()const noexcept{
        const FT_GlyphSlot slot = m_face->glyph;
        const FT_Bitmap& bitmap = slot->bitmap;
        const usize pitch = static_cast<usize>(Abs(static_cast<i64>(bitmap.pitch)));
        Span<const u8> pixels;
        if(bitmap.buffer && !MultiplyOverflows<usize>(pitch, bitmap.rows))
            pixels = Span<const u8>(bitmap.buffer, pitch * bitmap.rows);
        return { pixels, bitmap.width, bitmap.rows, bitmap.pitch, slot->bitmap_left, slot->bitmap_top, bitmap.pixel_mode == FT_PIXEL_MODE_GRAY, bitmap.pixel_mode == FT_PIXEL_MODE_BGRA };
    }


private:
    FreeTypeLibrary* m_owner = nullptr;
    FT_Face m_face = nullptr;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

