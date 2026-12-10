-- ProcessLocalScriptFunction for Silent Hill: Townfall (Townfall-Win64-Shipping.exe, UE 5.6, 173128704 bytes).
-- Static address 0x1428EF8FC (size 0x102; PDB symbol ?ProcessLocalScriptFunction@@YAXPEAVUObject@@AEAUFFrame@@QEAX@Z).
-- MSVC PGO inlines ProcessLocalScriptFunction into UObject::ProcessInternal (0x1428EF7D0), defeating UE4SS's
-- built-in 3rd-call heuristic inside ProcessInternal.
-- Anchor: FFrame::Code (+0x20), GNatives LEA, FFrame::Node (+0x10), EX_Return (0x04) check, and
-- bAbortingExecution (+0xA1) check at +0x1C (static 0x1428EF918, unique across all executable segments).
-- Step back 0x1C and verify the first 8 prologue bytes (mov [rsp+8], rbx; push rsi; push rdi; push r14).
local OFFSET_TO_FUNCTION_START = 0x1C
local PROLOGUE_INT32_0 = 0x245C8948 -- 48 89 5C 24
local PROLOGUE_INT32_4 = 0x41575608 -- 08 56 57 41

function Register()
    return "48 8B 42 20 4C 8D 35 ?? ?? ?? ?? 48 8B 72 10 49 8B F8 48 8B DA 80 38 04 74 ?? 48 8B C8 80 BB A1 00 00 00 00"
end

function OnMatchFound(MatchAddress)
    local FunctionStart = MatchAddress - OFFSET_TO_FUNCTION_START
    if DerefToInt32(FunctionStart) ~= PROLOGUE_INT32_0 or DerefToInt32(FunctionStart + 4) ~= PROLOGUE_INT32_4 then
        print("[ProcessLocalScriptFunction.lua] prologue mismatch, signature needs updating\n")
        return nil
    end
    return FunctionStart
end
