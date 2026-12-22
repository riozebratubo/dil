"""Which process holds the debug-output buffer (DBWIN_BUFFER), and does OutputDebugString
stall?

OutputDebugString hands each line to whoever created DBWIN_BUFFER and its events (a
debugger, DebugView, an IDE's output pane) and waits up to 10 s for it to take it. A
listener that has hung, or sits in a session that is not running, makes every log line of
every DIL / rdil app take 10 s: a --shot run of a sample then takes 30-40 s.

    python tools/dbwin-owner.py

Prints how long one OutputDebugString takes, and every process with a handle to a
section named ...\\DBWIN_BUFFER (found through the system's handle table; only Section
handles are named, which never blocks).
"""
import ctypes
import ctypes.wintypes as wt
import time

ntdll = ctypes.WinDLL("ntdll")
k32 = ctypes.WinDLL("kernel32", use_last_error=True)


class Entry(ctypes.Structure):
    _fields_ = [("Object", ctypes.c_void_p), ("Pid", ctypes.c_size_t), ("Handle", ctypes.c_size_t), ("Access", wt.ULONG),
                ("Creator", wt.USHORT), ("TypeIndex", wt.USHORT), ("Attributes", wt.ULONG), ("Reserved", wt.ULONG)]


class UStr(ctypes.Structure):
    _fields_ = [("Length", wt.USHORT), ("Max", wt.USHORT), ("Buffer", ctypes.c_wchar_p)]


def handles():
    size = 1 << 22
    while True:
        buf = ctypes.create_string_buffer(size)
        need = wt.ULONG()
        st = ntdll.NtQuerySystemInformation(64, buf, size, ctypes.byref(need))  # SystemExtendedHandleInformation
        if st == 0:
            break
        if st & 0xFFFFFFFF != 0xC0000004:
            raise OSError(f"NtQuerySystemInformation: {st & 0xFFFFFFFF:#x}")
        size = max(size * 2, need.value + (1 << 20))
    count = ctypes.c_size_t.from_buffer(buf).value
    arr = (Entry * count).from_buffer(buf, 2 * ctypes.sizeof(ctypes.c_size_t))
    return list(arr)


def query(h, cls):
    buf = ctypes.create_string_buffer(4096)
    n = wt.ULONG()
    if ntdll.NtQueryObject(h, cls, buf, 4096, ctypes.byref(n)) != 0:
        return None
    u = UStr.from_buffer(buf)
    return u.Buffer[: u.Length // 2] if u.Buffer else ""


def name_of(pid):
    h = k32.OpenProcess(0x1000, False, pid)
    if not h:
        return "?"
    buf = ctypes.create_unicode_buffer(1024)
    n = wt.DWORD(1024)
    ok = k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(n))
    k32.CloseHandle(h)
    return buf.value if ok else "?"


def main():
    t = time.time()
    k32.OutputDebugStringA(b"dbwin-owner probe\n")
    print(f"OutputDebugString took {time.time() - t:.2f} s")
    me = k32.GetCurrentProcess()
    # the type index of a Section: from a section of our own
    sec = k32.CreateFileMappingW(wt.HANDLE(-1), None, 4, 0, 4096, None)
    mine = k32.GetCurrentProcessId()
    all_h = handles()
    sect_type = next((e.TypeIndex for e in all_h if e.Pid == mine and e.Handle == sec), None)
    owners = set()
    for e in all_h:
        if e.TypeIndex != sect_type:
            continue
        p = k32.OpenProcess(0x0040, False, e.Pid)  # PROCESS_DUP_HANDLE
        if not p:
            continue
        d = wt.HANDLE()
        if k32.DuplicateHandle(p, wt.HANDLE(e.Handle), me, ctypes.byref(d), 0, False, 2):
            n = query(d, 1)  # ObjectNameInformation
            if n and n.endswith("\\DBWIN_BUFFER"):
                owners.add((e.Pid, n))
            k32.CloseHandle(d)
        k32.CloseHandle(p)
    if not owners:
        print("no process holds DBWIN_BUFFER (or it could not be opened: run elevated)")
    for pid, n in sorted(owners):
        print(f"{pid:>6}  {name_of(pid)}  {n}")


if __name__ == "__main__":
    main()
