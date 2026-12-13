from __future__ import annotations

import time

from numeric_edit_native import NumericEditNativeInput

LIT_DOWN = "Down"

FOCUS_CLICK_TIMEOUT_SECONDS = 2.0


class TextAreaNativeInput(NumericEditNativeInput):
    def focus_click(self, x, y, *, deadline):
        if not self.windows:
            self.click(x, y)
            return
        click_deadline = min(deadline, time.monotonic() + FOCUS_CLICK_TIMEOUT_SECONDS)
        self.pointer(x, y)
        self._wait_for_capture(None, click_deadline, "before press", context="TextArea focus click", include_window_details=True)
        self.button(True, x, y)
        try:
            self._wait_for_capture(self.handle, click_deadline, "press", context="TextArea focus click", include_window_details=True)
        finally:
            self.button(False, x, y)
        self._wait_for_capture(None, click_deadline, "release", context="TextArea focus click", include_window_details=True)

    def text_down_text(self, first, last):
        self.text(first, settle=False)
        self.key(LIT_DOWN, True)
        self.key(LIT_DOWN, False)
        self.text(last, settle=False)

    def wheel_x(self, steps, x, y):
        self._wheel(steps, x, y, horizontal=True)
