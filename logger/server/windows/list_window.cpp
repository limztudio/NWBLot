// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "list_window.h"

#include <global/diagnostics.h>
#include <global/filesystem/operations.h>
#include <global/limit.h>
#include <global/scope_exit.h>
#include <global/terminal_entry.h>

#include <windows.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Log{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static void CaptureDesktopFailure(const AStringView operation)noexcept{
    const auto code = GetLastError();
    const DiagnosticEventText detail = MakeDiagnosticEventText("{}: native_category=system native_code={}", operation, code);
    CaptureDiagnosticEvent("windows_desktop", detail.view(), __FILE__, __LINE__);
}

ClipboardBuffer::~ClipboardBuffer()noexcept{
    if(!m_memory)
        return;
    if(m_locked && !unlock())
        CaptureDesktopFailure("GlobalUnlock");
    if(GlobalFree(static_cast<HGLOBAL>(m_memory)))
        CaptureDesktopFailure("GlobalFree");
}

Expected<MutableByteView, ErrorCode> ClipboardBuffer::allocate(const usize byteCount){
    if(m_memory || !byteCount)
        return MakeUnexpected(MakeErrorCode(ErrorCondition::invalid_argument));
    const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, byteCount);
    if(!memory)
        return MakeUnexpected(LastSystemError());
    m_memory = memory;
    auto* data = static_cast<u8*>(GlobalLock(memory));
    if(!data)
        return MakeUnexpected(LastSystemError());
    m_locked = true;
    return WritableBytes(Span<u8>(data, byteCount));
}

Expected<void, ErrorCode> ClipboardBuffer::unlock()noexcept{
    if(!m_locked)
        return {};
    SetLastError(NO_ERROR);
    if(!GlobalUnlock(static_cast<HGLOBAL>(m_memory)) && GetLastError() != NO_ERROR)
        return MakeUnexpected(LastSystemError());
    m_locked = false;
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


DesktopListEvent::DesktopListEvent(const ListAction::Enum kind, void* parent, void* list, void* item, const u32 itemIndex)noexcept
    : action(kind)
    , index(itemIndex)
    , m_parent(parent)
    , m_list(list)
    , m_item(item)
{}

b8 DesktopListEvent::measure(const TStringView text, u32& height)const{
    RECT rect{};
    if(text.size() > Limit<int>::s_Max || !GetClientRect(static_cast<HWND>(m_parent), &rect))
        return false;
    rect.right -= rect.left;
    rect.left = rect.top = rect.bottom = 0;
    const HWND list = static_cast<HWND>(m_list);
    const HDC dc = GetDC(list);
    if(!dc)
        return false;
    ScopeExit release([&]()noexcept{
        if(!ReleaseDC(list, dc))
            CaptureDesktopFailure("ReleaseDC");
    });
    const HFONT font = reinterpret_cast<HFONT>(SendMessage(list, WM_GETFONT, 0, 0));
    HGDIOBJ previous = nullptr;
    if(font){
        previous = SelectObject(dc, font);
        if(!previous || previous == HGDI_ERROR)
            return false;
    }
    ScopeExit restore([&]()noexcept{
        if(previous){
            const HGDIOBJ restored = SelectObject(dc, previous);
            if(!restored || restored == HGDI_ERROR)
                CaptureDesktopFailure("SelectObject");
        }
    });
    if(!DrawText(dc, text.data(), static_cast<int>(text.size()), &rect, DT_WORDBREAK | DT_LEFT | DT_CALCRECT))
        return false;
    height = static_cast<u32>(rect.bottom - rect.top);
    return true;
}

void DesktopListEvent::setHeight(const u32 height)noexcept{
    static_cast<MEASUREITEMSTRUCT*>(m_item)->itemHeight = height;
}

b8 DesktopListEvent::fill(const u32 color)const{
    const auto& item = *static_cast<DRAWITEMSTRUCT*>(m_item);
    const HBRUSH brush = CreateSolidBrush(color);
    if(!brush)
        return false;
    ScopeExit cleanup([&]()noexcept{
        if(!DeleteObject(brush))
            CaptureDesktopFailure("DeleteObject");
    });
    return FillRect(item.hDC, &item.rcItem, brush) != 0;
}

b8 DesktopListEvent::draw(const TStringView text, const u32 color)const{
    const auto& item = *static_cast<DRAWITEMSTRUCT*>(m_item);
    const HDC dc = item.hDC;
    if(text.size() > Limit<int>::s_Max)
        return false;
    const COLORREF previous = SetTextColor(dc, color);
    if(previous == CLR_INVALID)
        return false;
    ScopeExit restoreColor([&]()noexcept{
        if(SetTextColor(dc, previous) == CLR_INVALID)
            CaptureDesktopFailure("SetTextColor");
    });
    const int mode = SetBkMode(dc, TRANSPARENT);
    if(!mode)
        return false;
    ScopeExit restoreMode([&]()noexcept{
        if(!SetBkMode(dc, mode))
            CaptureDesktopFailure("SetBkMode");
    });
    RECT rect = item.rcItem;
    return DrawText(dc, text.data(), static_cast<int>(text.size()), &rect, DT_WORDBREAK | DT_LEFT) != 0;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct DesktopListWindow::State{
    static inline constexpr UINT s_Refresh = WM_APP + 1u;

    HINSTANCE instance = GetModuleHandleW(nullptr);
    Atomic<HWND> window{ nullptr };
    HWND list = nullptr;
    HFONT font = nullptr;
    WNDPROC original = nullptr;
    Handler handler;
    TString<Core::Alloc::GlobalArena> className;
    b8 registered = false;
    b8 dispatchFailed = false;

    static LRESULT CALLBACK ListProc(HWND child, UINT message, WPARAM wParam, LPARAM lParam)noexcept{
        const HWND parent = GetParent(child);
        auto* const state = reinterpret_cast<State*>(GetWindowLongPtr(parent, GWLP_USERDATA));
        if(!state || !state->original)
            return DefWindowProc(child, message, wParam, lParam);
        if(message == WM_KEYDOWN && state->keyDown(parent, wParam))
            return 0;
        return CallWindowProc(state->original, child, message, wParam, lParam);
    }

    static LRESULT CALLBACK WindowProc(HWND parent, UINT message, WPARAM wParam, LPARAM lParam)noexcept{
        if(message == WM_NCCREATE){
            auto* const creation = reinterpret_cast<CREATESTRUCT*>(lParam);
            SetWindowLongPtr(parent, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(creation->lpCreateParams));
        }
        auto* const state = reinterpret_cast<State*>(GetWindowLongPtr(parent, GWLP_USERDATA));
        if(!state)
            return DefWindowProc(parent, message, wParam, lParam);
        switch(message){
        case WM_DESTROY:
            state->window.store(nullptr, MemoryOrder::release);
            state->list = nullptr;
            PostQuitMessage(0);
            return 0;
        case WM_CLOSE:
            if(!DestroyWindow(parent))
                CaptureDesktopFailure("DestroyWindow");
            return 0;
        case WM_SIZE:
            state->layout(parent);
            return 0;
        case WM_KEYDOWN:
            if(state->keyDown(parent, wParam))
                return 0;
            break;
        case s_Refresh:
        case WM_EXITSIZEMOVE:{
            DesktopListEvent event(message == s_Refresh ? ListAction::Refresh : ListAction::Reflow, parent, state->list, nullptr);
            return state->dispatch(event) ? TRUE : FALSE;
        }
        case WM_MEASUREITEM:{
            auto* item = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
            if(!item || item->CtlType != ODT_LISTBOX)
                break;
            DesktopListEvent event(ListAction::Measure, parent, state->list, item, item->itemID);
            return state->dispatch(event) ? TRUE : FALSE;
        }
        case WM_DRAWITEM:{
            auto* item = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if(!item || item->CtlType != ODT_LISTBOX)
                break;
            DesktopListEvent event(ListAction::Draw, parent, state->list, item, item->itemID);
            return state->dispatch(event) ? TRUE : FALSE;
        }
        }
        return DefWindowProc(parent, message, wParam, lParam);
    }

    explicit State(Core::Alloc::GlobalArena& storage)
        : className(storage)
    {}

    [[nodiscard]] b8 dispatch(DesktopListEvent& event)noexcept{
        if(!handler || dispatchFailed)
            return false;
        const auto failWindow = [this]()noexcept{
            dispatchFailed = true;
            CaptureDiagnosticEvent("windows_desktop", "List event handler failed", __FILE__, __LINE__);
            PostQuitMessage(1);
            return 0;
        };
        return InvokeTerminalEntry<GeneralException>([this, &event](){ return handler(event); }, [&failWindow](const GeneralException&)noexcept{ return failWindow(); }, failWindow) != 0;
    }

    void layout(const HWND parent)noexcept{
        if(!list)
            return;
        RECT rect{};
        if(!GetClientRect(parent, &rect) || !MoveWindow(list, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, TRUE))
            CaptureDesktopFailure("MoveWindow");
    }

    [[nodiscard]] b8 keyDown(const HWND parent, const WPARAM key)noexcept{
        DesktopListEvent event(ListAction::KeyDown, parent, list, nullptr);
        event.key = static_cast<u32>(key);
        event.control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        return dispatch(event);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


DesktopListWindow::DesktopListWindow()
    : m_state(Core::MakeGlobalUnique<State>(m_storage, m_storage))
{}

DesktopListWindow::~DesktopListWindow()noexcept{
    State& state = *m_state;
    state.handler.reset();
    const HWND window = state.window.load(MemoryOrder::acquire);
    if(window && !DestroyWindow(window))
        CaptureDesktopFailure("DestroyWindow");
    if(state.font && !DeleteObject(state.font))
        CaptureDesktopFailure("DeleteObject");
    if(state.registered && !UnregisterClass(state.className.c_str(), state.instance))
        CaptureDesktopFailure("UnregisterClass");
}

b8 DesktopListWindow::create(const TStringView className, const TStringView title, const TStringView font, const i32 height, const Handler& handler){
    State& state = *m_state;
    if(state.registered || !handler)
        return false;
    state.handler = handler;
    state.className.assign(className);
    WNDCLASSEX descriptor{};
    descriptor.cbSize = sizeof(descriptor);
    descriptor.style = CS_HREDRAW | CS_VREDRAW;
    descriptor.lpfnWndProc = State::WindowProc;
    descriptor.hInstance = state.instance;
    descriptor.hCursor = LoadCursor(nullptr, IDC_ARROW);
    descriptor.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    descriptor.lpszClassName = state.className.c_str();
    if(!RegisterClassEx(&descriptor))
        return false;
    state.registered = true;
    const TString<Core::Alloc::GlobalArena> caption(title, m_storage);
    const HWND parent = CreateWindowEx(0, descriptor.lpszClassName, caption.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, state.instance, &state);
    if(!parent)
        return false;
    state.window.store(parent, MemoryOrder::release);
    const TString<Core::Alloc::GlobalArena> face(font, m_storage);
    state.font = CreateFont(height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_SWISS, face.c_str());
    if(!state.font)
        CaptureDesktopFailure("CreateFont");
    state.list = CreateWindowEx(0, FOUNDATION_TEXT("LISTBOX"), nullptr, WS_CHILD | WS_VISIBLE | LBS_OWNERDRAWVARIABLE | WS_VSCROLL | LBS_NOTIFY, 0, 0, 0, 0, parent, reinterpret_cast<HMENU>(1), state.instance, nullptr);
    if(!state.list)
        return false;
    SendMessage(state.list, WM_SETFONT, reinterpret_cast<WPARAM>(state.font), TRUE);
    state.original = reinterpret_cast<WNDPROC>(SetWindowLongPtr(state.list, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(State::ListProc)));
    if(!state.original)
        return false;
    state.layout(parent);
    return !state.dispatchFailed;
}

void DesktopListWindow::show()noexcept{ ShowWindow(m_state->window.load(MemoryOrder::acquire), SW_SHOW); }

b8 DesktopListWindow::run(){
    MSG message{};
    for(;;){
        const BOOL result = GetMessage(&message, nullptr, 0, 0);
        if(result <= 0)
            return result == 0 && !m_state->dispatchFailed;
        TranslateMessage(&message);
        DispatchMessage(&message);
    }
}

b8 DesktopListWindow::postRefresh()const noexcept{
    const HWND window = m_state->window.load(MemoryOrder::acquire);
    return !window || PostMessage(window, State::s_Refresh, 0, 0) || m_state->window.load(MemoryOrder::acquire) != window;
}

i64 DesktopListWindow::rowCount()const noexcept{ return SendMessage(m_state->list, LB_GETCOUNT, 0, 0); }

b8 DesktopListWindow::appendRow()const noexcept{ return SendMessage(m_state->list, LB_ADDSTRING, 0, 0) >= 0; }
b8 DesktopListWindow::select(const usize index)const noexcept{ return SendMessage(m_state->list, LB_SETCURSEL, index, 0) != LB_ERR; }
void DesktopListWindow::reset()const noexcept{ SendMessage(m_state->list, LB_RESETCONTENT, 0, 0); }
void DesktopListWindow::redraw(const b8 enabled)const noexcept{ SendMessage(m_state->list, WM_SETREDRAW, enabled, 0); }
b8 DesktopListWindow::repaint()const noexcept{ return InvalidateRect(m_state->list, nullptr, TRUE) != FALSE; }

Expected<void, ErrorCode> DesktopListWindow::publish(ClipboardBuffer& buffer)const{
    if(!OpenClipboard(m_state->window.load(MemoryOrder::acquire)))
        return MakeUnexpected(LastSystemError());
    ScopeExit cleanup([]()noexcept{
        if(!CloseClipboard())
            CaptureDesktopFailure("CloseClipboard");
    });
    if(!EmptyClipboard())
        return MakeUnexpected(LastSystemError());
#if defined(FOUNDATION_UNICODE)
    constexpr UINT s_Format = CF_UNICODETEXT;
#else
    constexpr UINT s_Format = CF_TEXT;
#endif
    if(!SetClipboardData(s_Format, static_cast<HANDLE>(buffer.native())))
        return MakeUnexpected(LastSystemError());
    buffer.release();
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

