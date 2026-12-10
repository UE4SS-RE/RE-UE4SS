-- UObject::ProcessLocalScriptFunction for Avowed (Avowed-Win64-Shipping.exe, UE 5.3.2, 195299448 bytes).
-- Static address 0x147D0AC70 (size 0x107; called by CallFunction 0x147D0A620 and ProcessLocalFunction 0x147D0A5D0).
-- Clang inlines ProcessLocalScriptFunction into ProcessInternal (0x147D0AFC0), so UE4SS's built-in
-- 3rd-call heuristic inside ProcessInternal fails to locate it.
-- Anchor: FFrame::Node (+0x10) and FFrame::Code (+0x20) load, EX_Return (0x04) check, and GNatives/exec
-- table setup at +0x0D (static 0x147D0AC7D, unique across all executable segments).
-- Step back 0x0D and verify the first 8 prologue bytes (push r15; push r14; push r12; push rsi; push rdi).
local OFFSET_TO_FUNCTION_START = 0x0D
local PROLOGUE_INT32_0 = 0x56415741 -- 41 57 41 56
local PROLOGUE_INT32_4 = 0x57565441 -- 41 54 56 57

function Register()
    return "4C 89 C6 48 89 D7 48 8B 5A 10 48 8B 42 20 80 38 04 74 ?? 4C 8D 3D ?? ?? ?? ?? 4C 8D 25 ?? ?? ?? ?? 4C 8D 74 24 20"
end

function OnMatchFound(MatchAddress)
    local FunctionStart = MatchAddress - OFFSET_TO_FUNCTION_START
    if DerefToInt32(FunctionStart) ~= PROLOGUE_INT32_0 or DerefToInt32(FunctionStart + 4) ~= PROLOGUE_INT32_4 then
        print("[ProcessLocalScriptFunction.lua] prologue mismatch, signature needs updating\n")
        return nil
    end
    return FunctionStart
end
