// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/alloc/general.h>

#include <global/binary.h>
#include <global/inplace_function.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Log{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ClipboardBuffer final : NoCopy{
public:
    ~ClipboardBuffer()noexcept;

    [[nodiscard]] Expected<MutableByteView, ErrorCode> allocate(usize byteCount);
    [[nodiscard]] Expected<void, ErrorCode> unlock()noexcept;
    [[nodiscard]] void* native()const noexcept{ return m_memory; }
    void release()noexcept{ m_memory = nullptr; }


private:
    void* m_memory = nullptr;
    b8 m_locked = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ListAction{
    enum Enum : u8{
        Refresh,
        Reflow,
        KeyDown,
        Measure,
        Draw,
    };
};

class DesktopListEvent final : NoCopy{
public:
    DesktopListEvent(ListAction::Enum action, void* parent, void* list, void* item, u32 index = 0u)noexcept;

    [[nodiscard]] b8 measure(TStringView text, u32& height)const;
    void setHeight(u32 height)noexcept;
    [[nodiscard]] b8 fill(u32 color)const;
    [[nodiscard]] b8 draw(TStringView text, u32 color)const;


public:
    ListAction::Enum action;
    u32 index;
    u32 key = 0u;
    b8 control = false;


private:
    void* m_parent;
    void* m_list;
    void* m_item;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class DesktopListWindow final : NoCopy{
public:
    using Handler = InplaceFunction<64u, b8(DesktopListEvent&)>;

    DesktopListWindow();
    ~DesktopListWindow()noexcept;
    [[nodiscard]] b8 create(TStringView className, TStringView title, TStringView font, i32 height, const Handler& handler);
    void show()noexcept;
    [[nodiscard]] b8 run();
    [[nodiscard]] b8 postRefresh()const noexcept;

    [[nodiscard]] i64 rowCount()const noexcept;
    [[nodiscard]] b8 appendRow()const noexcept;
    [[nodiscard]] b8 select(usize index)const noexcept;
    void reset()const noexcept;
    void redraw(b8 enabled)const noexcept;
    [[nodiscard]] b8 repaint()const noexcept;
    [[nodiscard]] Expected<void, ErrorCode> publish(ClipboardBuffer& buffer)const;


private:
    struct State;
    Core::Alloc::GlobalArena m_storage{ Name("logger/server/windows/list_window") };
    Core::GlobalUniquePtr<State> m_state;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

