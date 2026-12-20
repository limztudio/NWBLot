// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/alloc/general.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Bindings::Rgd{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class RgdSession final : NoCopy{
public:
    explicit RgdSession(Core::Alloc::GlobalArena& storage);
    ~RgdSession()noexcept;

    [[nodiscard]] b8 open(const AStringView path);
    [[nodiscard]] b8 openChunks();
    [[nodiscard]] b8 closeChunks()noexcept;
    [[nodiscard]] b8 closeStream()noexcept;
    [[nodiscard]] b8 parse();
    [[nodiscard]] b8 systemInfo(AInteropString& text);
    [[nodiscard]] b8 markerSummary(AInteropString& text);
    [[nodiscard]] b8 markerTree(AInteropString& text);
    [[nodiscard]] usize kernelEventCount()const noexcept;
    [[nodiscard]] Optional<u64> pageFaultAddress(usize index)const noexcept;
    [[nodiscard]] b8 openHistory();
    [[nodiscard]] b8 resourceHistory(u64 address, AInteropString& text);
    void inputInfo(AInteropString& text);


private:
    struct State;
    Core::GlobalUniquePtr<State> m_state;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

