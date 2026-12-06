class QWindow;
/* Locks the pointer and takes the desktop's shortcuts */
void wl_mouse_capture(QWindow *window);
/* Locks the pointer alone */
void wl_pointer_capture(QWindow *window);
void wl_mouse_uncapture();
/* The desktop's shortcuts, such as Alt+Tab, go to the window, or back */
void wl_keyboard_grab(QWindow *window);
void wl_keyboard_ungrab();
void wl_init();
