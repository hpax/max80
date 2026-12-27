# -*- python -*-

import threading
import lldb

# Map blocker_type enum integer -> (Target C Type, Optional member name if blocker_obj points inside the struct)
BLOCKER_MAP = {
   33: ("sem_t", "count"),
   34: ("rmutex_t", "waiters"),
   35: ("notifier_t", "waiters"),
}

_last_blocker_type = {}
_listener_thread = None


def inspect_thread(target, thread):
    """Resolves TCB and blocker for a specific SBThread."""
    frame = thread.GetFrameAtIndex(0)
    if not frame.IsValid():
        return {"error": "No valid frame"}

    tp_reg = frame.FindRegister("tp")
    if not tp_reg.IsValid():
        return {"error": "Cannot read $tp"}

    tp_addr = tp_reg.GetValueAsUnsigned()
    if tp_addr == 0:
        return {"status": "$tp is null"}

    tcb_type = target.FindFirstType("struct tcb_header")
    if not tcb_type.IsValid():
        return {"error": "Type 'struct tcb_header' not found"}

    # Compute $tcb = (struct tcb_header *)$tp - 1
    tcb_addr = tp_addr - tcb_type.GetByteSize()
    tcb_val = target.CreateValueFromAddress("tcb", target.ResolveLoadAddress(tcb_addr), tcb_type)

    type_member = tcb_val.GetChildMemberWithName("blocker_type")
    obj_member = tcb_val.GetChildMemberWithName("blocker_obj")
    if not type_member.IsValid() or not obj_member.IsValid():
        return {"error": "Missing blocker_type or blocker_obj on tcb_header"}

    blocker_type = type_member.GetValueAsUnsigned()
    if blocker_type == 0:
        return {
            "tcb_addr": tcb_addr,
            "blocked": False,
            "status": f"tcb @ 0x{tcb_addr:x} | running / not blocked",
        }

    if blocker_type not in BLOCKER_MAP:
        return {"error": f"tcb @ 0x{tcb_addr:x} | unknown blocker_type: {blocker_type}"}

    target_type_name, member_name = BLOCKER_MAP[blocker_type]
    obj_ptr = obj_member.GetValueAsUnsigned()

    target_type = target.FindFirstType(target_type_name)
    if not target_type.IsValid():
        return {"error": f"Type '{target_type_name}' not found"}

    # Apply container_of offset if blocker_obj points to an interior member
    container_addr = obj_ptr
    if member_name:
        offset = get_member_offset(target_type, member_name)
        if offset is None:
            return {"error": f"Member '{member_name}' not found in '{target_type_name}'"}
        container_addr -= offset

    resolved_val = target.CreateValueFromAddress(
        "blocker_obj", target.ResolveLoadAddress(container_addr), target_type
    )

    return {
        "tcb_addr": tcb_addr,
        "blocked": True,
        "blocker_type": blocker_type,
        "type_name": target_type_name,
        "addr": container_addr,
        "val": resolved_val,
    }


def bind_selected_thread_vars(target, info):
    """Updates persistent $tcb and $blocker variables for the currently selected thread."""
    if "tcb_addr" in info:
        set_persistent_ptr(target, "$tcb", "struct tcb_header", info["tcb_addr"])
    else:
        set_persistent_ptr(target, "$tcb", "void", 0)

    if info.get("blocked"):
        set_persistent_ptr(target, "$blocker", info["type_name"], info["addr"])
    else:
        set_persistent_ptr(target, "$blocker", "void", 0)


def set_persistent_ptr(target, var_name, type_name, addr):
    """Safely assigns or updates a persistent pointer variable in LLDB."""
    options = lldb.SBExpressionOptions()
    options.SetLanguage(lldb.eLanguageTypeC_plus_plus)
    options.SetSuppressPersistentResult(True)

    key = (target.GetGloballyUniqueID(), var_name)
    prev_type = _last_blocker_type.get(key)

    if prev_type == type_name:
        expr = f"{var_name} = ({type_name} *)0x{addr:x};"
    else:
        expr = f"{type_name} *{var_name} = ({type_name} *)0x{addr:x};"

    res = target.EvaluateExpression(expr, options)
    if res.GetError().Fail():
        safe_suffix = type_name.replace("struct ", "").replace(" ", "_")
        alt_name = f"{var_name}_{safe_suffix}"
        alt_res = target.EvaluateExpression(
            f"{type_name} *{alt_name} = ({type_name} *)0x{addr:x};", options
        )
        if alt_res.GetError().Fail():
            return f"Failed to set {var_name}: {res.GetError().GetCString()}"
        return None

    _last_blocker_type[key] = type_name
    return None


def get_member_offset(sb_type, member_path):
    """Computes byte offset of a potentially nested member."""
    offset = 0
    curr_type = sb_type
    for part in member_path.split("."):
        found = False
        for i in range(curr_type.GetNumberOfFields()):
            field = curr_type.GetFieldAtIndex(i)
            if field.GetName() == part:
                offset += field.GetOffsetInBytes()
                curr_type = field.GetType()
                found = True
                break
        if not found:
            return None
    return offset


def format_thread_label(thread, is_selected):
    marker = "*" if is_selected else " "
    name = f" ({thread.GetName()})" if thread.GetName() else ""
    return f"{marker} Thread #{thread.GetIndexID()} [tid 0x{thread.GetThreadID():x}]{name}"


def _thread_event_loop(debugger):
    """Background listener that rebinds $tcb/$blocker whenever the selected thread changes."""
    listener = lldb.SBListener("blocker_thread_listener")
    broadcaster = debugger.GetBroadcaster()
    # Listen for thread selection events broadcast by the debugger/threads
    listener.StartListeningForEventClass(
        debugger,
        lldb.SBThread.GetBroadcasterClassName(),
        lldb.SBThread.eBroadcastBitThreadSelected,
    )

    event = lldb.SBEvent()
    while True:
        if listener.WaitForEvent(5, event):
            thread = lldb.SBThread.GetThreadFromEvent(event)
            if not thread.IsValid():
                continue

            process = thread.GetProcess()
            if not process.IsValid() or process.GetState() != lldb.eStateStopped:
                continue

            target = process.GetTarget()
            info = inspect_thread(target, thread)
            bind_selected_thread_vars(target, info)

            if info.get("blocked"):
                print(
                    f"\r[blocker] Selected Thread #{thread.GetIndexID()}: "
                    f"$blocker = ({info['type_name']} *)0x{info['addr']:x}"
                )


@lldb.command("blocker")
def blocker_cmd(debugger, command, exe_ctx, result, internal_dict):
    """
    Usage:
      blocker       -> Inspects the selected thread and updates $tcb / $blocker
      blocker all   -> Lists TCB and blocker status for all threads
    """
    target = exe_ctx.GetTarget()
    process = exe_ctx.GetProcess()
    selected_thread = exe_ctx.GetThread()

    if not process.IsValid():
        result.SetError("No active process.")
        return

    arg = command.strip().lower()

    if arg == "all":
        for thread in process:
            is_sel = thread.GetThreadID() == selected_thread.GetThreadID()
            label = format_thread_label(thread, is_sel)
            info = inspect_thread(target, thread)

            if is_sel:
                bind_selected_thread_vars(target, info)

            if "error" in info:
                print(f"{label}: [error] {info['error']}", file=result)
            elif info.get("blocked"):
                print(
                    f"{label}: tcb @ 0x{info['tcb_addr']:x} -> ({info['type_name']} *)0x{info['addr']:x}",
                    file=result,
                )
            else:
                print(f"{label}: {info['status']}", file=result)
        return

    info = inspect_thread(target, selected_thread)
    bind_selected_thread_vars(target, info)

    if "error" in info:
        result.SetError(info["error"])
    elif info.get("blocked"):
        print(
            f"tcb @ 0x{info['tcb_addr']:x} | $blocker = ({info['type_name']} *)0x{info['addr']:x} -> {info['val']}",
            file=result,
        )
    else:
        print(info["status"], file=result)


class BlockerStopHook:
    """Stop-hook: updates $tcb/$blocker for the active thread and summarizes blocked threads."""
    def __init__(self, target, extra_args, internal_dict):
        self.target = target

    def handle_stop(self, exe_ctx, stream):
        target = exe_ctx.GetTarget()
        process = exe_ctx.GetProcess()
        selected_thread = exe_ctx.GetThread()

        if not process.IsValid():
            return True

        for thread in process:
            is_sel = thread.GetThreadID() == selected_thread.GetThreadID()
            info = inspect_thread(target, thread)

            if is_sel:
                bind_selected_thread_vars(target, info)

            if info.get("blocked"):
                label = format_thread_label(thread, is_sel)
                var_hint = " ($blocker)" if is_sel else ""
                print(
                    f"[blocker]{label}: ({info['type_name']} *)0x{info['addr']:x}{var_hint}",
                    file=stream,
                )

        return True


def __lldb_init_module(debugger, internal_dict):
    global _listener_thread
    debugger.HandleCommand("target stop-hook add -P blocker.BlockerStopHook")

    if _listener_thread is None:
        _listener_thread = threading.Thread(
            target=_thread_event_loop, args=(debugger,), daemon=True
        )
        _listener_thread.start()

    print("Loaded 'blocker' with stop-hook and automatic thread-select listener.")
