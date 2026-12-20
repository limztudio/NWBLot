// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/alloc/scratch.h>

#include <global/filesystem.h>
#include <global/simdmath.h>

#pragma push_macro("interface")
#undef interface
#include <basisu_comp.h>
#pragma pop_macro("interface")


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::Basis{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class BasisFloatImage{
public:
    u32 width()const{ return m_image.get_width(); }
    u32 height()const{ return m_image.get_height(); }
    void resize(u32 width, u32 height){ m_image.resize(width, height); }
    template<typename Allocator>
    [[nodiscard]] b8 load(const ::Path<Allocator>& path){
        Core::Alloc::ScratchArena scratch(Name("basis/image_path"));
        AString<Core::Alloc::ScratchArena> text(scratch);
        return basisu::load_image_hdr(GenericNativeTextView(path.native(), text).data(), m_image, false);
    }
    [[nodiscard]] b8 resampleFrom(const BasisFloatImage& source, const AStringView filter, const u32 channels){
        const AInteropString name(filter);
        return basisu::image_resample(source.m_image, m_image, name.c_str(), 1.0f, false, 0u, channels);
    }
    SIMDVectorSingle pixel(const u32 x, const u32 y)const{
        const auto& rgba = m_image(x, y);
        return VectorSet(rgba[0], rgba[1], rgba[2], rgba[3]);
    }
    void setPixel(const u32 x, const u32 y, const SIMDVectorSingle color){
        m_image(x, y).set(VectorGetX(color), VectorGetY(color), VectorGetZ(color), VectorGetW(color));
    }
private:
    basisu::imagef m_image;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

