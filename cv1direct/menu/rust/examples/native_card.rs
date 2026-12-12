#![windows_subsystem = "windows"]
// Size probe using the same Windows controls a native frontend would use.
// No settings are applied by this example.
use std::{
    ffi::c_void,
    mem::{size_of, zeroed},
    ptr::{null, null_mut},
};

type Handle = *mut c_void;
type Proc = unsafe extern "system" fn(Handle, u32, usize, isize) -> isize;
#[repr(C)]
struct Class {
    style: u32,
    procedure: Proc,
    class_extra: i32,
    window_extra: i32,
    instance: Handle,
    icon: Handle,
    cursor: Handle,
    background: Handle,
    menu: *const u16,
    name: *const u16,
}
#[repr(C)]
struct Message {
    window: Handle,
    message: u32,
    wparam: usize,
    lparam: isize,
    time: u32,
    x: i32,
    y: i32,
    private: u32,
}
#[repr(C)]
struct Controls {
    size: u32,
    classes: u32,
}
#[link(name = "user32")]
extern "system" {
    fn RegisterClassW(class: *const Class) -> u16;
    fn CreateWindowExW(
        ex: u32,
        class: *const u16,
        title: *const u16,
        style: u32,
        x: i32,
        y: i32,
        w: i32,
        h: i32,
        parent: Handle,
        id: Handle,
        instance: Handle,
        param: Handle,
    ) -> Handle;
    fn DefWindowProcW(hwnd: Handle, msg: u32, wp: usize, lp: isize) -> isize;
    fn GetMessageW(msg: *mut Message, hwnd: Handle, min: u32, max: u32) -> i32;
    fn TranslateMessage(msg: *const Message) -> i32;
    fn DispatchMessageW(msg: *const Message) -> isize;
    fn PostQuitMessage(code: i32);
    fn LoadCursorW(instance: Handle, id: *const u16) -> Handle;
    fn SendMessageW(hwnd: Handle, msg: u32, wp: usize, lp: isize) -> isize;
    fn GetDlgItem(parent: Handle, id: i32) -> Handle;
    fn SetWindowTextW(hwnd: Handle, text: *const u16) -> i32;
}
#[link(name = "comctl32")]
extern "system" {
    fn InitCommonControlsEx(init: *const Controls) -> i32;
}
#[link(name = "kernel32")]
extern "system" {
    fn GetModuleHandleW(name: *const u16) -> Handle;
}
#[link(name = "gdi32")]
extern "system" {
    fn SetTextColor(dc: Handle, color: u32) -> u32;
    fn SetBkColor(dc: Handle, color: u32) -> u32;
    fn GetStockObject(id: i32) -> Handle;
    fn SetDCBrushColor(dc: Handle, color: u32) -> u32;
    fn CreateSolidBrush(color: u32) -> Handle;
    fn DeleteObject(obj: Handle) -> i32;
}
fn wide(s: &str) -> Vec<u16> {
    s.encode_utf16().chain(Some(0)).collect()
}
unsafe fn child(parent: Handle, class: &str, text: &str, id: usize, bounds: [i32; 4]) -> Handle {
    let [x, y, w, h] = bounds;
    let hwnd = CreateWindowExW(
        0,
        wide(class).as_ptr(),
        wide(text).as_ptr(),
        0x50000000,
        x,
        y,
        w,
        h,
        parent,
        id as Handle,
        GetModuleHandleW(null()),
        null_mut(),
    );
    SendMessageW(hwnd, 0x30, GetStockObject(17) as usize, 0);
    hwnd
}
unsafe extern "system" fn procedure(hwnd: Handle, msg: u32, wp: usize, lp: isize) -> isize {
    match msg {
        1 => {
            child(hwnd, "STATIC", "Headset display", 100, [16, 12, 180, 24]);
            child(hwnd, "STATIC", "Refresh rate", 101, [16, 48, 100, 24]);
            let slider = child(hwnd, "msctls_trackbar32", "", 102, [120, 43, 188, 32]);
            SendMessageW(slider, 0x406, 1, 60 | (165 << 16));
            SendMessageW(slider, 0x405, 1, 90);
            child(hwnd, "STATIC", "90 Hz", 103, [322, 48, 60, 24]);
            0
        }
        0x114 => {
            let value = SendMessageW(lp as Handle, 0x400, 0, 0);
            SetWindowTextW(GetDlgItem(hwnd, 103), wide(&format!("{value} Hz")).as_ptr());
            0
        }
        0x138 => {
            SetTextColor(wp as Handle, 0xeeeeee);
            SetBkColor(wp as Handle, 0x212121);
            SetDCBrushColor(wp as Handle, 0x212121);
            GetStockObject(18) as isize
        }
        2 => {
            PostQuitMessage(0);
            0
        }
        _ => DefWindowProcW(hwnd, msg, wp, lp),
    }
}
fn main() {
    unsafe {
        InitCommonControlsEx(&Controls {
            size: size_of::<Controls>() as u32,
            classes: 4,
        });
        let name = wide("CV1NativeSizeProbe");
        let brush = CreateSolidBrush(0x212121);
        let class = Class {
            style: 0,
            procedure,
            class_extra: 0,
            window_extra: 0,
            instance: GetModuleHandleW(null()),
            icon: null_mut(),
            cursor: LoadCursorW(null_mut(), 32512 as *const u16),
            background: brush,
            menu: null(),
            name: name.as_ptr(),
        };
        if RegisterClassW(&class) == 0 {
            return;
        }
        let hwnd = CreateWindowExW(
            0,
            name.as_ptr(),
            wide("CV1 Direct native card").as_ptr(),
            0x10ca0000,
            100,
            100,
            420,
            140,
            null_mut(),
            null_mut(),
            class.instance,
            null_mut(),
        );
        if !hwnd.is_null() {
            let mut msg: Message = zeroed();
            while GetMessageW(&mut msg, null_mut(), 0, 0) > 0 {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        DeleteObject(brush);
    }
}
