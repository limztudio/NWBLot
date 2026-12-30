from __future__ import annotations

import ctypes
import time

from combo_native import ComboNativeInput
from native_input import INPUT_SETTLE_SECONDS, PRESS_HOLD_SECONDS, WIN32_WORD_MASK
from capture.outcome import SmokeTestError
from capture.x11_input import LinuxXEvent


CAPTURE_PHASE_TIMEOUT_SECONDS = 2.0
CAPTURE_POLL_SECONDS = 0.01


class PopupToolsNativeInput(ComboNativeInput):
    def __init__(self, backend, handle):
        super().__init__(backend, handle)
        self.original_cursor = None
        self.requested_pointer = None
        if self.windows:
            backend.user32.GetCursorPos.argtypes = [ctypes.POINTER(backend.POINT)]
            backend.user32.GetCursorPos.restype = ctypes.c_int
            backend.user32.SetCursorPos.argtypes = [ctypes.c_int, ctypes.c_int]
            backend.user32.SetCursorPos.restype = ctypes.c_int
            backend.user32.WindowFromPoint.argtypes = [backend.POINT]
            backend.user32.WindowFromPoint.restype = ctypes.c_void_p

    def pointer(self, x, y):
        self.requested_pointer = (int(x), int(y))
        if self.windows:
            if self.original_cursor is None:
                original = self.backend.POINT()
                if not self.backend.user32.GetCursorPos(ctypes.byref(original)):
                    raise SmokeTestError("failed to save the Win32 cursor position")
                self.original_cursor = (original.x, original.y)
            position = self.backend.POINT(int(x), int(y))
            if not self.backend.user32.ClientToScreen(ctypes.c_void_p(self.handle), ctypes.byref(position)):
                raise SmokeTestError("failed to map the popup tools hover to screen coordinates")
            if not self.backend.user32.SetCursorPos(position.x, position.y):
                raise SmokeTestError("failed to position the Win32 cursor for popup tools hover")
        super().pointer(x, y)

    def maintain_pointer(self):
        if not self.windows or self.requested_pointer is None:
            return
        requested = self.backend.POINT(*self.requested_pointer)
        observed = self.backend.POINT()
        if not self.backend.user32.ClientToScreen(ctypes.c_void_p(self.handle), ctypes.byref(requested)):
            raise SmokeTestError("failed to map the requested popup tools hover")
        if not self.backend.user32.GetCursorPos(ctypes.byref(observed)):
            raise SmokeTestError("failed to inspect the popup tools cursor")
        if (observed.x, observed.y) != (requested.x, requested.y):
            self.pointer(*self.requested_pointer)
        elif self.backend.user32.WindowFromPoint(observed) == self.handle:
            super().pointer(*self.requested_pointer)

    def _wait_for_capture(self, expected_owner, deadline, phase, *, context="popup tools", include_window_details=False):
        while True:
            self.maintain_pointer()
            observed_owner = self.capture_owner()
            if observed_owner == expected_owner:
                return
            remaining = deadline - time.monotonic()
            if remaining <= 0.0:
                if include_window_details:
                    raise SmokeTestError(f"{context} {phase} did not acknowledge capture: expected owner {expected_owner!r}, observed {observed_owner!r}, fixture {self.handle:#x}, native window {self.observe_window()}")
                raise SmokeTestError(f"{context} {phase} did not acknowledge capture: expected {expected_owner!r}, observed {observed_owner!r}")
            time.sleep(min(CAPTURE_POLL_SECONDS, remaining))

    def confirmed_button(self, down, x, y, *, deadline, secondary=False):
        send = self.right_button if secondary else self.button
        phase_deadline = min(deadline, time.monotonic() + CAPTURE_PHASE_TIMEOUT_SECONDS)
        if self.windows and down:
            self._wait_for_capture(None, phase_deadline, "before press")
        send(down, x, y)
        if self.windows:
            try:
                self._wait_for_capture(self.handle if down else None, phase_deadline, "press" if down else "release")
            except BaseException:
                if down:
                    send(False, x, y)
                raise

    def confirmed_click(self, x, y, *, deadline, secondary=False):
        self.confirmed_button(True, x, y, deadline=deadline, secondary=secondary)
        try:
            time.sleep(PRESS_HOLD_SECONDS)
        finally:
            self.confirmed_button(False, x, y, deadline=deadline, secondary=secondary)

    def restore_pointer(self):
        if self.windows and self.original_cursor is not None:
            if not self.backend.user32.SetCursorPos(*self.original_cursor):
                raise SmokeTestError("failed to restore the Win32 cursor position")
            self.original_cursor = None

    def observe_window(self):
        if not self.windows:
            return {}
        position = self.backend.POINT()
        cursor_known = bool(self.backend.user32.GetCursorPos(ctypes.byref(position)))
        hovered = self.backend.user32.WindowFromPoint(position) if cursor_known else None
        return {"cursor_screen": [position.x, position.y] if cursor_known else None, "foreground_is_fixture": self.backend.user32.GetForegroundWindow() == self.handle, "window_under_pointer_is_fixture": hovered == self.handle}

    WM_KEYDOWN_MSG = 0x0100
    WM_KEYUP_MSG = 0x0101
    VK_APPS_KEY = 0x5D
    KEY_PREVIOUS_STATE_BIT = 30
    KEY_TRANSITION_STATE_BIT = 31
    WM_RBUTTONDOWN_MSG = 0x0204
    WM_RBUTTONUP_MSG = 0x0205
    MK_RBUTTON_FLAG = 2
    WIN32_HIWORD_SHIFT = 16
    X11_BUTTON3_MASK = 1024
    X11_RIGHT_BUTTON = 3

    def key(self, name, down, *, repeat=False, shift=False, control=False):
        if self.windows and name == "Menu":
            flags = 1 | ((1 << self.KEY_PREVIOUS_STATE_BIT) if repeat or not down else 0) | ((1 << self.KEY_TRANSITION_STATE_BIT) if not down else 0)
            self._post(self.WM_KEYDOWN_MSG if down else self.WM_KEYUP_MSG, self.VK_APPS_KEY, flags)
            return
        super().key(name, down, repeat=repeat, shift=shift, control=control)

    def right_button(self, down, x, y):
        self.pointer(x, y)
        if self.windows:
            self._post(self.WM_RBUTTONDOWN_MSG if down else self.WM_RBUTTONUP_MSG, self.MK_RBUTTON_FLAG if down else 0, ((int(y) & WIN32_WORD_MASK) << self.WIN32_HIWORD_SHIFT) | (int(x) & WIN32_WORD_MASK))
        else:
            event = LinuxXEvent()
            event.xbutton.type = self.backend.BUTTON_PRESS if down else self.backend.BUTTON_RELEASE
            self.backend._fill_input_event_prefix(event.xbutton, self.handle, int(x), int(y), state=0 if down else self.X11_BUTTON3_MASK)
            event.xbutton.button = self.X11_RIGHT_BUTTON
            mask = self.backend.BUTTON_PRESS_MASK if down else self.backend.BUTTON_RELEASE_MASK
            if not self.backend.x11.XSendEvent(self.backend.display, self.handle, False, mask, ctypes.byref(event)):
                raise SmokeTestError("failed to send the X11 secondary pointer event")
            self.backend.x11.XFlush(self.backend.display)

    def right_click(self, x, y):
        self.right_button(True, x, y)
        time.sleep(PRESS_HOLD_SECONDS)
        self.right_button(False, x, y)
        time.sleep(INPUT_SETTLE_SECONDS)
