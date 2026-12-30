// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/assets/manager.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::AssetsGraphics{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class EmptyFallbackBinarySource final : public Core::Assets::IAssetBinarySource{
public:
    virtual b8 readAssetBinary(const Name&, Core::Assets::AssetBytes& outBinary)const override{
        outBinary.clear();
        return false;
    }
};

[[nodiscard]] inline b8 ContainsByteSubsequence(const Span<const u8> haystack, const AStringView needle)noexcept{
    if(needle.empty())
        return true;
    if(haystack.size() < needle.size())
        return false;
    const usize limit = haystack.size() - needle.size();
    for(usize i = 0u; i <= limit; ++i){
        b8 matched = true;
        for(usize j = 0u; j < needle.size(); ++j){
            if(haystack[i + j] != static_cast<u8>(needle[j])){
                matched = false;
                break;
            }
        }
        if(matched)
            return true;
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

